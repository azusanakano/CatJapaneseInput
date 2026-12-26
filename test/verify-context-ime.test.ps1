#Requires -Version 7.0
$ErrorActionPreference = 'Stop'
& (Join-Path $PSScriptRoot 'select-input-method.test.ps1')
$repository = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '..')).Path
$verify = Get-Item -LiteralPath (Join-Path $repository 'tools/mozc/verify-context-ime.ps1')
$temp = (Get-Item -LiteralPath ([IO.Path]::GetTempPath())).FullName
$sandbox = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-verify-test-' + [guid]::NewGuid().ToString('N')))
$originalLocation = (Get-Location).Path
$originalPath = $env:PATH
$originalProbe = $env:CATJ_NATIVE_MODEL_TEST
$originalCheckout = $env:CATJ_MOZC_CHECKOUT

function Assert-VerificationFailure([string] $pattern) {
    try { & $scriptPath @options -BuildMsi | Out-Null }
    catch {
        if ($_.Exception.Message -notmatch $pattern) { throw }
        return
    }
    throw "Expected verification failure matching $pattern"
}

# Only edit the temporary copy in the test build directory.
function Set-TestMsi([string[]] $Statements, [string] $StreamPath) {
    (Get-Item -LiteralPath $msi).IsReadOnly = $false
    $installer = $db = $null
    try {
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $db = $installer.OpenDatabase($msi, 1)
        foreach ($statement in $Statements) {
            $view = $record = $null
            try {
                $view = $db.OpenView($statement)
                if ($statement.Contains('?')) {
                    $record = $installer.CreateRecord(1)
                    $record.SetStream(1, $StreamPath)
                    $view.Execute($record)
                } else { $view.Execute() }
                $view.Close()
            } finally {
                foreach ($item in $record, $view) {
                    if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
                }
            }
        }
        $db.Commit()
    } finally {
        foreach ($item in $db, $installer) {
            if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
        }
    }
}

function Test-InputMethodActions([string] $Path) {
    # Evaluate the compiled MSI conditions without executing any actions.
    $installer = $session = $db = $view = $record = $null
    try {
        $installer = New-Object -ComObject WindowsInstaller.Installer
        $session = $installer.OpenPackage($Path, 1) # Ignore the machine's installed products.
        $db = $installer.OpenDatabase($Path, 0)
        foreach ($action in 'EnableTipProfile', 'SelectCatjInputMethod') {
            $view = $db.OpenView("SELECT Condition FROM InstallExecuteSequence WHERE Action='$action'")
            $view.Execute()
            $record = $view.Fetch()
            if (!$record) { throw "Missing input method action $action." }
            $condition = $record.StringData(1)
            foreach ($case in @(
                @('New install', '', '', '', '', 1),
                @('Upgrade', '', '{OLD}', '', '', 1),
                @('Repair', '1', '', '', '', 0),
                @('Uninstall', '1', '', 'ALL', '', 0),
                @('Remove previous product', '1', '', 'ALL', '{NEW}', 0)
            )) {
                $session.Property('Installed') = $case[1]
                $session.Property('UPGRADING') = $case[2]
                $session.Property('REMOVE') = $case[3]
                $session.Property('UPGRADINGPRODUCTCODE') = $case[4]
                if ($session.EvaluateCondition($condition) -ne $case[5]) {
                    throw "$($case[0]) has the wrong condition for $action."
                }
            }
            $view.Close()
            foreach ($item in $record, $view) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
            $record = $view = $null
        }
    } finally {
        foreach ($item in $record, $view, $db, $session, $installer) {
            if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
        }
    }
}

