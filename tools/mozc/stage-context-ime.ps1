#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $MozcCheckout,
    [string] $ModelPath
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$checkout = (Resolve-Path -LiteralPath $MozcCheckout).Path
$repository = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$source = Join-Path $repository 'native/mozc'
$installerPatches = @('installer', 'input-method')

# Match ContextModel::Load. The actual dictionary digest is checked after Bazel builds mozc.data.
function Read-CatjModel([string] $Path) {
    $model = Get-Item -LiteralPath $Path
    if ($model.PSIsContainer -or $model.Length -notin 1072752, 1082224) {
        throw 'Pass a binary model produced by tools/mozc/export-model.mjs.'
    }
    $bytes = [IO.File]::ReadAllBytes($model.FullName)
    $version = [BitConverter]::ToUInt32($bytes, 8)
    if ([Text.Encoding]::ASCII.GetString($bytes, 0, 8) -cne 'CATJINT8' -or
        !(($version -eq 1 -and $bytes.Length -eq 1072752) -or ($version -eq 2 -and $bytes.Length -eq 1082224)) -or
        [BitConverter]::ToUInt32($bytes, 12) -ne 0x00110000 -or
        [Text.Encoding]::ASCII.GetString($bytes, 16, 64) -cnotmatch '^[0-9a-f]{64}$' -or
        [BitConverter]::ToUInt64($bytes, 80) -gt 3) { # Mode byte and seven reserved bytes.
        throw 'Invalid model header, version, dictionary digest or mode flags.'
    }
    $overflow = [Math]::Pow(2, 128) - [Math]::Pow(2, 103)
    for ($offset = 88; $offset -lt 144; $offset += 8) {
        $scale = [BitConverter]::ToDouble($bytes, $offset)
        if (![double]::IsFinite($scale) -or $scale -le 0 -or $scale * 127 -ge $overflow) {
            throw "Invalid model scale at offset $offset."
        }
    }
    if ([Array]::IndexOf($bytes, [byte] 0x80, 144) -ge 0) { throw 'Invalid INT8 model weight.' }
    return ,$bytes
}

$model = $null
if ($PSBoundParameters.ContainsKey('ModelPath')) { $model = Read-CatjModel $ModelPath }
$head = git -C $checkout rev-parse HEAD
if ($LASTEXITCODE -ne 0 -or $head -ne 'a4541df29db443b49f81cf54665873b68fde9efa') {
    throw 'The checkout must be at the pinned Mozc commit.'
}

function Apply-CatjPatch([string] $Name) {
    $patch = Join-Path $PSScriptRoot $Name
    git -C $scratch apply --check --reverse $patch 2>$null
    if ($LASTEXITCODE -eq 0) { return }
    $output = git -C $scratch apply --whitespace=error $patch 2>&1
    if ($LASTEXITCODE) { throw "Patch preflight failed: $Name. $output" }
}

function Initialize-CatjPatchTree {
    $components = @('english-dictionary')
    $updates = @()
    if ($null -ne $model) {
        $components += 'brand', 'product-name', 'context-licenses', 'protocol', 'engine', 'session', 'tsf', 'settings', 'version'
        # Upgrades depend on earlier steps within the same build number.
        $updates = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'catj-upgrades.txt')
    }
    $names = $components + $updates
    if ($null -ne $model) { $names += $installerPatches }
    [string[]] $patches = foreach ($name in $names) {
        $patch = Join-Path $PSScriptRoot "catj-$name.patch"
        if (!(Test-Path -LiteralPath $patch -PathType Leaf)) { throw "Missing required Mozc patch: $patch" }
        $patch
    }
    git -C $scratch init --quiet
    if ($LASTEXITCODE) { throw 'Cannot initialize patch preflight.' }
    Copy-Item -LiteralPath (Join-Path $checkout '.gitattributes') -Destination $scratch
    $stats = git -C $scratch apply --numstat @patches
    if ($LASTEXITCODE) { throw 'Cannot list patch targets.' }
    # These patches edit existing Mozc files only. Start with the caller's versions
    # so unrelated local edits survive and every upgrade is checked in order.
    foreach ($row in $stats) {
        $path = ($row -split "`t")[-1]
        if ($path -notmatch '^src/[\w./-]+$' -or $path.Contains('..')) { throw "Unexpected patch target: $path" }
        if ($original.ContainsKey($path)) { continue }
        $copy = Join-Path $scratch $path
        [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($copy))
        Copy-Item -LiteralPath (Join-Path $checkout $path) -Destination $copy
        $original[$path] = (Get-FileHash -LiteralPath $copy).Hash
    }
    # Peel off the overlapping WiX patches newest first. A 6386 checkout
    # may already have the original installer patch without input selection.
    if ($null -ne $model) {
        for ($i = $installerPatches.Count - 1; $i -ge 0; --$i) {
            $overlay = Join-Path $PSScriptRoot "catj-$($installerPatches[$i]).patch"
            git -C $scratch apply --check --reverse $overlay 2>$null
            if ($LASTEXITCODE) { continue }
            git -C $scratch apply --reverse $overlay
            if ($LASTEXITCODE) { throw "Cannot prepare the existing installer patch: $overlay" }
        }
    }
    # Check all current components together on repeat runs. Older or partial
    # stages still need the ordered upgrades and individual patch diagnostics.
    if ($updates.Count -gt 0) {
        $componentPatches = $patches[0..($components.Count - 1)]
        git -C $scratch apply --check --reverse @componentPatches 2>$null
        if ($LASTEXITCODE -eq 0) { return }
    }
    foreach ($update in $updates) {
        $patch = Join-Path $PSScriptRoot "catj-$update.patch"
        git -C $scratch apply --check --whitespace=error $patch 2>$null
        if ($LASTEXITCODE -eq 0) {
            git -C $scratch apply --whitespace=error $patch
            if ($LASTEXITCODE) { throw "Cannot apply the $update patch." }
        }
    }
    foreach ($component in $components) { Apply-CatjPatch "catj-$component.patch" }
}

