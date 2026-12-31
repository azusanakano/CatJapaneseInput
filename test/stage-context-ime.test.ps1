#Requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string] $MozcCheckout)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$tools = Join-Path $repo 'tools/mozc'
$stage = Join-Path $tools 'stage-context-ime.ps1'
[string[]] $rollbacks = Get-Content -LiteralPath (Join-Path $tools 'catj-upgrades.txt')
$registered = foreach ($name in $rollbacks) { "catj-$name.patch" }
$available = Get-ChildItem -LiteralPath $tools -File -Filter 'catj-upgrade-*.patch' -Name
$mismatch = Compare-Object $registered $available -CaseSensitive
if ($mismatch) { throw "Upgrade list and patch files disagree: $($mismatch.InputObject -join ', ')" }
[array]::Reverse($rollbacks)
$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-stage-' + [guid]::NewGuid().ToString('N')))
$checkout = Join-Path $work.FullName 'mozc'

function Invoke-TestGit {
    & git -C $checkout @args
    if ($LASTEXITCODE) { throw "git failed: $args" }
}

function New-TestModel([int] $Version) {
    $length = if ($Version -eq 1) { 1072752 } else { 1082224 }
    $bytes = [byte[]]::new($length)
    [Text.Encoding]::ASCII.GetBytes('CATJINT8').CopyTo($bytes, 0)
    [BitConverter]::GetBytes($Version).CopyTo($bytes, 8)
    [BitConverter]::GetBytes(0x00110000).CopyTo($bytes, 12)
    [Text.Encoding]::ASCII.GetBytes(('a' * 64)).CopyTo($bytes, 16)
    $bytes[80] = 3
    foreach ($i in 0..6) { [BitConverter]::GetBytes(0.5).CopyTo($bytes, 88 + 8 * $i) }
    return ,$bytes
}

function Assert-StageFailure([string] $Pattern) {
    try { & $stage -MozcCheckout $checkout -ModelPath $model | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch $Pattern) { throw }
        return
    }
    throw "Expected staging failure matching $Pattern"
}

