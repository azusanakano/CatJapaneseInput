[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $MozcCheckout,
    [string] $ModelPath
)

$ErrorActionPreference = 'Stop'
$checkout = (Resolve-Path -LiteralPath $MozcCheckout).Path
$model = $null
if ($PSBoundParameters.ContainsKey('ModelPath')) {
    $model = Get-Item -LiteralPath $ModelPath
    if ($model.PSIsContainer -or $model.Length -notin 1072752, 1082224) {
        throw 'Pass a binary model produced by tools/mozc/export-model.mjs.'
    }
}
$head = git -C $checkout rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $head -ne 'a4541df29db443b49f81cf54665873b68fde9efa') {
    throw 'The checkout must be at the pinned Mozc commit.'
}

function Test-CatjPatchApplied([string] $Name) {
    $patch = Join-Path $PSScriptRoot $Name
    git -C $checkout apply --check --reverse $patch 2>$null
    return $LASTEXITCODE -eq 0
}

function Apply-CatjPatch([string] $Name) {
    if (Test-CatjPatchApplied $Name) { return }
    $patch = Join-Path $PSScriptRoot $Name
    git -C $checkout apply --check --whitespace=error $patch
    if ($LASTEXITCODE -ne 0) { throw "Patch preflight failed: $Name" }
    git -C $checkout apply --whitespace=error $patch
    if ($LASTEXITCODE -ne 0) { throw "Patch did not apply: $Name" }
}

$source = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../native/mozc')).Path
Apply-CatjPatch 'catj-english-dictionary.patch'
$entries = @(
    foreach ($dictionary in @(
        'english-dictionary.tsv'
        'katakana-english-terms-dictionary.tsv'
        'listed-companies-dictionary.tsv'
        'manga-dictionary.tsv'
        'incident-dictionary.tsv'
        'statistics-dictionary.tsv'
    )) {
        [IO.File]::ReadAllLines((Join-Path $source $dictionary))
    }
)
# The composer sends the reading in the current kana mode.
$katakanaEntries = foreach ($entry in $entries) {
    $tab = $entry.IndexOf("`t")
    $reading = $entry.Substring(0, $tab)
    $definition = $entry.Substring($tab)
    $katakana = [Microsoft.VisualBasic.Strings]::StrConv($reading, 'Katakana', 0x0411)
    $halfwidth = [Microsoft.VisualBasic.Strings]::StrConv($katakana, 'Narrow', 0x0411)
    $katakana + $definition
    $halfwidth + $definition + "`tCATJ_LITERAL_READING"
}
[IO.File]::WriteAllLines((Join-Path $checkout 'src/data_manager/oss/catj_english_dictionary.tsv'),
    [string[]] ($entries + $katakanaEntries))
if ($null -eq $model) { return }

Apply-CatjPatch 'catj-brand.patch'
Apply-CatjPatch 'catj-context-licenses.patch'
$caretPatch = 'catj-caret-context.patch'
$fieldPatch = 'catj-field-context.patch'
$editPatch = 'catj-context-preview-edit.patch'
$appearancePatch = 'catj-context-preview-appearance.patch'
$transparencyPatch = 'catj-context-preview-transparency.patch'
$startupFixVersionPatch = 'catj-version-6372.patch'
$inputHistoryVersionPatch = 'catj-version-6373.patch'
$previewVersionPatch = 'catj-version-6374.patch'
$fullHistoryVersionPatch = 'catj-version-6375.patch'
$previousReleaseVersionPatch = 'catj-version-6376.patch'
$releaseVersionPatch = 'catj-version-6377.patch'
$correctionReleaseVersionPatch = 'catj-version-6378.patch'
$historyCapacityVersionPatch = 'catj-version-6379.patch'
$historyOnlyVersionPatch = 'catj-version-6380.patch'
$retypeVersionPatch = 'catj-version-6381.patch'
# The preview patches share hunks with earlier patches. Check the newest
# applied patch first so an existing checkout can be staged again.
$retypeVersionApplied = Test-CatjPatchApplied $retypeVersionPatch
$historyOnlyVersionApplied = $retypeVersionApplied -or
    (Test-CatjPatchApplied $historyOnlyVersionPatch)
$correctionVersionApplied = $historyOnlyVersionApplied -or
    (Test-CatjPatchApplied $historyCapacityVersionPatch) -or
    (Test-CatjPatchApplied $correctionReleaseVersionPatch)
