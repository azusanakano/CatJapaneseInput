#Requires -Version 7.4
# Run from the trusted CatJapaneseInput root. Only -Published makes HTTPS requests.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][version] $Version,
    [Parameter(Mandatory)][string] $PreviousCommit,
    [ValidatePattern('^[0-9a-fA-F]{64}$')][string] $TestedSha256,
    [ValidateSet('Files', 'Index', 'HEAD')][string] $Compare = 'Files',
    [string] $WixPath,
    [switch] $Published
)
$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$repo = (Get-Location).Path
if (!$IsWindows -or $Version.Revision -lt 0 -or (git rev-parse --show-prefix) -or
    !(Test-Path -LiteralPath 'tools/mozc/verify-context-ime.ps1')) {
    throw 'Use PowerShell 7.4+ on Windows in the CatJapaneseInput root with a four-part version.'
}
if ($Published) { $Compare = 'HEAD' }
$priorCommit = git rev-parse --verify --end-of-options "$PreviousCommit^{commit}"
$key = 'native/mozc/update/public-key.xml'
if ((git rev-parse --verify "$($priorCommit):$key") -cne (git hash-object --no-filters -- $key)) {
    throw 'The checked-out public key differs from the previous release.'
}
$latest = 'dist/latest-x64.txt'
$name = "CatJapaneseInput-$Version"
$file = "$name-Windows-x64-unsigned.msi"
$msi = "dist/$name/$file"
$manifest = Get-Content -LiteralPath $latest -Encoding ascii
if ($manifest.Count -ne 4 -or $manifest[1] -cne $Version.ToString()) { throw 'Unexpected target version.' }
$package = Get-Item -LiteralPath $msi
if ($package.Length -le 0 -or $package.Length -gt 100MB) { throw 'MSI size out of range.' }
$digest = (Get-FileHash -LiteralPath $msi -Algorithm SHA256).Hash.ToLowerInvariant()
if ($manifest[2] -cne $digest -or ($TestedSha256 -and $digest -ne $TestedSha256)) {
    throw 'MSI differs from the manifest or the tested build.'
}
$side = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes("$($package.FullName).sha256"))
if ($side -cne ("$digest  $file" + [char]10)) { throw 'Invalid SHA-256 file.' }
if ($Compare -ne 'Files') {
    $prefix = if ($Compare -eq 'HEAD') { 'HEAD:' } else { ':' }
    foreach ($path in @($latest, $msi, "$msi.sha256")) {
        if ((git rev-parse --verify "$prefix$path") -cne (git hash-object --no-filters -- $path)) {
            throw "Byte mismatch in $Compare for $path"
        }
    }
}

$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
# .NET Framework LoadFrom can parse '#' in TEMP as a URL fragment. Keep the
# extracted copy in the repo's ignored build area in that case.
if ($temp.Contains('#')) { $temp = $repo }
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('cjb-release-' + [guid]::NewGuid().ToString('N')))
try {
    # PowerShell 7.4+ preserves the raw bytes from the native program.
    $priorPath = Join-Path $work.FullName 'previous.txt'
    git cat-file blob "$($priorCommit):$latest" > $priorPath
    $prior = Get-Content -LiteralPath $priorPath -Encoding ascii
    $old = [version]$prior[1]
    if ([version]$Version.ToString(3) -le [version]$old.ToString(3)) {
        throw "The first three components must advance from $old."
    }
    $metadata = (Get-Item -LiteralPath $latest).FullName
    $check = Join-Path $work.FullName 'CheckUpdate.exe'
    $source = Join-Path $PSScriptRoot 'CheckUpdate.cs'
    $client = Join-Path $repo 'native/mozc/update/Updater.cs'
    & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /utf8output /codepage:65001 /platform:x64 /target:exe /main:CheckUpdate "/out:$check" $source $client

    # Only extract the previous package whose hash the signed prior manifest authenticates.
    $oldFile = Get-Item -LiteralPath "dist/CatJapaneseInput-$old/CatJapaneseInput-$old-Windows-x64-unsigned.msi"
    $handle = [IO.File]::OpenRead($oldFile.FullName)
    try {
        & $check VerifyLocal $key $priorPath $metadata $oldFile.FullName $package.FullName
        if (!$WixPath) {
            $local = Join-Path $HOME 'cj15/net/wix/wix.exe'
            if (Test-Path -LiteralPath $local) { $WixPath = $local }
            else { $WixPath = (Get-Command wix.exe -CommandType Application).Source }
        }
        $wixRoot = Split-Path (Split-Path $WixPath)
        if ($wixRoot -and (Test-Path -LiteralPath "$wixRoot/sdk/dotnet.exe")) {
            $env:DOTNET_ROOT = $env:DOTNET_ROOT_X64 = Join-Path $wixRoot 'sdk'
        }
        $env:DOTNET_CLI_TELEMETRY_OPTOUT = '1'
        $payload = Join-Path $work.FullName 'payload'
        & $WixPath msi decompile -x $payload -o "$payload.wxs" $oldFile.FullName
    } finally { $handle.Dispose() }

    $updater = (Get-Item -LiteralPath "$payload/File/catj_update.exe").FullName
    $mode = if ($Published) { 'Published' } else { 'Local' }
    $versions = foreach ($entry in (git ls-tree -d --name-only "$($priorCommit):dist")) {
        if ($entry -cmatch '^CatJapaneseInput-([0-9]+(?:\.[0-9]+){3})$') {
            $v = [version]$Matches[1]
            if ($v -ge [version]'3.35.6386.100' -and $v -le $old) { $v.ToString() }
        }
    }
    & $check $updater $old.ToString() $Version.ToString() $metadata $package.FullName $mode @versions
    Write-Output "OK Mode=$mode Compare=$Compare Previous=$old Target=$Version Bytes=$($package.Length) SHA256=$digest"
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -cmatch '^cjb-release-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