function Write-CatjDictionary {
    $names = [IO.File]::ReadAllLines((Join-Path $source 'dictionaries.txt'))
    if (!$names.Length -or @($names | Sort-Object -Unique).Count -ne $names.Length) {
        throw 'Empty or duplicate dictionary list in dictionaries.txt'
    }
    $entries = [Collections.Generic.List[string]]::new()
    $variants = [Collections.Generic.List[string]]::new()
    foreach ($dictionary in $names) {
        if ($dictionary -cnotmatch '^[a-z0-9-]+-dictionary\.tsv$') {
            throw "Invalid dictionary name in dictionaries.txt: $dictionary"
        }
        $rows = [IO.File]::ReadAllLines((Join-Path $source $dictionary))
        if (!$rows.Length) { throw "Empty dictionary file $dictionary." }
        $line = 0
        foreach ($entry in $rows) {
            ++$line
            if ($entry -cnotmatch '^([^\t]+)((?:\t[0-9]+){3}\t[^\t]+)$') {
                throw "Invalid dictionary entry in $dictionary at line $line."
            }
            $reading, $definition = $Matches[1], $Matches[2]
            $katakana = [Microsoft.VisualBasic.Strings]::StrConv($reading, 'Katakana', 0x0411)
            $halfwidth = [Microsoft.VisualBasic.Strings]::StrConv($katakana, 'Narrow', 0x0411)
            $entries.Add($entry)
            $variants.Add($katakana + $definition)
            $variants.Add($halfwidth + $definition + "`tCATJ_LITERAL_READING")
        }
    }
    # Keep the originals first, in the same order as the Linux build.
    $entries.AddRange($variants)
    [IO.File]::WriteAllLines((Join-Path $scratch 'src/data_manager/oss/catj_english_dictionary.tsv'), $entries)
}