$transparencyPatchApplied = $correctionVersionApplied -or
    (Test-CatjPatchApplied $releaseVersionPatch) -or
    (Test-CatjPatchApplied $previousReleaseVersionPatch) -or
    (Test-CatjPatchApplied $fullHistoryVersionPatch) -or
    (Test-CatjPatchApplied $previewVersionPatch) -or
    (Test-CatjPatchApplied $inputHistoryVersionPatch) -or
    (Test-CatjPatchApplied $startupFixVersionPatch) -or
    (Test-CatjPatchApplied $transparencyPatch)
$appearancePatchApplied = $transparencyPatchApplied -or
    (Test-CatjPatchApplied $appearancePatch)
$fieldPatchApplied = $appearancePatchApplied -or
    (Test-CatjPatchApplied $fieldPatch)
if (-not $fieldPatchApplied -and -not (Test-CatjPatchApplied $caretPatch) -and
    -not (Test-CatjPatchApplied $editPatch)) {
    $fieldsPatch = 'catj-context-preview-fields.patch'
    if (-not (Test-CatjPatchApplied $fieldsPatch)) {
        $settingsPatch = 'catj-context-settings.patch'
        if (-not (Test-CatjPatchApplied $settingsPatch)) {
            Apply-CatjPatch 'catj-context-package.patch'
            Apply-CatjPatch $settingsPatch
        }
        $previewPatch = 'catj-context-preview.patch'
        if (-not (Test-CatjPatchApplied $previewPatch)) {
            Apply-CatjPatch 'catj-context-server.patch'
            Apply-CatjPatch 'catj-context-tsf.patch'
            Apply-CatjPatch $previewPatch
        }
        Apply-CatjPatch $fieldsPatch
    }
    Apply-CatjPatch $editPatch
}
if (-not $fieldPatchApplied) {
    Apply-CatjPatch $caretPatch
    Apply-CatjPatch $fieldPatch
}
if (-not $transparencyPatchApplied) {
    $versionPatch = 'catj-version-6370.patch'
    if (-not (Test-CatjPatchApplied $versionPatch)) {
        Apply-CatjPatch 'catj-version-6369.patch'
        Apply-CatjPatch $versionPatch
    }
    if (-not $appearancePatchApplied) {
        Apply-CatjPatch $appearancePatch
    }
    Apply-CatjPatch $transparencyPatch
}
$historyServerPatch = 'catj-input-history-server.patch'
$historyEnginePatch = 'catj-input-history-engine.patch'
$historySemanticPatch = 'catj-input-history-semantic.patch'
$historyTsfPatch = 'catj-input-history-tsf.patch'
$historyPreviewEnginePatch = 'catj-history-preview-engine.patch'
$historyPreviewTsfPatch = 'catj-history-preview-tsf.patch'
$fullHistoryPatch = 'catj-full-input-history.patch'
$correctionEnginePatch = 'catj-correction-engine.patch'
$correctionCommitPatch = 'catj-correction-commit.patch'
$extendedHistoryPatch = 'catj-extended-input-history.patch'
$historyOnlyPredictionPatch = 'catj-history-only-prediction.patch'
$extendedHistoryApplied = (Test-CatjPatchApplied $historyOnlyPredictionPatch) -or
    (Test-CatjPatchApplied $extendedHistoryPatch)
$correctionEngineApplied = $extendedHistoryApplied -or
    (Test-CatjPatchApplied $correctionEnginePatch)
$correctionCommitApplied = $extendedHistoryApplied -or
    (Test-CatjPatchApplied $correctionCommitPatch)
$fullHistoryApplied = $correctionEngineApplied -or
    (Test-CatjPatchApplied $fullHistoryPatch)
$historyPreviewTsfApplied = $correctionCommitApplied -or
    (Test-CatjPatchApplied $historyPreviewTsfPatch)
$historySemanticApplied = $fullHistoryApplied -or
    (Test-CatjPatchApplied $historyPreviewEnginePatch) -or
    (Test-CatjPatchApplied $historySemanticPatch)
