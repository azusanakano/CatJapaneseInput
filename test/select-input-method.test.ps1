#Requires -Version 7.0
# Exercise the selector without changing the test user's input preferences.
$ErrorActionPreference = 'Stop'
$source = [IO.File]::ReadAllText((Join-Path $PSScriptRoot '../native/mozc/installer/SelectInputMethod.cs'))
Add-Type -TypeDefinition ($source + [Environment]::NewLine + @'
public static class CatjSelectionTest {
    public static void Check(bool enabled, bool writable, int activationResult, int expectedSaves, int expectedExit) {
        const string tip = "0x0411:{663ED91C-B893-4159-B0BA-1B78443E0C42}{F12E2BB4-EFA5-46B0-8176-1F06A12BDAC6}";
        bool active = false, saved = false;
        int saves = 0;
        int exit = CatJapaneseInput.SelectInputMethod.Select(
            (identity, flags) => {
                if (!String.Equals(identity, tip, StringComparison.OrdinalIgnoreCase) || flags != 2)
                    throw new Exception("Wrong default TIP or missing immediate application.");
                ++saves;
                saved = enabled && writable;
                return saved;
            },
            (language, service, profile, flags) => {
                if (language != 0x0411 || service != new Guid("663ED91C-B893-4159-B0BA-1B78443E0C42") ||
                    profile != new Guid("F12E2BB4-EFA5-46B0-8176-1F06A12BDAC6") || flags != 0x20000001)
                    throw new Exception("Wrong TSF identity or activation scope.");
                if (saves != 1) throw new Exception("Set the default before activating the session.");
                if (activationResult == 0) active = enabled = true;
                return activationResult;
            });
        if (saves != expectedSaves || exit != expectedExit || active != (activationResult == 0) ||
            saved != writable)
            throw new Exception($"Selection failed: exit={exit}, saves={saves}, saved={saved}, active={active}.");
    }
}
'@)
[CatjSelectionTest]::Check($true, $true, 0, 1, 0)
[CatjSelectionTest]::Check($true, $true, 1, 1, 2)  # S_FALSE
[CatjSelectionTest]::Check($true, $true, -2147467259, 1, 2)  # E_FAIL
[CatjSelectionTest]::Check($false, $true, 0, 2, 0)  # Enabled by session activation.
[CatjSelectionTest]::Check($true, $false, 0, 2, 3)  # Windows denies persistence.
Write-Output 'Default and active input method selection tests passed.'