try {
    # Exercise real patches without writing to the caller's checkout or index.
    $objects = git -C $MozcCheckout rev-parse --path-format=absolute --git-path objects
    if ($LASTEXITCODE) { throw 'Cannot locate the Mozc object directory.' }
    git init --quiet $checkout
    if ($LASTEXITCODE) { throw 'Cannot initialize the temporary checkout.' }
    [IO.File]::WriteAllText((Join-Path $checkout '.git/objects/info/alternates'), "$objects`n")
    Invoke-TestGit config core.autocrlf false
    Invoke-TestGit checkout --quiet --detach a4541df29db443b49f81cf54665873b68fde9efa
    $model = Join-Path $work.FullName 'model.bin'
    [IO.File]::WriteAllBytes($model, [byte[]]::new(1082224))
    Assert-StageFailure 'model'
    foreach ($change in @(
        { $bytes[8] = 1 }, { $bytes[14] = 16 }, { $bytes[79] = 65 },
        { $bytes[80] = 4 }, { $bytes[87] = 1 }, { $bytes[144] = 128 }, { $bytes[-1] = 128 },
        { [BitConverter]::GetBytes(0.0).CopyTo($bytes, 88) },
        { [BitConverter]::GetBytes([double]::NaN).CopyTo($bytes, 96) },
        { [BitConverter]::GetBytes([double]::PositiveInfinity).CopyTo($bytes, 104) },
        { [BitConverter]::GetBytes(3e36).CopyTo($bytes, 136) }
    )) {
        $bytes = New-TestModel 2
        & $change
        [IO.File]::WriteAllBytes($model, $bytes)
        Assert-StageFailure 'model'
    }
    if (Invoke-TestGit status --porcelain) { throw 'Invalid model modified the checkout.' }

    # Failure of the last patch must not leave earlier patches or copied files behind.
    [IO.File]::WriteAllBytes($model, (New-TestModel 1))
    $version = Join-Path $checkout 'src/version.bzl'
    $original = [IO.File]::ReadAllBytes($version)
    [IO.File]::WriteAllText($version, '# local work')
    Assert-StageFailure 'catj-version'
    if ((Invoke-TestGit status --porcelain) -cne ' M src/version.bzl' -or
        [IO.File]::ReadAllText($version) -cne '# local work') {
        throw 'Failed patch preflight modified the checkout.'
    }
    [IO.File]::WriteAllBytes($version, $original)

    & $stage -MozcCheckout $checkout
    if (!(Test-Path "$checkout/src/data_manager/oss/catj_english_dictionary.tsv") -or
        (Test-Path "$checkout/src/catj")) { throw 'Unexpected dictionary-only stage.' }
    $copy = Join-Path $checkout 'src/catj/catj_commit_tracker.cc'
    [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($copy))
    [IO.File]::WriteAllText($copy, '// unrecognized file')
    Assert-StageFailure 'catj_commit_tracker.cc'
    if ([IO.File]::ReadAllText($copy) -cne '// unrecognized file') { throw 'Unrecognized file overwritten.' }
    Copy-Item -LiteralPath (Join-Path $repo 'native/mozc/catj_commit_tracker.cc') -Destination $copy
    & $stage -MozcCheckout $checkout -ModelPath $model
    if ([IO.File]::ReadAllText($version).Contains("`r")) { throw 'Mozc line endings changed.' }
    if ([IO.File]::ReadAllText($version) -notmatch '(?m)^BUILD_OSS = 6395$') {
        throw 'Expected BUILD_OSS = 6395 after staging.'
    }
    $gui = [IO.File]::ReadAllText((Join-Path $checkout 'src/gui/base/util.cc'))
    if (!$gui.Contains('QStringLiteral("CatJapaneseInput")')) {
        throw 'Missing CatJapaneseInput product name in the Qt dialogs.'
    }
    foreach ($file in 'catj/catj_commit_tracker.cc', 'catj/catj_core.lib',
             'catj/catj_efficiency.h', 'catj/catj_efficiency.cc', 'win32/catj/efficiency_log.cc',
             'gui/config_dialog/catj_efficiency_dialog.cc',
             'catj/update/Updater.cs', 'catj/update/public-key.xml', 'catj/installer/SelectInputMethod.cs',
             'win32/catj/catj_tip_x86.lib', 'win32/catj/catj_tip_x64.lib',
             'catj/catj_rust.h', 'catj/catj_rust.cc', 'win32/catj/input_scope.h',
             'engine/catj_reranker.cc', 'win32/tip/catj_context_preview_window.cc',
             'win32/tip/catj_tsf_edit_test.cc') {
        if (!(Test-Path -LiteralPath "$checkout/src/$file")) { throw "Missing $file" }
    }
    $source = [IO.File]::ReadAllBytes($copy)
    [IO.File]::WriteAllText($copy, '// local work')
    [IO.File]::WriteAllBytes($model, (New-TestModel 2))
    Assert-StageFailure 'catj_commit_tracker.cc'
    if ([IO.File]::ReadAllText($copy) -cne '// local work' -or
        (Get-Item -LiteralPath "$checkout/src/catj/catj-model.bin").Length -ne 1072752) {
        throw 'Local work was overwritten or the model was partially updated.'
    }
    [IO.File]::WriteAllBytes($copy, $source)
    & $stage -MozcCheckout $checkout -ModelPath $model
    Invoke-TestGit diff --check
    Invoke-TestGit add -f -- src
    & $stage -MozcCheckout $checkout -ModelPath $model
    Invoke-TestGit diff --exit-code --stat

    # The original 6386 installer may already be staged.
    Invoke-TestGit apply --reverse (Join-Path $tools 'catj-input-method.patch')
    foreach ($delta in $rollbacks) {
        Invoke-TestGit apply --reverse (Join-Path $tools "catj-$delta.patch")
        if ($delta -eq 'upgrade-6387') { break }
    }
    & $stage -MozcCheckout $checkout -ModelPath (Join-Path $checkout 'src/catj/catj-model.bin')
    Invoke-TestGit diff --exit-code --stat

    # Recreate every earlier stage by undoing the production sequence in reverse.
    for ($i = 0; $i -lt $rollbacks.Count; $i++) {
        Invoke-TestGit apply --reverse (Join-Path $tools 'catj-input-method.patch')
        Invoke-TestGit apply --reverse (Join-Path $tools 'catj-installer.patch')
        foreach ($delta in $rollbacks[0..$i]) {
            Invoke-TestGit apply --reverse (Join-Path $tools "catj-$delta.patch")
        }
        & $stage -MozcCheckout $checkout -ModelPath $model
        Invoke-TestGit diff --exit-code --stat
    }
    Write-Output "Dictionary, full, repeated and all $($rollbacks.Count) upgrade stages passed."
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -match '^catj-stage-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