function Test-UpdatePreparation {
    # Use a disposable signing identity in the temporary repository. The MSI
    # is the actual checked package, and the client's signature checks are real.
    foreach ($file in 'tools/mozc/sign-update.ps1', 'native/mozc/update/Updater.cs',
                      'test/updater.test.ps1', 'test/updater/UpdaterTests.cs') {
        $target = Join-Path $root $file
        [void] [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($target))
        Copy-Item -LiteralPath (Join-Path $repository $file) -Destination $target
    }
    $dist = Join-Path $root 'dist'
    [void] [IO.Directory]::CreateDirectory($dist)
    $manifest = Join-Path $dist 'latest-x64.txt'
    $name = "CatJapaneseInput-$version"
    $candidate = Join-Path $dist "$name/$name-Windows-x64-unsigned.msi"
    $sign = Join-Path $root 'tools/mozc/sign-update.ps1'
    $testLocal = Join-Path $root 'Local'
    $key = Join-Path $testLocal 'CatJapaneseInput/ReleaseSigning/update-key.dpapi'
    $other = Join-Path $root 'other.dpapi'
    & $sign -Initialize -KeyPath $key
    & $sign -Initialize -KeyPath $other -PublicKeyPath (Join-Path $root 'other.xml')
    $previous = Get-ChildItem -LiteralPath (Join-Path $repository 'dist') -Recurse -Filter '*-Windows-x64-unsigned.msi' |
        Where-Object { [version] $_.BaseName.Split('-')[1] -lt $version } |
        Sort-Object { [version] $_.BaseName.Split('-')[1] } | Select-Object -Last 1
    & $sign -MsiPath $previous.FullName -KeyPath $key | Out-Null
    $original = [IO.File]::ReadAllText($manifest)
    # Exercise the documented defaults for the sibling Mozc tree and staged model.
    $release = @{ BaselineCheckout = $options.BaselineCheckout; PrepareUpdate = $true }
    try {
        & $scriptPath @release -KeyPath $other | Out-Null
        throw 'Published an update using the wrong key.'
    } catch {
        if ($_.Exception.Message -notmatch 'does not match the RSA') { throw }
    }
    if ([IO.File]::ReadAllText($manifest) -cne $original -or @(Get-ChildItem -LiteralPath $dist -Force).Count -ne 1) {
        throw 'A failed release changed the existing distribution.'
    }
    # A concurrent publisher and a reader blocking the final rename must
    # both leave the previous release intact and allow the same version to retry.
    foreach ($blocked in '.catj-update.lock', 'latest-x64.txt') {
        $handle = if ($blocked -eq 'latest-x64.txt') {
            [IO.File]::OpenRead($manifest)
        } else {
            [IO.FileStream]::new((Join-Path $dist $blocked), 'CreateNew', 'ReadWrite', 'None',
                4096, [IO.FileOptions]::DeleteOnClose)
        }
        try {
            & $scriptPath @release -KeyPath $key | Out-Null
            throw "Unexpectedly published with $blocked locked."
        } catch {
            $cause = $_.Exception.GetBaseException()
            if ($_.ScriptStackTrace -notmatch 'Publish-CatjUpdate' -or
                ($cause -isnot [IO.IOException] -and $cause -isnot [UnauthorizedAccessException])) { throw }
        } finally { $handle.Dispose() }
        if ([IO.File]::ReadAllText($manifest) -cne $original -or @(Get-ChildItem -LiteralPath $dist -Force).Count -ne 1) {
            throw "Failed publication with $blocked locked left a partial release."
        }
    }
    $savedLocal = $env:LOCALAPPDATA
    $savedCheckout = $env:CATJ_MOZC_CHECKOUT
    try {
        $env:LOCALAPPDATA = $testLocal
        $env:CATJ_MOZC_CHECKOUT = $options.BaselineCheckout
        $result = & $scriptPath -PrepareUpdate | Out-String
    } finally {
        $env:LOCALAPPDATA = $savedLocal
        $env:CATJ_MOZC_CHECKOUT = $savedCheckout
    }
    $digest = (Get-FileHash -LiteralPath $msi).Hash.ToLowerInvariant()
    if (!$result.Contains("Verified update from $($previous.Name.Split('-')[1]) to $version") -or
        !$result.Contains("$candidate.sha256") -or !$result.Contains($manifest) -or
        (Get-FileHash -LiteralPath $candidate).Hash -ne $digest -or
        [IO.File]::ReadAllText("$candidate.sha256") -cne "$digest  $([IO.Path]::GetFileName($candidate))`n" -or
        [IO.File]::ReadAllLines($manifest)[2] -cne $digest -or @(Get-ChildItem -LiteralPath $dist -Force).Count -ne 2) {
        throw 'The signed update package does not match the verified installer.'
    }
    & (Join-Path $root 'test/updater.test.ps1') -ManifestPath $manifest | Out-Null
    $published = [IO.File]::ReadAllText($manifest)
    try {
        & $scriptPath @release -KeyPath $key | Out-Null
        throw 'Replaced an existing release.'
    } catch {
        if ($_.Exception.Message -notmatch 'already exists') { throw }
    }
    if ([IO.File]::ReadAllText($manifest) -cne $published) { throw 'Replaced existing signed metadata.' }
    Write-Output "Verified packaging and signing in a temporary repository for $version."
}

