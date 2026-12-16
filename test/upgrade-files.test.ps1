#Requires -Version 7.0
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string] $MsiPath,
    [Parameter(Mandatory)][string] $HelperPath,
    [Parameter(Mandatory)][string] $PayloadDirectory
)

# Use trusted x64 build outputs. Call only CheckUpgradeFiles in an isolated
# Windows Installer session. Never run an installation sequence or a server.
$ErrorActionPreference = 'Stop'
$msi = Get-Item -LiteralPath $MsiPath
$helper = Get-Item -LiteralPath $HelperPath
$version = $helper.VersionInfo.FileVersionRaw

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
using System.Text;
public static class CatjUpgradeTest {
    [DllImport("msi.dll", CharSet=CharSet.Unicode)]
    public static extern uint MsiOpenPackageEx(string package, uint options, out uint handle);
    [DllImport("msi.dll")]
    public static extern uint MsiCloseHandle(uint handle);
    [DllImport("msi.dll")]
    public static extern uint MsiSetInternalUI(uint level, IntPtr hwnd);
    [DllImport("msi.dll", CharSet=CharSet.Unicode)]
    public static extern uint MsiSetProperty(uint handle, string name, string value);
    [DllImport("msi.dll", CharSet=CharSet.Unicode)]
    private static extern uint MsiGetProperty(uint handle, string name, StringBuilder buffer, ref uint length);
    public static string Property(uint handle, string name) {
        uint length = 64;
        var buffer = new StringBuilder((int)length);
        uint error = MsiGetProperty(handle, name, buffer, ref length);
        if (error != 0) throw new Exception($"Cannot read {name} ({error})");
        return buffer.ToString();
    }
    public delegate uint CheckUpgradeFiles(uint handle);
}
'@

function Assert-UpgradeState([string] $Case, [string] $Server, [string] $Upgrade) {
    $result = $check.Invoke($session)
    $actualServer = [CatjUpgradeTest]::Property($session, 'CatjServerReady')
    $actualUpgrade = [CatjUpgradeTest]::Property($session, 'CatjUpgradeReady')
    if ($result -ne 0 -or $actualServer -cne $Server -or $actualUpgrade -cne $Upgrade) {
        throw "$Case returned $result, server='$actualServer', upgrade='$actualUpgrade'."
    }
}

$temp = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetTempPath())
$root = New-Item -ItemType Directory -Path (Join-Path $temp ('catj-upgrade-' + [guid]::NewGuid().ToString('N')))
$session = 0
$module = [IntPtr]::Zero
$oldUI = [CatjUpgradeTest]::MsiSetInternalUI(2, [IntPtr]::Zero) # INSTALLUILEVEL_NONE
try {
    $errorCode = [CatjUpgradeTest]::MsiOpenPackageEx($msi.FullName, 1, [ref] $session) # IGNOREMACHINESTATE
    if ($errorCode) { throw "MsiOpenPackageEx failed ($errorCode)." }
    if ([CatjUpgradeTest]::Property($session, 'ProductVersion') -cne $version.ToString()) {
        throw 'Mismatched MSI and helper versions.'
    }
    $module = [Runtime.InteropServices.NativeLibrary]::Load($helper.FullName)
    $entry = [Runtime.InteropServices.NativeLibrary]::GetExport($module, 'CheckUpgradeFiles')
    $check = [Runtime.InteropServices.Marshal]::GetDelegateForFunctionPointer($entry, [CatjUpgradeTest+CheckUpgradeFiles])
    $directory = (New-Item -ItemType Directory -Path (Join-Path $root.FullName '更新 テスト')).FullName
    if ([CatjUpgradeTest]::MsiSetProperty($session, 'MozcDir', "$directory\")) { throw 'Cannot set MozcDir.' }

    # WiX extracts files under their File table IDs, not the final names.
    # Exercise the actual server, updater and both architectures of the TIP.
    $serverFiles = 'catj_server.exe', 'catj_broker.exe', 'catj_renderer.exe'
    $files = $serverFiles + @('catj_cache_service.exe', 'catj_tool.exe', "$version-mozc_tip32.dll",
                              "$version-mozc_tip64.dll", "$version-catj_update.exe")
    foreach ($name in $files) {
        $id = $name.Replace("$version-", '')
        Copy-Item -LiteralPath (Join-Path $PayloadDirectory $id) -Destination (Join-Path $directory $name)
    }
    foreach ($name in $files) {
        # Each missing file must clear the relevant flags from the preceding success.
        Assert-UpgradeState 'Complete' '1' '1'
        $path = Join-Path $directory $name
        $saved = Join-Path $root.FullName $name
        [IO.File]::Move($path, $saved)
        $ready = if ($name -in $serverFiles) { '' } else { '1' }
        Assert-UpgradeState "Missing $name" $ready ''
        [IO.File]::Move($saved, $path)
    }
    (Get-Item -LiteralPath (Join-Path $directory 'catj_server.exe')).IsReadOnly = $false
    Copy-Item -LiteralPath (Join-Path $PSHOME 'pwsh.exe') -Destination (Join-Path $directory 'catj_server.exe') -Force
    Assert-UpgradeState 'Wrong server version' '' ''
    Write-Output 'Upgrade file checks passed.'
} finally {
    if ($module -ne [IntPtr]::Zero) { [Runtime.InteropServices.NativeLibrary]::Free($module) }
    if ($session) { [void] [CatjUpgradeTest]::MsiCloseHandle($session) }
    [void] [CatjUpgradeTest]::MsiSetInternalUI($oldUI, [IntPtr]::Zero)
    if ($root.Parent.FullName -eq $temp -and $root.Name -match '^catj-upgrade-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $root.FullName -Recurse -Force
    }
}
