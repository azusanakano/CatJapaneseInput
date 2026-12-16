#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $FreshDirectory,
    [Parameter(Mandatory)][string] $UpgradedDirectory,
    [Parameter(Mandatory)][version] $ExpectedVersion
)

# Compare copies from two isolated installations. Never load or run the files.
$ErrorActionPreference = 'Stop'
$fresh = (Get-Item -LiteralPath $FreshDirectory).FullName
$upgraded = (Get-Item -LiteralPath $UpgradedDirectory).FullName
if ([IO.Path]::TrimEndingDirectorySeparator($fresh) -eq [IO.Path]::TrimEndingDirectorySeparator($upgraded)) {
    throw 'Provide distinct fresh and upgraded directories.'
}

function Get-InstalledFileHash([string] $Directory, [string] $Name) {
    $file = Get-Item -LiteralPath (Join-Path $Directory $Name)
    $version = $file.VersionInfo.FileVersionRaw
    if ($version -ne $ExpectedVersion) {
        throw "Expected version $ExpectedVersion for $($file.FullName), found $version."
    }
    (Get-FileHash -LiteralPath $file.FullName -Algorithm SHA256).Hash
}

$results = foreach ($name in 'catj_server.exe', 'mozc_tip32.dll', 'mozc_tip64.dll') {
    $hash = Get-InstalledFileHash $fresh $name
    if ($hash -cne (Get-InstalledFileHash $upgraded $name)) {
        throw "SHA-256 mismatch for $name between fresh and upgraded installations."
    }
    [pscustomobject] @{ File = $name; Version = $ExpectedVersion; SHA256 = $hash }
}
$results
