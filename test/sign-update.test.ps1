#Requires -Version 7.0
using namespace System.Security.Cryptography

[CmdletBinding()]
param(
    [string] $MsiPath = (Join-Path $PSScriptRoot '../dist/CatJapaneseInput-3.35.6386.100/CatJapaneseInput-3.35.6386.100-Windows-x64-unsigned.msi')
)

$ErrorActionPreference = 'Stop'
$sign = Join-Path $PSScriptRoot '../tools/mozc/sign-update.ps1'
$source = Get-Item -LiteralPath $MsiPath
$version = $source.Name.Split('-')[1]
$temp = (Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-sign-' + [guid]::NewGuid().ToString('N')))
$keys = @{ KeyPath = 'test.dpapi'; PublicKeyPath = 'client/public.xml' }
$msi = Join-Path $work.FullName $source.Name
$manifest = Join-Path $work.FullName 'latest-x64.txt'

function Assert-SigningFailure([scriptblock] $Action, [string] $Expected) {
    try { & $Action | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch $Expected) { throw }
        return
    }
    throw "Expected failure matching $Expected."
}

function Set-TestMsiField([string] $Property, [string] $Value) {
    # Only the disposable test copy is ever opened for writing.
    Copy-Item -LiteralPath $source.FullName -Destination $msi -Force
    (Get-Item -LiteralPath $msi).IsReadOnly = $false
    $installer = $db = $summary = $view = $null
    try {
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $db = $installer.OpenDatabase($msi, 1)
        if ($Property -eq 'Platform') {
            $summary = $db.SummaryInformation(1)
            $summary.Property(7) = $Value
            [void] $summary.Persist()
        } else {
            $view = $db.OpenView("UPDATE Property SET Value='$Value' WHERE Property='$Property'")
            [void] $view.Execute()
            [void] $view.Close()
        }
        [void] $db.Commit()
    } finally {
        foreach ($item in $view, $summary, $db, $installer) {
            if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
        }
    }
}

Push-Location -LiteralPath $work.FullName
try {
    Copy-Item -LiteralPath $source.FullName -Destination $msi
    & $sign -Initialize @keys
    Assert-SigningFailure { & $sign -Initialize -KeyPath test.dpapi -PublicKeyPath other.xml } 'overwrite'
    Assert-SigningFailure { & $sign -Initialize -KeyPath other.dpapi -PublicKeyPath client/public.xml } 'overwrite'
    if ((Test-Path other.xml) -or (Test-Path other.dpapi)) { throw 'Partial key pair created.' }
    & $sign @keys -MsiPath $source.Name -OutputPath $manifest | Out-Null
    $original = [IO.File]::ReadAllBytes($manifest)
    $text = [Text.Encoding]::ASCII.GetString($original)
    $hash = (Get-FileHash -LiteralPath $source.FullName -Algorithm SHA256).Hash.ToLowerInvariant()
    $payload = "CatJapaneseInput-Windows-x64`n$version`n$hash`n"
    if (!$text.StartsWith($payload, [StringComparison]::Ordinal) -or
        $text.Substring($payload.Length) -cnotmatch '\A[A-Za-z0-9+/]{512}\n\z') {
        throw 'Manifest bytes do not match the required ASCII/LF format.'
    }
    $signature = [Convert]::FromBase64String($text.Split("`n")[3])
    $rsa = [RSA]::Create()
    try {
        $xml = Get-Content -LiteralPath $keys.PublicKeyPath -Raw
        $rsa.FromXmlString($xml)
        if ($rsa.KeySize -ne 3072 -or $rsa.ToXmlString($false) -cne $xml) { throw 'Invalid public key.' }
        $data = [Text.Encoding]::ASCII.GetBytes($payload)
        if (!$rsa.VerifyData($data, $signature, [HashAlgorithmName]::SHA256, [RSASignaturePadding]::Pkcs1)) {
            throw 'Signature verification failed.'
        }
        $data[0] = $data[0] -bxor 1
        if ($rsa.VerifyData($data, $signature, [HashAlgorithmName]::SHA256, [RSASignaturePadding]::Pkcs1)) {
            throw 'Tampered update was accepted.'
        }
    } finally { $rsa.Dispose() }

    # Replace the previous metadata, then verify that a sharing violation
    # preserves the complete signed file and cleans up the staging file.
    [IO.File]::WriteAllText($manifest, 'previous')
    & $sign @keys -MsiPath $msi -OutputPath $manifest | Out-Null
    if ([IO.File]::ReadAllText($manifest) -cne $text) { throw 'Incomplete replacement.' }
    $locked = [IO.File]::OpenRead($manifest)
    try {
        Assert-SigningFailure { & $sign @keys -MsiPath $msi -OutputPath $manifest } 'Cannot publish'
    } finally { $locked.Dispose() }
    if (Get-ChildItem -LiteralPath $work.FullName -Filter '*.tmp' -Force) { throw 'Leftover manifest file.' }

    & $sign -Initialize -KeyPath other.dpapi -PublicKeyPath other.xml
    Assert-SigningFailure {
        & $sign -KeyPath other.dpapi -PublicKeyPath client/public.xml -MsiPath $msi -OutputPath $manifest
    } 'does not match'
    foreach ($invalid in "0$version", '256.0.1.0', '3.35.65536.0') {
        $badName = $source.Name.Replace($version, $invalid)
        Copy-Item -LiteralPath $msi -Destination $badName
        Assert-SigningFailure { & $sign @keys -MsiPath $badName -OutputPath $manifest } 'canonical'
    }
    (Get-Item -LiteralPath $msi).IsReadOnly = $false
    $padded = [IO.File]::OpenWrite($msi)
    try { $padded.SetLength(100MB) }
    finally { $padded.Dispose() }
    & $sign @keys -MsiPath $msi -OutputPath 'at-limit.txt' | Out-Null
    $padded = [IO.File]::Open($msi, 'Append', 'Write')
    try { $padded.WriteByte(0) }
    finally { $padded.Dispose() }
    Assert-SigningFailure { & $sign @keys -MsiPath $msi -OutputPath $manifest } '100 MiB'
    foreach ($property in 'ProductName', 'ProductVersion', 'UpgradeCode') {
        Set-TestMsiField $property 'invalid'
        Assert-SigningFailure { & $sign @keys -MsiPath $msi -OutputPath $manifest } $property
    }
    Set-TestMsiField Platform 'Intel;1041'
    Assert-SigningFailure { & $sign @keys -MsiPath $msi -OutputPath $manifest } 'x64'
    if ([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($manifest)) -cne $text) {
        throw 'A failed signing operation modified the manifest.'
    }
    Write-Output "Passed update signing, signature verification and MSI rejection tests for $version."
} finally {
    Pop-Location
    if ($work.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator($temp) -and
        $work.Name -match '^catj-sign-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
