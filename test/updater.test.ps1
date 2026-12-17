#Requires -Version 7.0
[CmdletBinding()]
param([string] $ManifestPath, [string] $PreviousManifestPath)

$ErrorActionPreference = 'Stop'
$source = Join-Path $PSScriptRoot '../native/mozc/update'
$key = (Get-Item -LiteralPath (Join-Path $source 'public-key.xml')).FullName
$arguments = @($key)
if ($ManifestPath) { $arguments += (Get-Item -LiteralPath $ManifestPath).FullName }
if ($PreviousManifestPath) {
    if (!$ManifestPath) { throw 'PreviousManifestPath requires a candidate ManifestPath.' }
    $arguments += (Get-Item -LiteralPath $PreviousManifestPath).FullName
}
$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-updater-' + [guid]::NewGuid().ToString('N')))
try {
    # Select only the offline test entry point. Never launch the updater.
    $exe = Join-Path $work.FullName 'UpdaterTests.exe'
    $options = @('/nologo', '/utf8output', '/codepage:65001', '/platform:x64',
        '/target:exe', '/main:UpdaterTests', "/out:$exe", "/resource:$key,public-key.xml",
        (Join-Path $source 'Updater.cs'), (Join-Path $PSScriptRoot 'updater/UpdaterTests.cs'))
    & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" @options
    if ($LASTEXITCODE) { throw 'Updater test compilation failed.' }
    & $exe @arguments
    if ($LASTEXITCODE) { throw 'Updater tests failed.' }
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -match '^catj-updater-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