if (-not (Test-CatjPatchApplied $historyServerPatch) -and
    -not (Test-CatjPatchApplied $historyEnginePatch) -and
    -not $historySemanticApplied) {
    Apply-CatjPatch 'catj-input-prediction-server.patch'
}
if (-not $historyPreviewTsfApplied -and -not (Test-CatjPatchApplied $historyTsfPatch)) {
    Apply-CatjPatch 'catj-input-prediction-tsf.patch'
}
if (-not $correctionVersionApplied -and
    -not (Test-CatjPatchApplied $releaseVersionPatch)) {
    if (-not (Test-CatjPatchApplied $previousReleaseVersionPatch)) {
        if (-not (Test-CatjPatchApplied $fullHistoryVersionPatch)) {
            if (-not (Test-CatjPatchApplied $previewVersionPatch)) {
                if (-not (Test-CatjPatchApplied $inputHistoryVersionPatch)) {
                    Apply-CatjPatch $startupFixVersionPatch
                    Apply-CatjPatch $inputHistoryVersionPatch
                }
                Apply-CatjPatch $previewVersionPatch
            }
            Apply-CatjPatch $fullHistoryVersionPatch
        }
        Apply-CatjPatch $previousReleaseVersionPatch
    }
    Apply-CatjPatch $releaseVersionPatch
}
if (-not $correctionVersionApplied) {
    Apply-CatjPatch $correctionReleaseVersionPatch
}
if (-not $historyOnlyVersionApplied) {
    Apply-CatjPatch $historyCapacityVersionPatch
}
if (-not $retypeVersionApplied) {
    Apply-CatjPatch $historyOnlyVersionPatch
}
Apply-CatjPatch 'catj-context-settings-layout.patch'
if (-not $correctionCommitApplied) {
    Apply-CatjPatch $historyServerPatch
}
if (-not $historySemanticApplied) {
    Apply-CatjPatch $historyEnginePatch
    Apply-CatjPatch $historySemanticPatch
}
if (-not $fullHistoryApplied) {
    Apply-CatjPatch $historyPreviewEnginePatch
    Apply-CatjPatch $fullHistoryPatch
}
if (-not $historyPreviewTsfApplied) {
    Apply-CatjPatch $historyTsfPatch
    Apply-CatjPatch $historyPreviewTsfPatch
}
if (-not $correctionEngineApplied) {
    Apply-CatjPatch $correctionEnginePatch
}
if (-not $correctionCommitApplied) {
    Apply-CatjPatch $correctionCommitPatch
}
if (-not $extendedHistoryApplied) {
    Apply-CatjPatch $extendedHistoryPatch
}
Apply-CatjPatch $historyOnlyPredictionPatch
Apply-CatjPatch 'catj-retype-server.patch'
Apply-CatjPatch 'catj-retype-tsf.patch'
Apply-CatjPatch $retypeVersionPatch

$target = Join-Path $checkout 'src/catj'
New-Item -ItemType Directory -Path $target -Force | Out-Null
foreach ($file in @('BUILD.bazel', 'catj_context.h', 'catj_context.cc', 'catj_context_test.cc',
                    'catj_context_model.h', 'catj_context_model.cc', 'catj_context_model_test.cc',
                    'catj_correction_history.h', 'catj_correction_history.cc',
                    'catj_correction_history_test.cc',
                    'catj_packaged_model.h', 'catj_packaged_model.cc')) {
    Copy-Item -LiteralPath (Join-Path $source $file) -Destination (Join-Path $target $file) -Force
}
$win32Target = Join-Path $checkout 'src/win32/catj'
New-Item -ItemType Directory -Path $win32Target -Force | Out-Null
foreach ($file in @('BUILD.bazel', 'caret_context.h', 'caret_context.cc',
                    'visible_text.h', 'visible_text.cc', 'capture_lease.h',
                    'field_context.h', 'field_context_test.cc',
                    'input_history.h', 'input_history.cc', 'input_history_test.cc')) {
    Copy-Item -LiteralPath (Join-Path $source "win32/$file") -Destination $win32Target -Force
}
$utf8proc = 'third_party/utf8proc'
$vendor = Join-Path $target $utf8proc
New-Item -ItemType Directory -Path $vendor -Force | Out-Null
foreach ($file in @('utf8proc.c', 'utf8proc.h', 'utf8proc_data.c', 'LICENSE.md')) {
    Copy-Item -LiteralPath (Join-Path $source "$utf8proc/$file") -Destination (Join-Path $vendor $file) -Force
}
Copy-Item -LiteralPath $model.FullName -Destination (Join-Path $target 'catj-model.bin') -Force
