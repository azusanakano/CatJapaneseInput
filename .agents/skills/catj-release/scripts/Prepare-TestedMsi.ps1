#Requires -Version 7.0
# Validate an already tested build without rebuilding it. With -PrepareUpdate
# delegate signing and the atomic dist switch to the repository's own code.
[CmdletBinding()]
param(
    [Parameter(Mandatory)][version] $Version,
    [Parameter(Mandatory)][string] $MsiPath,
    [Parameter(Mandatory)][ValidatePattern('^[0-9a-fA-F]{64}$')][string] $TestedSha256,
    [Parameter(Mandatory)][string] $MozcCheckout,
    [string] $PreviousCommit,
    [switch] $PrepareUpdate,
    [string] $KeyPath = (Join-Path $env:LOCALAPPDATA 'CatJapaneseInput/ReleaseSigning/update-key.dpapi')
)
$ErrorActionPreference = 'Stop'
$repository = (Get-Location).Path
$verify = (Get-Item -LiteralPath 'tools/mozc/verify-context-ime.ps1').FullName
$source = (Get-Item -LiteralPath (Join-Path $MozcCheckout 'src')).FullName
$inputMsi = Get-Item -LiteralPath $MsiPath
if (!$IsWindows -or $Version.Revision -lt 0 -or $inputMsi.Length -le 0 -or $inputMsi.Length -gt 100MB) {
    throw 'Expected a Windows MSI up to 100 MiB and a four-part version.'
}
$versionFile = Get-Content -LiteralPath (Join-Path $source 'version.bzl') -Raw
$fields = foreach ($part in 'MAJOR','MINOR','BUILD_OSS','REVISION') {
    if ($versionFile -notmatch "(?m)^$part = (\d+)\s*$") { throw "Missing $part in version.bzl" }
    $Matches[1]
}
if (($fields -join '.') -cne $Version.ToString()) { throw 'Staged Mozc version differs from target.' }
if ($PrepareUpdate) {
    if (!$PreviousCommit) { throw 'Supply the pre-release main commit using -PreviousCommit.' }
    $commit = git rev-parse --verify --end-of-options "$PreviousCommit^{commit}"
    if ($LASTEXITCODE) { throw 'Invalid previous commit.' }
    foreach ($file in 'dist/latest-x64.txt','native/mozc/update/public-key.xml') {
        $baseBlob = git rev-parse --verify "$($commit):$file"
        if ($LASTEXITCODE) { throw "Missing $file in the previous commit." }
        $localBlob = git hash-object --no-filters -- $file
        if ($LASTEXITCODE -or $localBlob -cne $baseBlob) { throw "Changed release input $file" }
    }
    $prior = [version](Get-Content -LiteralPath 'dist/latest-x64.txt' -Encoding ascii)[1]
    if ([version]$Version.ToString(3) -le [version]$prior.ToString(3)) { throw 'Expected a strictly newer MSI.' }
    if (Test-Path -LiteralPath "dist/CatJapaneseInput-$Version") { throw 'Release directory already exists.' }
    $KeyPath = (Get-Item -LiteralPath $KeyPath -ErrorAction Stop).FullName
}

# Retain the original script path for sign-update.ps1. Loading only the named
# functions avoids running the top-level build, which would produce another MSI.
$tokens = $errors = $null
$ast = [Management.Automation.Language.Parser]::ParseFile($verify, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Review the repository verification script before continuing.' }
$definitions = foreach ($name in 'Read-CatjMsiRow','Test-CatjMsi','New-CatjUpdate','Publish-CatjUpdate') {
    $defs = @($ast.EndBlock.Statements | Where-Object {
        $_ -is [Management.Automation.Language.FunctionDefinitionAst] -and $_.Name -ceq $name
    })
    if ($defs.Count -ne 1) { throw "Review changed packaging functions. Cannot resolve $name." }
    $defs[0].Extent.Text
}
$functions = [Management.Automation.Language.Parser]::ParseInput(
    ($definitions -join [Environment]::NewLine), $verify, [ref]$tokens, [ref]$errors)
if ($errors.Count) { throw 'Could not isolate the repository packaging functions.' }
. $functions.GetScriptBlock()

$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-tested-' + [guid]::NewGuid().ToString('N')))
try {
    $dir = [IO.Directory]::CreateDirectory((Join-Path $work.FullName 'win32/installer'))
    $candidate = Join-Path $dir.FullName 'CatJapaneseInput64.msi'
    [IO.File]::Copy($inputMsi.FullName, $candidate)
    $handle = [IO.File]::OpenRead($candidate)
    try {
        if ((Get-FileHash -InputStream $handle -Algorithm SHA256).Hash -ne $TestedSha256) {
            throw 'MSI differs from the tested build.'
        }
        Test-CatjMsi -BinaryDirectory $work.FullName
    } finally { $handle.Dispose() }
    if ($PrepareUpdate) {
        $manifest = Get-Content -LiteralPath 'dist/latest-x64.txt' -Encoding ascii
        if ($manifest[1] -cne $Version.ToString() -or $manifest[2] -ne $TestedSha256) {
            throw 'Unexpected prepared manifest. Inspect dist before proceeding.'
        }
    } else { Write-Output 'Verified MSI only. No signing or changes to dist.' }
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -cmatch '^catj-tested-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
