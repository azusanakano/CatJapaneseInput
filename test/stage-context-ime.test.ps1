#Requires -Version 7.0
[CmdletBinding()]
param([Parameter(Mandatory)][string] $MozcCheckout)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$stage = Join-Path $repo 'tools/mozc/stage-context-ime.ps1'
$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-stage-' + [guid]::NewGuid().ToString('N')))
$checkout = Join-Path $work.FullName 'mozc'

function Invoke-TestGit {
    & git -C $checkout @args
    if ($LASTEXITCODE) { throw "git failed: $args" }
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

    & $stage -MozcCheckout $checkout
    if (!(Test-Path "$checkout/src/data_manager/oss/catj_english_dictionary.tsv") -or
        (Test-Path "$checkout/src/catj")) { throw 'Unexpected dictionary-only stage.' }
    & $stage -MozcCheckout $checkout -ModelPath $model
    foreach ($file in 'catj/catj_commit_tracker.cc', 'win32/catj/history_storage.cc',
             'engine/catj_reranker.cc', 'win32/tip/catj_context_preview_window.cc') {
        if (!(Test-Path -LiteralPath "$checkout/src/$file")) { throw "Missing $file" }
    }
    Invoke-TestGit diff --check
    Invoke-TestGit add -f -- src
    & $stage -MozcCheckout $checkout -ModelPath $model
    Invoke-TestGit diff --exit-code --stat

    # Recreate both 6382 revisions and the 6381 tree, newest first.
    $rollbacks = '6382-context', '6382', '6381'
    for ($i = 0; $i -lt $rollbacks.Count; $i++) {
        foreach ($delta in $rollbacks[0..$i]) {
            Invoke-TestGit apply --reverse (Join-Path $repo "tools/mozc/catj-upgrade-$delta.patch")
        }
        & $stage -MozcCheckout $checkout -ModelPath $model
        Invoke-TestGit diff --exit-code --stat
    }
    Write-Output 'Dictionary, full, repeated and 6381/6382 upgrade stages passed.'
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -match '^catj-stage-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
