#Requires -Version 7.0
# Read-only post-install check. Run on the desktop that started the MSI.
$ErrorActionPreference = 'Stop'
Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;

public static class CatjKeyboard {
    [StructLayout(LayoutKind.Sequential)]
    struct Profile {
        public uint Type;
        public ushort Language;
        public Guid Service, Id, Category;
        public IntPtr Substitute;
        public uint Caps;
        public IntPtr Layout;
        public uint Flags;
    }

    // Unused methods preserve the vtable slots from msctf.h.
    [ComImport, Guid("71C6E74C-0F28-11D8-A82A-00065B84435C"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ITfInputProcessorProfileMgr {
        void ActivateProfile();
        void DeactivateProfile();
        void GetProfile();
        void EnumProfiles();
        void ReleaseInputProcessor();
        void RegisterProfile();
        void UnregisterProfile();
        [PreserveSig] int GetActiveProfile(ref Guid category, out Profile result);
    }

    [ComImport, Guid("1F02B6C5-7842-4EE6-8A0B-9A24183A95CA"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface ITfInputProcessorProfiles {
        void Register();
        void Unregister();
        void AddLanguageProfile();
        void RemoveLanguageProfile();
        void EnumInputProcessorInfo();
        [PreserveSig] int GetDefaultLanguageProfile(ushort language, ref Guid category,
                                                  out Guid service, out Guid profile);
    }

    public static string[] Read() {
        var keyboard = new Guid("34745C63-B2F0-4784-8B67-5E12C8701A31");
        var profiles = Activator.CreateInstance(Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED")));
        try {
            Profile active;
            Guid service, id;
            if (((ITfInputProcessorProfileMgr)profiles).GetActiveProfile(ref keyboard, out active) != 0 ||
                ((ITfInputProcessorProfiles)profiles).GetDefaultLanguageProfile(0x0411, ref keyboard, out service, out id) != 0)
                throw new InvalidOperationException("Cannot read the active and default TSF profiles.");
            return new [] {
                String.Format("0411:{0:B}{1:B}", service, id),
                String.Format("{0:X4}:{1:B}{2:B}", active.Language, active.Service, active.Id)
            };
        } finally { Marshal.ReleaseComObject(profiles); }
    }
}
'@

$expected = '0411:{663ED91C-B893-4159-B0BA-1B78443E0C42}{F12E2BB4-EFA5-46B0-8176-1F06A12BDAC6}'
$default, $active = [CatjKeyboard]::Read()
$override = (Get-WinDefaultInputMethodOverride).InputMethodTip
if ($override -and $override -ne $expected) { throw "Unexpected Windows input override: $override" }
if ($default -ne $expected) { throw "Unexpected Japanese default: $default" }
if ($active -ne $expected) { throw "Unexpected active keyboard: $active" }
Write-Output 'CatJapaneseInput is the Japanese default and the active keyboard.'
