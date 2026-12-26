#Requires -Version 7.0
[CmdletBinding()]
param(
    [string] $MozcCheckout = (Join-Path $PSScriptRoot '../../../mozc-catj'),
    [string] $ModelPath,
    [string] $BaselineCheckout,
    [switch] $BuildMsi,
    [switch] $PrepareUpdate,
    [string] $KeyPath = (Join-Path $env:LOCALAPPDATA 'CatJapaneseInput/ReleaseSigning/update-key.dpapi')
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $false
$repository = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
if (!(Test-Path -LiteralPath $MozcCheckout -PathType Container)) {
    throw "Cannot find the Mozc build directory at $MozcCheckout. Specify the existing checkout with -MozcCheckout."
}
$checkout = (Resolve-Path -LiteralPath $MozcCheckout).Path
$source = Join-Path $checkout 'src'
if ($PrepareUpdate) {
    if (!(Test-Path -LiteralPath $KeyPath -PathType Leaf)) {
        throw "Use the original signing account and update key (-KeyPath). Missing key at $KeyPath."
    }
    $KeyPath = (Resolve-Path -LiteralPath $KeyPath).Path
}
if (!$ModelPath) { $ModelPath = Join-Path $source 'catj/catj-model.bin' }
if (!(Test-Path -LiteralPath $ModelPath -PathType Leaf)) {
    throw "Cannot find the trained model at $ModelPath. Specify the existing model with -ModelPath."
}
$model = (Resolve-Path -LiteralPath $ModelPath).Path
$modelHash = (Get-FileHash -LiteralPath $model -Algorithm SHA256).Hash
if ($BaselineCheckout) { $BaselineCheckout = (Resolve-Path -LiteralPath $BaselineCheckout).Path }

function Invoke-CatjBazel([string] $Command, [string[]] $Targets) {
    Push-Location -LiteralPath $source
    try {
        & bazelisk --nowindows_enable_symlinks $Command --config=release_build --platforms=//:windows-x86_64 @Targets
        if ($LASTEXITCODE -ne 0) { throw "Bazel $Command failed with exit code $LASTEXITCODE." }
    } finally { Pop-Location }
}

function Test-CatjModelDictionary([string] $BinaryDirectory) {
    $dictionary = Join-Path $BinaryDirectory 'data_manager/oss/mozc.data'
    $hash = (Get-FileHash -LiteralPath $dictionary -Algorithm SHA256).Hash.ToLowerInvariant()
    $stagedModel = Join-Path $source 'catj/catj-model.bin'
    if ((Get-FileHash -LiteralPath $stagedModel -Algorithm SHA256).Hash -cne $modelHash) {
        throw 'The staged model changed after validation.'
    }
    $bytes = [IO.File]::ReadAllBytes($stagedModel)
    if ($bytes.Length -lt 80 -or [Text.Encoding]::ASCII.GetString($bytes, 0, 8) -cne 'CATJINT8' -or
        [Text.Encoding]::ASCII.GetString($bytes, 16, 64) -cne $hash) {
        throw "The staged model does not match the built dictionary (SHA-256 $hash)."
    }
}

function Invoke-CatjNodeTests([string] $BinaryDirectory) {
    $probe = Get-Item -LiteralPath (Join-Path $BinaryDirectory 'catj/context_model_probe.exe')
    $previousProbe = $env:CATJ_NATIVE_MODEL_TEST
    $previousCheckout = $env:CATJ_MOZC_CHECKOUT
    Push-Location -LiteralPath $repository
    try {
        $env:CATJ_NATIVE_MODEL_TEST = $probe.FullName
        if ($BaselineCheckout) { $env:CATJ_MOZC_CHECKOUT = $BaselineCheckout }
        & node --test
        if ($LASTEXITCODE -ne 0) { throw "Node tests failed with exit code $LASTEXITCODE." }
    } finally {
        $env:CATJ_NATIVE_MODEL_TEST = $previousProbe
        $env:CATJ_MOZC_CHECKOUT = $previousCheckout
        Pop-Location
    }
}

function Invoke-CatjSmokeTests([string] $BinaryDirectory) {
    $handler = Join-Path $BinaryDirectory 'session/session_handler_main.exe'
    $fixtures = Get-ChildItem -LiteralPath (Join-Path $repository 'test/fixtures') -File -Filter 'mozc-*.tsv' | Sort-Object Name
    if (!$fixtures) { throw 'No Mozc smoke fixtures found.' }
    $temp = (Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName
    $work = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-smoke-' + [guid]::NewGuid().ToString('N')))
    Push-Location -LiteralPath $work.FullName
    try {
        foreach ($fixture in $fixtures) {
            $commands = [IO.File]::ReadAllText($fixture.FullName)
            if ($commands -cnotmatch '(?m)^EXPECT_') {
                throw "No expectations in $($fixture.Name)."
            }
            # The pinned handler also reports success for unreadable input. SHOW prints
            # the cursor in parentheses, proving it reached the end of the fixture.
            $inputFile = Join-Path $work.FullName $fixture.Name
            [IO.File]::WriteAllText($inputFile, $commands.TrimEnd("`r", "`n") + "`nSHOW`n")
            # The handler creates its own profile. Abseil reads UTF-8 paths from an ASCII-named flag file.
            $profile = Join-Path $work.FullName $fixture.BaseName
            [IO.File]::WriteAllLines((Join-Path $work.FullName 'session.flags'), @(
                '--dictionary=oss', '--test', "--profile=$profile", "--input=$inputFile"
            ))
            $output = & $handler --flagfile=session.flags
            if ($LASTEXITCODE -ne 0 -or !($output -match '\([0-9]+\)$')) {
                throw "$($fixture.Name) failed with exit code $LASTEXITCODE or missing SHOW output.`n$($output -join "`n")"
            }
            Write-Output "Passed $($fixture.Name)"
        }
    } finally {
        Pop-Location
        if ($work.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator($temp) -and
            $work.Name -match '^catj-smoke-[0-9a-f]{32}$') {
            Remove-Item -LiteralPath $work.FullName -Recurse -Force
        }
    }
}

function Read-CatjMsiRow($Database, [string] $Query, [int] $ColumnCount) {
    # The caller selects a single row. Return plain strings
    # so no record or view has to outlive the query.
    $view = $Database.OpenView($Query)
    $record = $extra = $null
    try {
        [void] $view.Execute()
        $record = $view.Fetch()
        if (!$record) { throw "Missing MSI row for $Query." }
        $extra = $view.Fetch()
        if ($extra) { throw "Multiple MSI rows for $Query." }
        for ($i = 1; $i -le $ColumnCount; ++$i) { $record.StringData($i) }
    } finally {
        if ($extra) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($extra) }
        if ($record) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($record) }
        try { [void] $view.Close() }
        finally { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($view) }
    }
}

function Publish-CatjUpdate([string] $Folder, [string] $Destination, [string] $Manifest,
                            [string] $Latest, [string] $PreviousHash) {
    $dist = [IO.Path]::GetDirectoryName($Latest)
    # Serialize only the final check and renames. Two concurrent builds
    # must not both publish against the same previous version.
    $lock = [IO.FileStream]::new((Join-Path $dist '.catj-update.lock'), 'CreateNew',
        'ReadWrite', 'None', 4096, [IO.FileOptions]::DeleteOnClose)
    try {
        if ((Get-FileHash -LiteralPath $Latest).Hash -cne $PreviousHash) {
            throw 'Update metadata changed during signing.'
        }
        [IO.Directory]::Move($Folder, $Destination)
        try {
            [IO.File]::Move($Manifest, $Latest, $true)
        } catch {
            # Return only the directory we just published to the caller's
            # staging area. An existing release is never overwritten.
            [IO.Directory]::Move($Destination, $Folder)
            throw
        }
    } finally { $lock.Dispose() }
}

function New-CatjUpdate([string] $MsiPath, [string] $Version, [string] $Hash) {
    $dist = Join-Path $repository 'dist'
    $latest = Join-Path $dist 'latest-x64.txt'
    $name = "CatJapaneseInput-$Version"
    $destination = Join-Path $dist $name
    if (Test-Path -LiteralPath $destination) { throw "Release directory already exists: $destination" }
    $previousHash = (Get-FileHash -LiteralPath $latest).Hash
    # Reproduce the client's download layout in a private staging directory.
    # Keep the published manifest intact until the same updater accepts both
    # signatures, the version increase and the exact MSI bytes.
    $work = New-Item -ItemType Directory -Path (Join-Path $dist ('.catj-update-' + [guid]::NewGuid().ToString('N')))
    try {
        $folder = [IO.Directory]::CreateDirectory((Join-Path $work.FullName $name))
        $fileName = "$name-Windows-x64-unsigned.msi"
        $package = Join-Path $folder.FullName $fileName
        $manifest = Join-Path $work.FullName 'latest-x64.txt'
        [IO.File]::Copy($MsiPath, $package)
        (Get-Item -LiteralPath $package).IsReadOnly = $false
        $digest = (Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($digest -ne $Hash) { throw 'MSI changed after verification.' }
        [IO.File]::WriteAllText("$package.sha256", "$digest  $fileName`n", [Text.Encoding]::ASCII)
        & (Join-Path $PSScriptRoot 'sign-update.ps1') -MsiPath $package -KeyPath $KeyPath -OutputPath $manifest | Out-Null
        & (Join-Path $repository 'test/updater.test.ps1') -ManifestPath $manifest -PreviousManifestPath $latest
        Publish-CatjUpdate -Folder $folder.FullName -Destination $destination `
            -Manifest $manifest -Latest $latest -PreviousHash $previousHash
        Write-Output "Prepared CatJapaneseInput $Version for publication."
        Write-Output (Join-Path $destination $fileName)
        Write-Output (Join-Path $destination "$fileName.sha256")
        Write-Output $latest
    } finally {
        if ($work.Parent.FullName -eq $dist -and $work.Name -match '^\.catj-update-[0-9a-f]{32}$') {
            Remove-Item -LiteralPath $work.FullName -Recurse -Force
        }
    }
}

function Test-CatjMsi([string] $BinaryDirectory) {
    $msi = Get-Item -LiteralPath (Join-Path $BinaryDirectory 'win32/installer/CatJapaneseInput64.msi')
    $versionFile = Get-Content -LiteralPath (Join-Path $source 'version.bzl') -Raw
    $parts = foreach ($field in 'MAJOR', 'MINOR', 'BUILD_OSS', 'REVISION') {
        if ($versionFile -notmatch "(?m)^$field = (\d+)\s*$") { throw "Missing $field in version.bzl." }
        $Matches[1]
    }
    $version = $parts -join '.'
    $installer = $db = $summary = $null
    try {
        # Open the MSI database read-only. No installation or registration takes place.
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $db = $installer.OpenDatabase($msi.FullName, 0)
        $summary = $db.SummaryInformation(0)
        if ($summary.Property(7) -notlike 'x64;*') { throw 'Expected an x64 package.' }
        foreach ($property in 'ProductName', 'ProductVersion') {
            $value = Read-CatjMsiRow $db "SELECT Value FROM Property WHERE Property='$property'" 1
            $expected = if ($property -eq 'ProductName') { 'CatJapaneseInput' } else { $version }
            if ($value -cne $expected) { throw "Expected $property $expected, found $value." }
        }
        # Retain the UpgradeCode of the x64 packages shipped since 6383.
        $family = Read-CatjMsiRow $db "SELECT Value FROM Property WHERE Property='UpgradeCode'" 1
        if ($family -ne '{14DD2EDC-A59A-48B3-B176-F9EED6F26772}') { throw 'Unexpected MSI UpgradeCode.' }
        # Match both WiX UpgradeVersion ranges. The existing package includes
        # both endpoints (0x100 | 0x200) and only detects newer versions (2).
        $rules = @{
            UPGRADING = @('0.0.0.0', $version, 0x300)
            NEWERVERSIONDETECTED = @($version, '', 2)
        }
        foreach ($property in $rules.Keys) {
            $sql = "SELECT UpgradeCode, VersionMin, VersionMax, Attributes, Language, Remove FROM Upgrade WHERE ActionProperty='$property'"
            $code, $min, $max, $flags, $language, $remove = Read-CatjMsiRow $db $sql 6
            $expectedMin, $expectedMax, $expectedFlags = $rules[$property]
            if ($code -ne $family -or $min -ne $expectedMin -or $max -ne $expectedMax -or
                [int] $flags -ne $expectedFlags -or $language -or $remove) {
                throw "Unexpected MSI upgrade rule for $property."
            }
        }
        # Conditions are case-sensitive for MSI properties. Check the compiled
        # sequence too, including the boundaries where the new files go live.
        $steps = [ordered] @{
            FindRelatedProducts = ''
            NewerVersionError = 'NEWERVERSIONDETECTED'
            ShutdownServer = ''
            InstallValidate = ''
            InstallFiles = ''
            InstallExecute = ''
            CheckUpgradeFiles = 'UPGRADING AND NOT Installed AND NOT REMOVE AND NOT UPGRADINGPRODUCTCODE'
            SuppressUpgradeReboot = 'UPGRADING AND CatjUpgradeReady AND NOT REBOOT'
            RemoveExistingProducts = ''
            RestoreServiceState = '(NOT (REMOVE="ALL"))'
            RegisterTIP64 = '(NOT (REMOVE="ALL")) AND (VersionNT64)'
            EnableTipProfile = 'NOT Installed AND NOT REMOVE AND NOT UPGRADINGPRODUCTCODE'
            InstallFinalize = ''
            RestartCatjServer = 'UPGRADING AND CatjServerReady AND NOT REMOVE AND NOT UPGRADINGPRODUCTCODE'
            SelectCatjInputMethod = 'NOT Installed AND NOT REMOVE AND NOT UPGRADINGPRODUCTCODE'
            ScheduleReboot = '(REMOVE="ALL") AND (NOT UPGRADINGPRODUCTCODE)'
        }
        $previous = 0
        foreach ($action in $steps.Keys) {
            $sql = "SELECT Sequence, Condition FROM InstallExecuteSequence WHERE Action='$action'"
            $sequence, $condition = Read-CatjMsiRow $db $sql 2
            if ([int] $sequence -le $previous) { throw "Unexpected MSI upgrade action order at $action." }
            if ($condition -cne $steps[$action]) { throw "Unexpected MSI condition for $action [$condition]." }
            $previous = [int] $sequence
        }
        # EnableTipProfile runs at commit (0x600). SelectCatjInputMethod is
        # an embedded EXE (2) executed synchronously as the installing user.
        # Flag 0x40 keeps a desktop preference failure from failing the MSI.
        $actions = @{
            NewerVersionError = @(19, '', '4000')  # Type 19 stops installation with MSI error 4000.
            ShutdownServer = @((1 -bor 0x40), 'mozc_installer_helper.dll', 'ShutdownServer')
            CheckUpgradeFiles = @(1, 'mozc_installer_helper.dll', 'CheckUpgradeFiles')
            SuppressUpgradeReboot = @(51, 'REBOOT', 'ReallySuppress')
            EnableTipProfile = @((1 -bor 0x600), 'mozc_installer_helper.dll', 'EnableTipProfile')
            RestartCatjServer = @((18 -bor 0x40), 'catj_broker.exe', '--mode=prelaunch_processes')
            SelectCatjInputMethod = @((2 -bor 0x40), 'catj_select_ime.exe', '--select')
        }
        foreach ($action in $actions.Keys) {
            $sql = "SELECT Type, Source, Target FROM CustomAction WHERE Action='$action'"
            $type, $origin, $target = Read-CatjMsiRow $db $sql 3
            $expectedType, $expectedSource, $expectedTarget = $actions[$action]
            if ([int] $type -ne $expectedType -or $origin -cne $expectedSource -or $target -cne $expectedTarget) {
                throw "Unexpected MSI custom action $action [$type, $origin, $target]."
            }
        }
        [void] (Read-CatjMsiRow $db "SELECT Name FROM Binary WHERE Name='catj_select_ime.exe'" 1)
        $versionedFiles = 'mozc_tip32.dll', 'mozc_tip64.dll', 'catj_update.exe'
        $fixedFiles = 'catj_server.exe', 'catj_broker.exe', 'catj_cache_service.exe', 'catj_renderer.exe', 'catj_tool.exe'
        foreach ($id in $fixedFiles + $versionedFiles) {
            $expectedName = if ($id -in $versionedFiles) { "$version-$id" } else { $id }
            $fileName, $fileVersion = Read-CatjMsiRow $db "SELECT FileName, Version FROM File WHERE File='$id'" 2
            if (($fileName -split '\|')[-1] -cne $expectedName -or $fileVersion -cne $version) {
                throw "Expected $expectedName at version $version in the MSI File table."
            }
        }
        $runEntries = @{
            RunBroker = @('CatJapaneseInput Prelauncher', '"[MozcDir]catj_broker.exe" --mode=prelaunch_processes')
            RunCatjUpdate = @('CatJapaneseInput Update', '"[#catj_update.exe]" --auto')
        }
        foreach ($id in $runEntries.Keys) {
            $sql = "SELECT Root, ``Key``, Name, Value FROM Registry WHERE Registry='$id'"
            $hive, $key, $name, $command = Read-CatjMsiRow $db $sql 4
            $expectedName, $expectedCommand = $runEntries[$id]
            if ($hive -ne '2' -or $key -cne 'Software\Microsoft\Windows\CurrentVersion\Run' -or
                $name -cne $expectedName -or $command -cne $expectedCommand) {
                throw "Unexpected MSI logon command for $id."
            }
        }
        $sql = "SELECT Directory_, Name, Target, Arguments, WkDir FROM Shortcut WHERE Shortcut='CatjUpdateShortcut'"
        $folder, $name, $target, $arguments, $workDir = Read-CatjMsiRow $db $sql 5
        if ($folder -cne 'ProgramMenuFolder' -or ($name -split '\|')[-1] -cne 'CatJapaneseInput の更新' -or
            $target -cne '[#catj_update.exe]' -or $arguments -or $workDir -cne 'MozcDir') {
            throw 'Unexpected MSI CatjUpdateShortcut.'
        }
    } catch {
        throw "MSI verification failed for $($msi.FullName). $($_.Exception.Message)"
    } finally {
        foreach ($item in $summary, $db, $installer) {
            if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
        }
    }
    $hash = (Get-FileHash -LiteralPath $msi.FullName -Algorithm SHA256).Hash
    Write-Output "$hash  $($msi.FullName)"
    if ($PrepareUpdate) { New-CatjUpdate $msi.FullName $version $hash }
}

& cargo test --locked --offline --manifest-path (Join-Path $repository 'native/mozc/rust/Cargo.toml')
if ($LASTEXITCODE -ne 0) { throw "Rust tests failed with exit code $LASTEXITCODE." }
& cargo test --locked --offline --manifest-path (Join-Path $repository 'native/mozc/rust/tip/Cargo.toml')
if ($LASTEXITCODE -ne 0) { throw "Rust TSF tests failed with exit code $LASTEXITCODE." }

# Re-apply to the same pinned tree to exercise the upgrade and idempotent paths.
foreach ($pass in 1..2) {
    & (Join-Path $PSScriptRoot 'stage-context-ime.ps1') -MozcCheckout $checkout -ModelPath $model
}
# With --nowindows_enable_symlinks, Bazel can create a directory junction
# for a file that does not exist yet. Materialize both dictionaries before
# it constructs the runfiles for session_handler_test.
Invoke-CatjBazel build @(
    '//catj:context_model_probe', '//session:session_handler_main',
    '//data_manager/oss:mozc.data', '//data_manager/testing:mock_mozc.data'
)
$bin = Invoke-CatjBazel info 'bazel-bin' | Select-Object -Last 1
Test-CatjModelDictionary $bin
Invoke-CatjBazel test @(
    '//catj:context_test', '//catj:correction_history_test', '//catj:commit_tracker_test',
    '//win32/catj:field_context_test', '//win32/catj:visible_text_test', '//win32/catj:input_history_test',
    '//win32/tip:tip_surrounding_text_test',
    '//win32/tip:tip_input_mode_manager_test', '//rewriter:version_rewriter_test',
    '//engine:catj_reranker_test', '//engine:engine_converter_test',
    '//client:client_test', '//session:session_handler_test', '//session:session_test'
)
Invoke-CatjNodeTests $bin
Invoke-CatjSmokeTests $bin
if ($BuildMsi -or $PrepareUpdate) {
    Invoke-CatjBazel build '//:package'
    Test-CatjMsi $bin
}
