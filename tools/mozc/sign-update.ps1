#Requires -Version 7.0
using namespace System.Security.Cryptography

[CmdletBinding(DefaultParameterSetName = 'Sign')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Initialize')][switch] $Initialize,
    [Parameter(Mandatory, ParameterSetName = 'Sign')][string] $MsiPath,
    [Parameter(Mandatory)][string] $KeyPath,
    [string] $PublicKeyPath = (Join-Path $PSScriptRoot '../../native/mozc/update/public-key.xml'),
    [Parameter(ParameterSetName = 'Sign')][string] $OutputPath = (Join-Path $PSScriptRoot '../../dist/latest-x64.txt')
)

$ErrorActionPreference = 'Stop'
if (!$IsWindows) { throw 'Signing requires Windows DPAPI and Windows Installer.' }
$paths = $ExecutionContext.SessionState.Path
$KeyPath = $paths.GetUnresolvedProviderPathFromPSPath($KeyPath)
$PublicKeyPath = $paths.GetUnresolvedProviderPathFromPSPath($PublicKeyPath)
if ($KeyPath -eq $PublicKeyPath) { throw 'Private and public keys require distinct files.' }

function Write-NewCatjKey([string] $Path, [byte[]] $Bytes) {
    [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($Path))
    $file = [IO.File]::Open($Path, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write, [IO.FileShare]::None)
    try { $file.Write($Bytes, 0, $Bytes.Length) }
    finally { $file.Dispose() }
}

if ($Initialize) {
    # Keep the DPAPI-protected private key outside the repository. Only the
    # public XML file needs to be distributed to the updater.
    if ((Test-Path -LiteralPath $KeyPath) -or (Test-Path -LiteralPath $PublicKeyPath)) {
        throw 'Refusing to overwrite an existing signing key.'
    }
    $rsa = [RSACng]::new(3072)
    try {
        $private = $rsa.ExportPkcs8PrivateKey()
        try {
            $encrypted = [ProtectedData]::Protect($private, $null, [DataProtectionScope]::CurrentUser)
        } finally { [array]::Clear($private, 0, $private.Length) }
        Write-NewCatjKey $KeyPath $encrypted
        Write-NewCatjKey $PublicKeyPath ([Text.Encoding]::ASCII.GetBytes($rsa.ToXmlString($false)))
    } finally { $rsa.Dispose() }
    return
}

function Test-CatjUpdateMsi([string] $Path, [string] $Version) {
    $installer = $db = $summary = $null
    try {
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $db = $installer.OpenDatabase($Path, 0)
        $summary = $db.SummaryInformation(0)
        if ($summary.Property(7) -cnotlike 'x64;*') { throw 'Expected an x64 package.' }
        $expected = @{
            ProductName = 'CatJapaneseInput'
            UpgradeCode = '{14DD2EDC-A59A-48B3-B176-F9EED6F26772}'
            ProductVersion = $Version
        }
        foreach ($property in $expected.Keys) {
            $view = $db.OpenView("SELECT Value FROM Property WHERE Property='$property'")
            $record = $null
            try {
                [void] $view.Execute()
                $record = $view.Fetch()
                if (!$record -or $record.StringData(1) -cne $expected[$property]) {
                    throw "Unexpected MSI $property."
                }
            } finally {
                if ($record) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($record) }
                try { [void] $view.Close() }
                finally { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($view) }
            }
        }
    } finally {
        foreach ($item in $summary, $db, $installer) {
            if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
        }
    }
}

$msi = Get-Item -LiteralPath $MsiPath
if ($msi.Name -cnotmatch '\ACatJapaneseInput-([0-9]+(?:\.[0-9]+){3})-Windows-x64-unsigned\.msi\z') {
    throw 'Expected a versioned CatJapaneseInput Windows x64 MSI filename.'
}
$version = $Matches[1]
$parts = [version] $version
if ($parts.ToString() -cne $version -or $parts.Major -gt 255 -or $parts.Minor -gt 255 -or
    $parts.Build -gt 65535 -or $parts.Revision -gt 65535) { throw 'Expected a canonical four-part MSI version.' }
$OutputPath = $paths.GetUnresolvedProviderPathFromPSPath($OutputPath)
if ($OutputPath -in $KeyPath, $PublicKeyPath, $msi.FullName) { throw 'Output must be a separate file.' }

# Keep the MSI read-locked across both verification and hashing.
$file = [IO.File]::OpenRead($msi.FullName)
try {
    # Match the maximum download size in native/mozc/update/Updater.cs.
    if ($file.Length -gt 100MB) { throw 'MSI exceeds the updater download limit of 100 MiB.' }
    Test-CatjUpdateMsi $msi.FullName $version
    $hash = (Get-FileHash -InputStream $file -Algorithm SHA256).Hash.ToLowerInvariant()
} finally { $file.Dispose() }

$payload = "CatJapaneseInput-Windows-x64`n$version`n$hash`n"
$message = [Text.Encoding]::ASCII.GetBytes($payload)
$key = $signer = $verifier = $null
try {
    $private = [ProtectedData]::Unprotect([IO.File]::ReadAllBytes($KeyPath), $null, [DataProtectionScope]::CurrentUser)
    try {
        $key = [CngKey]::Import($private, [CngKeyBlobFormat]::Pkcs8PrivateBlob)
    } finally { [array]::Clear($private, 0, $private.Length) }
    $signer = [RSACng]::new($key)
    $verifier = [RSA]::Create()
    $verifier.FromXmlString([IO.File]::ReadAllText($PublicKeyPath))
    if ($signer.KeySize -ne 3072 -or $signer.ToXmlString($false) -cne $verifier.ToXmlString($false)) {
        throw 'The signing key does not match the RSA-3072 public key.'
    }
    $signature = $signer.SignData($message, [HashAlgorithmName]::SHA256, [RSASignaturePadding]::Pkcs1)
    if (!$verifier.VerifyData($message, $signature, [HashAlgorithmName]::SHA256, [RSASignaturePadding]::Pkcs1)) {
        throw 'Update signature verification failed.'
    }
} finally {
    foreach ($item in $verifier, $signer, $key) { if ($null -ne $item) { $item.Dispose() } }
}

$manifest = $payload + [Convert]::ToBase64String($signature) + "`n"
# Publish only a complete manifest. A failed write or replacement must
# leave the last signed version available to readers.
$temporary = "$OutputPath.$([guid]::NewGuid().ToString('N')).tmp"
$stream = [IO.File]::Open($temporary, 'CreateNew', 'Write', 'None')
try {
    try {
        $bytes = [Text.Encoding]::ASCII.GetBytes($manifest)
        $stream.Write($bytes, 0, $bytes.Length)
        $stream.Flush($true)
    } finally { $stream.Dispose() }
    try { [IO.File]::Move($temporary, $OutputPath, $true) }
    catch { throw "Cannot publish updated manifest to $OutputPath. $($_.Exception.Message)" }
} finally {
    [IO.File]::Delete($temporary)
}
Write-Output "Signed CatJapaneseInput $version update metadata in $OutputPath"
