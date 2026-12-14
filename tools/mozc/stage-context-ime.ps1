[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $MozcCheckout,
    [string] $ModelPath
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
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
# Update older staged sources before checking the full component patches.
# The 6381 session/TSF update and the 6382 engine update touch separate files.
foreach ($version in 6381, 6382) {
    $upgrade = Join-Path $PSScriptRoot "catj-upgrade-$version.patch"
    git -C $checkout apply --check --whitespace=error $upgrade 2>$null
    if ($LASTEXITCODE -ne 0) { continue }
    git -C $checkout apply --whitespace=error $upgrade
    if ($LASTEXITCODE -ne 0) { throw "Cannot update the staged $version sources." }
}

# Each patch owns one set of Mozc files. No version-based patch ordering.
foreach ($component in 'protocol', 'engine', 'session', 'tsf', 'settings', 'version') {
    Apply-CatjPatch "catj-$component.patch"
}

# Keep CatJapaneseInput-owned files outside the patches so they can be
# reviewed and tested directly. Copy only native sources and Bazel targets.
$directories = [ordered]@{
    '.' = 'catj'
    'win32' = 'win32/catj'
    'engine' = 'engine'
    'win32/tip' = 'win32/tip'
}
foreach ($directory in $directories.Keys) {
    $destination = Join-Path $checkout "src/$($directories[$directory])"
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    Get-ChildItem -LiteralPath (Join-Path $source $directory) -File |
        Where-Object { $_.Extension -in '.h', '.cc' -or $_.Name -eq 'BUILD.bazel' } |
        Copy-Item -Destination $destination -Force
}
$target = Join-Path $checkout 'src/catj'
$utf8proc = 'third_party/utf8proc'
$vendor = Join-Path $target $utf8proc
New-Item -ItemType Directory -Path $vendor -Force | Out-Null
foreach ($file in @('utf8proc.c', 'utf8proc.h', 'utf8proc_data.c', 'LICENSE.md')) {
    Copy-Item -LiteralPath (Join-Path $source "$utf8proc/$file") -Destination (Join-Path $vendor $file) -Force
}
Copy-Item -LiteralPath $model.FullName -Destination (Join-Path $target 'catj-model.bin') -Force
