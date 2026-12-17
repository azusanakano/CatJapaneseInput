#Requires -Version 7.0
$ErrorActionPreference = 'Stop'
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
    $root = $sandbox.FullName
    foreach ($dir in 'tools/mozc', 'test/fixtures', '入力 作業/src/catj', 'baseline',
                     'out/catj', 'out/session', 'out/data_manager/oss', 'out/win32/installer') {
        [void] [IO.Directory]::CreateDirectory((Join-Path $root $dir))
    }
    $scriptPath = Join-Path $root 'tools/mozc/verify-context-ime.ps1'
    Copy-Item -LiteralPath $verify.FullName -Destination $scriptPath
    [IO.File]::WriteAllText((Join-Path $root 'tools/mozc/stage-context-ime.ps1'), @'
param([string] $MozcCheckout, [string] $ModelPath)
Copy-Item -LiteralPath $ModelPath -Destination (Join-Path $MozcCheckout 'src/catj/catj-model.bin') -Force
if (Test-Path -LiteralPath (Join-Path $MozcCheckout 'tamper')) {
    $path = Join-Path $MozcCheckout 'src/catj/catj-model.bin'
    $bytes = [IO.File]::ReadAllBytes($path)
    $bytes[-1] = 128
    [IO.File]::WriteAllBytes($path, $bytes)
}
Add-Content -LiteralPath (Join-Path $MozcCheckout 'staged') -Value $ModelPath
'@)
    $checkout = Join-Path $root '入力 作業'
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
        Sort-Object { [version] $_.BaseName.Split('-')[1] } | Select-Object -Last 1
    $version = [version] $sample.BaseName.Split('-')[1]
    $versionFile = Join-Path $checkout 'src/version.bzl'
    [IO.File]::WriteAllLines($versionFile, @(
        "MAJOR = $($version.Major)", "MINOR = $($version.Minor)", "BUILD_OSS = $($version.Build)", "REVISION = $($version.Revision)"
    ))
    [IO.File]::WriteAllText($msi, 'invalid')
    Assert-VerificationFailure 'MSI'
    Copy-Item -LiteralPath $sample.FullName -Destination $msi -Force
    $result = & $scriptPath @options -BuildMsi | Out-String
    if (!$result.Contains((Get-FileHash -LiteralPath $msi).Hash) -or
        !(Select-String -LiteralPath (Join-Path $root 'log') -SimpleMatch '//:package' -Quiet)) {
        throw 'MSI build or digest missing.'
    }
    # Change only the temporary MSI copy. Keep ProductVersion intact.
    function Assert-MsiMutationFails([string] $Sql, [string] $Pattern) {
        # Copy-Item preserves the read-only attribute of a Bazel build output.
        (Get-Item -LiteralPath $msi).IsReadOnly = $false
        $installer = $db = $view = $null
        try {
            $installer = New-Object -ComObject WindowsInstaller.Installer
            $db = $installer.OpenDatabase($msi, 1)
            $view = $db.OpenView($Sql)
            $view.Execute()
            $view.Close()
            $db.Commit()
        } finally {
            foreach ($item in $view, $db, $installer) {
                if ($null -ne $item) { [void] [Runtime.InteropServices.Marshal]::FinalReleaseComObject($item) }
            }
        }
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
    foreach ($action in 'CheckUpgradeFiles', 'SuppressUpgradeReboot', 'RestartCatjServer', 'ScheduleReboot') {
        Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Condition='1' WHERE Action='$action'" "condition for $action"
    }
    Assert-MsiMutationFails "UPDATE InstallExecuteSequence SET Sequence=6500 WHERE Action='RestartCatjServer'" 'order at RestartCatjServer'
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