function Test-InstalledComparison([string] $Tool, [string] $Root, [string] $Version, [string[]] $Names) {
    $compare = Join-Path $PSScriptRoot 'compare-installed-ime.ps1'
    $fresh = Join-Path $Root 'fresh'
    $upgraded = Join-Path $Root 'upgraded'
    foreach ($folder in $fresh, $upgraded) {
        [void] [IO.Directory]::CreateDirectory($folder)
        foreach ($name in $Names) {
            Copy-Item -LiteralPath $Tool -Destination (Join-Path $folder $name)
        }
    }
    $results = @(& $compare -FreshDirectory $fresh -UpgradedDirectory $upgraded -ExpectedVersion $version)
    if (($results.File -join ',') -cne ($Names -join ',')) { throw "Unexpected installed files for $Version." }

    function Assert-ComparisonFailure([string] $Path, [string] $Expected, [string] $Pattern) {
        try { & $compare -FreshDirectory $fresh -UpgradedDirectory $Path -ExpectedVersion $Expected | Out-Null }
        catch {
            if ($_.Exception.Message -notmatch $Pattern) { throw }
            return
        }
        throw "Expected comparison failure matching $Pattern"
    }
    Assert-ComparisonFailure $fresh $version 'distinct'
    Assert-ComparisonFailure $upgraded '3.35.6384.100' 'version'
    $file = Join-Path $upgraded $Names[-1]
    $pattern = [regex]::Escape($Names[-1])
    [IO.File]::AppendAllText($file, 'different bytes, same version')
    Assert-ComparisonFailure $upgraded $version "SHA-256.*$pattern"
    Remove-Item -LiteralPath $file
    Assert-ComparisonFailure $upgraded $version $pattern
}