function Copy-CatjSources {
    $directories = @{
        '.' = 'catj'
        'win32' = 'win32/catj'
        'engine' = 'engine'
        'gui/config_dialog' = 'gui/config_dialog'
        'win32/tip' = 'win32/tip'
    }
    foreach ($directory in $directories.Keys) {
        $destination = Join-Path $scratch "src/$($directories[$directory])"
        [void] [IO.Directory]::CreateDirectory($destination)
        Get-ChildItem -LiteralPath (Join-Path $source $directory) -File |
            Where-Object { $_.Extension -in '.h', '.cc' -or $_.Name -eq 'BUILD.bazel' } |
            Copy-Item -Destination $destination
    }
    $target = Join-Path $scratch 'src/catj'
    $update = [IO.Directory]::CreateDirectory((Join-Path $target 'update'))
    foreach ($name in 'Updater.cs', 'public-key.xml') {
        Copy-Item -LiteralPath (Join-Path $source "update/$name") -Destination $update.FullName
    }
    $installer = [IO.Directory]::CreateDirectory((Join-Path $target 'installer'))
    Copy-Item -LiteralPath (Join-Path $source 'installer/SelectInputMethod.cs') -Destination $installer.FullName
    # Build the server and both TSF architectures only for a full stage, never for
    # the dictionary-only checkout used by the training pipeline.
    $crate = Join-Path $source 'rust'
    $targetDir = Join-Path $crate 'target'
    $triple = 'x86_64-pc-windows-msvc'
    & cargo build --locked --offline --release --target $triple --target-dir $targetDir --manifest-path (Join-Path $crate 'Cargo.toml')
    if ($LASTEXITCODE -ne 0) { throw "Rust build failed with exit code $LASTEXITCODE." }
    Copy-Item -LiteralPath (Join-Path $targetDir "$triple/release/catj_core.lib") -Destination $target
    foreach ($arch in 'x64', 'x86') {
        $tipTriple = if ($arch -eq 'x86') { 'i686-pc-windows-msvc' } else { $triple }
        & cargo build --locked --offline --release --target $tipTriple --target-dir $targetDir --manifest-path (Join-Path $crate 'tip/Cargo.toml')
        if ($LASTEXITCODE) { throw "Rust TSF build failed for $tipTriple. Install this target with rustup target add $tipTriple." }
        Copy-Item -LiteralPath (Join-Path $targetDir "$tipTriple/release/catj_tip.lib") -Destination (Join-Path $scratch "src/win32/catj/catj_tip_$arch.lib")
    }
    $utf8proc = 'third_party/utf8proc'
    $vendor = Join-Path $target $utf8proc
    [void] [IO.Directory]::CreateDirectory($vendor)
    foreach ($file in @('utf8proc.c', 'utf8proc.h', 'utf8proc_data.c', 'LICENSE.md')) {
        Copy-Item -LiteralPath (Join-Path $source "$utf8proc/$file") -Destination (Join-Path $vendor $file)
    }
    [IO.File]::WriteAllBytes((Join-Path $target 'catj-model.bin'), $model)
}

function Test-CatjLegacyCopy([string] $Path) {
    # Before the manifest was introduced, native files were copied directly.
    if (!(Test-Path -LiteralPath (Join-Path $repository '.git'))) { return $false }
    $relative = $Path -replace '^src/catj/', '' -replace '^src/win32/catj/', 'win32/' -replace '^src/', ''
    $tracked = "native/mozc/$relative"
    $blob = git -C $repository hash-object "--path=$tracked" -- (Join-Path $checkout $Path)
    if ($LASTEXITCODE) { return $false }
    $history = git -C $repository rev-list --objects HEAD -- $tracked
    return $LASTEXITCODE -eq 0 -and $history -ccontains "$blob $tracked"
}

function Publish-CatjStage {
    $manifest = git -C $checkout rev-parse --path-format=absolute --git-path catj-staged-files.json
    if ($LASTEXITCODE) { throw 'Cannot locate the staging manifest.' }
    $known = @{}
    if (Test-Path -LiteralPath $manifest) {
        $known = Get-Content -LiteralPath $manifest -Raw -Encoding utf8 | ConvertFrom-Json -AsHashtable
    }
    $changes = foreach ($file in Get-ChildItem -LiteralPath (Join-Path $scratch 'src') -File -Recurse) {
        $path = [IO.Path]::GetRelativePath($scratch, $file.FullName).Replace('\', '/')
        $destination = Join-Path $checkout $path
        $before = if (Test-Path -LiteralPath $destination) { (Get-FileHash -LiteralPath $destination).Hash }
        $after = (Get-FileHash -LiteralPath $file.FullName).Hash
        if ($original.ContainsKey($path)) {
            if ($before -ne $original[$path]) { throw "File changed during staging: $path" }
        } else {
            if ($before -and $before -ne $after -and $before -ne $known[$path] -and
                ($known.ContainsKey($path) -or !(Test-CatjLegacyCopy $path))) {
                throw "Refusing to overwrite $path. Preserve your local copy outside the checkout or use a fresh checkout."
            }
            $known[$path] = $after
        }
        if ($before -ne $after) { $path }
    }
    foreach ($path in $changes) {
        $destination = Join-Path $checkout $path
        [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
        Copy-Item -LiteralPath (Join-Path $scratch $path) -Destination $destination
    }
    [IO.File]::WriteAllText($manifest, ($known | ConvertTo-Json))
}

$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-preflight-' + [guid]::NewGuid().ToString('N')))
$scratch = $work.FullName
$original = @{}
try {
    Initialize-CatjPatchTree
    if ($null -ne $model) {
        foreach ($name in $installerPatches) { Apply-CatjPatch "catj-$name.patch" }
    }
    Write-CatjDictionary
    if ($null -ne $model) { Copy-CatjSources }
    Publish-CatjStage
} finally {
    if ($work.Parent.FullName -eq $temp -and $work.Name -match '^catj-preflight-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $work.FullName -Recurse -Force
    }
}
