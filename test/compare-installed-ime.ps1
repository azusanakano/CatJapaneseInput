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

# 6386 introduced the updater and versioned files. Require the exact names
# for the requested release even if old, still-loaded DLLs are also present.
$names = if ($ExpectedVersion -ge [version] '3.35.6386.100') {
    'catj_server.exe', "$ExpectedVersion-mozc_tip32.dll", "$ExpectedVersion-mozc_tip64.dll", "$ExpectedVersion-catj_update.exe"
} else {
    'catj_server.exe', 'mozc_tip32.dll', 'mozc_tip64.dll'
}
$results = foreach ($name in $names) {
    $hash = Get-InstalledFileHash $fresh $name
    if ($hash -cne (Get-InstalledFileHash $upgraded $name)) {
        throw "SHA-256 mismatch for $name between fresh and upgraded installations."
    }
    [pscustomobject] @{ File = $name; Version = $ExpectedVersion; SHA256 = $hash }
}
$results