try {
    $root = Join-Path $sandbox.FullName '入力 作業/CatJapaneseInput'
    $checkout = Join-Path $sandbox.FullName '入力 作業/mozc-catj'
    [void] [IO.Directory]::CreateDirectory((Join-Path $checkout 'src/catj'))
    foreach ($dir in 'tools/mozc', 'test/fixtures', 'baseline',
                     'out/catj', 'out/session', 'out/data_manager/oss', 'out/win32/installer') {
        [void] [IO.Directory]::CreateDirectory((Join-Path $root $dir))
    }
    $scriptPath = Join-Path $root 'tools/mozc/verify-context-ime.ps1'
    Copy-Item -LiteralPath $verify.FullName -Destination $scriptPath
    [IO.File]::WriteAllText((Join-Path $root 'tools/mozc/stage-context-ime.ps1'), @'
param([string] $MozcCheckout, [string] $ModelPath)
$target = Join-Path $MozcCheckout 'src/catj/catj-model.bin'
if ($ModelPath -ne $target) { Copy-Item -LiteralPath $ModelPath -Destination $target -Force }
if (Test-Path -LiteralPath (Join-Path $MozcCheckout 'tamper')) {
    $path = Join-Path $MozcCheckout 'src/catj/catj-model.bin'
    $bytes = [IO.File]::ReadAllBytes($path)
    $bytes[-1] = 128
    [IO.File]::WriteAllBytes($path, $bytes)
}
Add-Content -LiteralPath (Join-Path $MozcCheckout 'staged') -Value $ModelPath
'@)
    $dictionary = Join-Path $root 'out/data_manager/oss/mozc.data'
    [IO.File]::WriteAllText($dictionary, 'test dictionary')
    $hash = (Get-FileHash -LiteralPath $dictionary).Hash.ToLowerInvariant()
    $model = Join-Path $root 'model.bin'
    $bytes = [Text.Encoding]::ASCII.GetBytes("CATJINT8`u{2}`0`0`0`0`0`u{11}`0$hash".PadRight(1082224, [char]0))
    foreach ($i in 0..6) { [BitConverter]::GetBytes(0.5).CopyTo($bytes, 88 + $i * 8) }
    [IO.File]::WriteAllBytes($model, $bytes)
    $options = @{ MozcCheckout = $checkout; ModelPath = $model; BaselineCheckout = (Join-Path $root 'baseline') }
    foreach ($fixture in 'mozc-context-smoke.tsv', 'mozc-retyped-correction.tsv') {
        [IO.File]::WriteAllText((Join-Path $root "test/fixtures/$fixture"), "EXPECT_CONSUMED`ttrue`n")
    }

    # Real child processes exercise argument quoting, exit codes and inherited environment.
    $source = Join-Path $root 'tool.cs'
    [IO.File]::WriteAllText($source, @'
using System;
using System.IO;
[assembly: System.Reflection.AssemblyFileVersion("3.35.6385.100")]
class Tool {
    static int Main(string[] args) {
        string exe = Environment.GetCommandLineArgs()[0];
        string name = Path.GetFileNameWithoutExtension(exe);
        string root = Path.GetDirectoryName(exe);
        if (name == "session_handler_main") {
            root = Path.GetFullPath(Path.Combine(root, "../.."));
            args = File.ReadAllLines(args[0].Substring("--flagfile=".Length));
            string input = Array.Find(args, a => a.StartsWith("--input=")).Substring(8);
            string profile = Array.Find(args, a => a.StartsWith("--profile=")).Substring(10);
            if (!File.Exists(input) || !File.ReadAllText(input).Contains("EXPECT_CONSUMED\ttrue") ||
                Directory.Exists(profile) || !Path.IsPathRooted(profile) ||
                !Array.Exists(args, a => a == "--dictionary=oss") || !Array.Exists(args, a => a == "--test")) return 8;
            Directory.CreateDirectory(profile);
            File.AppendAllText(Path.Combine(root, "profiles"), profile + "\n");
            if (!File.Exists(Path.Combine(root, "unread")) && Array.Exists(File.ReadAllLines(input), line => line == "SHOW"))
                Console.WriteLine("(0)");
            Console.WriteLine("[ PASSED ] " + input);
        }
        if (name == "bazelisk" && Array.IndexOf(args, "info") >= 0) Console.WriteLine(Path.Combine(root, "out"));
        if (name == "node" && (Environment.CurrentDirectory != root ||
            Environment.GetEnvironmentVariable("CATJ_NATIVE_MODEL_TEST") != Path.Combine(root, @"out\catj\context_model_probe.exe") ||
            Environment.GetEnvironmentVariable("CATJ_MOZC_CHECKOUT") != Path.Combine(root, "baseline"))) return 9;
        File.AppendAllText(Path.Combine(root, "log"), name + " " + String.Join(" ", args) + "\n");
        return File.Exists(Path.Combine(root, name + ".fail")) ? 7 : 0;
    }
}
'@)
    $tool = Join-Path $root 'bazelisk.exe'
    & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:exe "/out:$tool" $source
    if ($LASTEXITCODE -ne 0) { throw 'Fixture tool compilation failed.' }
    Test-InstalledComparison $tool $root '3.35.6385.100' @('catj_server.exe', 'mozc_tip32.dll', 'mozc_tip64.dll')
    # Keep the legacy filenames beside the new ones to catch accidental fallback.
    $newTool = Join-Path $root 'new-tool.exe'
    [IO.File]::WriteAllText($source, [IO.File]::ReadAllText($source).Replace('3.35.6385.100', '3.35.6386.100'))
    & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:exe "/out:$newTool" $source
    if ($LASTEXITCODE -ne 0) { throw 'Versioned fixture tool compilation failed.' }
    Test-InstalledComparison $newTool $root '3.35.6386.100' @(
        'catj_server.exe', '3.35.6386.100-mozc_tip32.dll', '3.35.6386.100-mozc_tip64.dll', '3.35.6386.100-catj_update.exe'
    )
    foreach ($name in 'cargo.exe', 'node.exe', 'out/session/session_handler_main.exe', 'out/catj/context_model_probe.exe') {
        Copy-Item -LiteralPath $tool -Destination (Join-Path $root $name)
    }
    $env:PATH = "$root;$originalPath"
    $env:CATJ_NATIVE_MODEL_TEST = 'original probe'
    $env:CATJ_MOZC_CHECKOUT = 'original checkout'
    & $scriptPath @options | Out-Null
    $log = Get-Content -LiteralPath (Join-Path $root 'log') -Raw
    foreach ($expected in '//catj:commit_tracker_test', '//catj:correction_history_test', '//win32/catj:input_history_test',
                          '//win32/catj:visible_text_test', '//win32/tip:tip_input_mode_manager_test', '//rewriter:version_rewriter_test',
                          '//client:client_test', '//session:session_handler_test',
                          '//session:session_test', '//engine:engine_converter_test', '//catj:context_model_probe',
                          '//data_manager/testing:mock_mozc.data',
                          'cargo test --locked --offline', 'node --test', 'mozc-context-smoke.tsv', 'mozc-retyped-correction.tsv') {
        if (!$log.Contains($expected)) { throw "Missing invocation for $expected" }
    }
    if ($log.Contains('//:package')) { throw 'Packaging must be opt-in.' }
    if (@(Get-Content -LiteralPath (Join-Path $checkout 'staged')).Count -ne 2) { throw 'Expected two staging passes.' }
    $tamper = New-Item -ItemType File -Path (Join-Path $checkout 'tamper')
    Assert-VerificationFailure 'model changed'
    Remove-Item -LiteralPath $tamper.FullName
    $profiles = @(Get-Content -LiteralPath (Join-Path $root 'profiles') | Sort-Object -Unique)
    if ($profiles.Count -ne 2 -or (Test-Path -LiteralPath $profiles -PathType Container) -contains $true) {
        throw 'Smoke profiles must be isolated and cleaned up.'
    }
    foreach ($name in 'cargo', 'bazelisk', 'node', 'session_handler_main') {
        $marker = New-Item -ItemType File -Path (Join-Path $root "$name.fail")
        Assert-VerificationFailure '7'
        Remove-Item -LiteralPath $marker.FullName
        if ((Get-Location).Path -ne $originalLocation -or $env:CATJ_NATIVE_MODEL_TEST -ne 'original probe' -or
            $env:CATJ_MOZC_CHECKOUT -ne 'original checkout') { throw "Leaked state after $name" }
    }
    # Mozc also returns zero and prints "[ PASSED ]" when the input file cannot be opened.
    $unread = New-Item -ItemType File -Path (Join-Path $root 'unread')
    Assert-VerificationFailure 'mozc-context-smoke.tsv'
    Remove-Item -LiteralPath $unread.FullName
    $msi = Join-Path $root 'out/win32/installer/CatJapaneseInput64.msi'
    $sample = Get-ChildItem -LiteralPath (Join-Path $repository 'dist') -Recurse -Filter '*-Windows-x64-unsigned.msi' |
        Sort-Object { [version] $_.BaseName.Split('-')[1] } |
        Select-Object -Last 1
    $version = [version] $sample.BaseName.Split('-')[1]
    $versionFile = Join-Path $checkout 'src/version.bzl'
    [IO.File]::WriteAllLines($versionFile, @(
        "MAJOR = $($version.Major)", "MINOR = $($version.Minor)", "BUILD_OSS = $($version.Build)", "REVISION = $($version.Revision)"
    ))
    [IO.File]::WriteAllText($msi, 'invalid')
    Assert-VerificationFailure 'MSI'
    Copy-Item -LiteralPath $sample.FullName -Destination $msi -Force
    if ($version -eq [version] '3.35.6386.100') {
        # Before the first 6387 release a clean pull has only the previous MSI.
        # Reject it, then exercise the verifier on a non-installable test copy.
        # Once 6387 exists the actual package must pass these checks unchanged.
        Assert-VerificationFailure 'condition for EnableTipProfile'
        $selector = Join-Path $root 'selector.exe'
        & "$env:SystemRoot\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /target:winexe /platform:x64 "/out:$selector" `
            (Join-Path $repository 'native/mozc/installer/SelectInputMethod.cs')
        if ($LASTEXITCODE) { throw 'Fixture selector compilation failed.' }
        $condition = 'NOT Installed AND NOT REMOVE AND NOT UPGRADINGPRODUCTCODE'
        Set-TestMsi @(
            "INSERT INTO LaunchCondition (Condition, Description) VALUES ('0', 'Test fixture only')"
            "UPDATE InstallExecuteSequence SET Condition='$condition' WHERE Action='EnableTipProfile'"
            "UPDATE InstallExecuteSequence SET Sequence=6603 WHERE Action='ScheduleReboot'"
            "INSERT INTO InstallExecuteSequence (Action, Condition, Sequence) VALUES ('SelectCatjInputMethod', '$condition', 6602)"
            "INSERT INTO CustomAction (Action, Type, Source, Target) VALUES ('SelectCatjInputMethod', 66, 'catj_select_ime.exe', '--select')"
            "INSERT INTO Binary (Name, Data) VALUES ('catj_select_ime.exe', ?)"
        ) $selector
        $sample = Copy-Item -LiteralPath $msi -Destination (Join-Path $root 'fixture.msi') -PassThru
    }
    Test-InputMethodActions $msi
    $result = & $scriptPath @options -BuildMsi | Out-String
    if (!$result.Contains((Get-FileHash -LiteralPath $msi).Hash) -or
        !(Select-String -LiteralPath (Join-Path $root 'log') -SimpleMatch '//:package' -Quiet)) {
        throw 'MSI build or digest missing.'
    }
    if (Test-Path -LiteralPath (Join-Path $root 'dist')) { throw '-BuildMsi must not prepare updates.' }
    Test-UpdatePreparation
    # Change only the temporary MSI copy. Keep ProductVersion intact.
    function Assert-MsiMutationFails([string] $Sql, [string] $Pattern) {
        Set-TestMsi $Sql
        Assert-VerificationFailure $Pattern
        Copy-Item -LiteralPath $sample.FullName -Destination $msi -Force
    }
    foreach ($id in 'mozc_tip32.dll', 'mozc_tip64.dll', 'catj_update.exe') {
        Assert-MsiMutationFails "UPDATE File SET FileName='$id' WHERE File='$id'" ([regex]::Escape($id))
    }
    Assert-MsiMutationFails "UPDATE File SET Version='0.0.0.0' WHERE File='mozc_tip32.dll'" 'mozc_tip32\.dll'
    Assert-MsiMutationFails "UPDATE File SET Version='0.0.0.0' WHERE File='catj_update.exe'" 'catj_update\.exe'
    # ActionProperty is not a unique key. A second rule can cover other versions.
    Assert-MsiMutationFails ("INSERT INTO Upgrade (UpgradeCode, VersionMin, VersionMax, Attributes, ActionProperty) " +
        "VALUES ('{14DD2EDC-A59A-48B3-B176-F9EED6F26772}', '1.0.0.0', '99.0.0.0', 768, 'UPGRADING')") 'Multiple MSI rows.*UPGRADING'
    Assert-MsiMutationFails "UPDATE Upgrade SET Remove='OtherFeature' WHERE ActionProperty='UPGRADING'" 'UPGRADING'
    Assert-MsiMutationFails "DELETE FROM Upgrade WHERE ActionProperty='NEWERVERSIONDETECTED'" 'NEWERVERSIONDETECTED'
    Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Condition='1' WHERE Action='NewerVersionError'" 'condition for NewerVersionError'
    Assert-MsiMutationFails "UPDATE CustomAction SET Target='4001' WHERE Action='NewerVersionError'" 'custom action NewerVersionError'
    Assert-MsiMutationFails "DELETE FROM Upgrade WHERE ActionProperty='UPGRADING'" 'UPGRADING'
    foreach ($action in 'CheckUpgradeFiles', 'SuppressUpgradeReboot', 'EnableTipProfile', 'RestartCatjServer',
             'SelectCatjInputMethod', 'ScheduleReboot') {
        Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Condition='1' WHERE Action='$action'" "condition for $action"
    }
    Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Sequence=6500 WHERE Action='RestartCatjServer'" 'order at RestartCatjServer'
    Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Sequence=6500 WHERE Action='SelectCatjInputMethod'" 'order at SelectCatjInputMethod'
    Assert-MsiMutationFails "UPDATE CustomAction SET Type=3138 WHERE Action='SelectCatjInputMethod'" 'custom action SelectCatjInputMethod'
    Assert-MsiMutationFails "DELETE FROM Binary WHERE Name='catj_select_ime.exe'" 'catj_select_ime.exe'
    Assert-MsiMutationFails "UPDATE CustomAction SET Target='Force' WHERE Action='SuppressUpgradeReboot'" 'custom action SuppressUpgradeReboot'
    Assert-MsiMutationFails "UPDATE CustomAction SET Target='--auto' WHERE Action='RestartCatjServer'" 'custom action RestartCatjServer'
    Assert-MsiMutationFails "UPDATE CustomAction SET Type=3154 WHERE Action='RestartCatjServer'" 'custom action RestartCatjServer'
    Assert-MsiMutationFails "UPDATE Registry SET Value='wrong' WHERE Registry='RunCatjUpdate'" 'RunCatjUpdate'
    Assert-MsiMutationFails "UPDATE Shortcut SET Arguments='--auto' WHERE Shortcut='CatjUpdateShortcut'" 'CatjUpdateShortcut'
    (Get-Content -LiteralPath $versionFile) -replace '^BUILD_OSS = .*', 'BUILD_OSS = 0' | Set-Content -LiteralPath $versionFile
    Assert-VerificationFailure 'MSI'
    [IO.File]::WriteAllText($dictionary, 'different dictionary')
    Assert-VerificationFailure 'dictionary'
    Write-Output 'Windows verification script tests passed.'
} finally {
    $env:PATH = $originalPath
    $env:CATJ_NATIVE_MODEL_TEST = $originalProbe
    $env:CATJ_MOZC_CHECKOUT = $originalCheckout
    if ($sandbox.Parent.FullName -eq [IO.Path]::TrimEndingDirectorySeparator($temp) -and
        $sandbox.Name -match '^catj-verify-test-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $sandbox.FullName -Recurse -Force
    }
}
