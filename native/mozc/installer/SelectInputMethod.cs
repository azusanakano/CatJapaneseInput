// Embedded in the MSI only. Run in the installing user's desktop after
// RegisterTIP and EnableTipProfile have committed, never from the logon task.
using System;
using System.Runtime.InteropServices;
using System.Security.Principal;

namespace CatJapaneseInput {
    internal static class SelectInputMethod {
        // CatJapaneseInput's TSF identity in catj-brand.patch.
        const ushort Japanese = 0x0411;
        static readonly Guid Service = new Guid("663ED91C-B893-4159-B0BA-1B78443E0C42");
        static readonly Guid Profile = new Guid("F12E2BB4-EFA5-46B0-8176-1F06A12BDAC6");

        const uint SDLOT_APPLYTOCURRENTTHREAD = 0x00000002;
        const uint TF_PROFILETYPE_INPUTPROCESSOR = 1;
        const uint TF_IPPMF_ENABLEPROFILE = 0x00000001;
        const uint TF_IPPMF_FORSESSION = 0x20000000;

        [DefaultDllImportSearchPaths(DllImportSearchPath.System32)]
        [DllImport("input.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
        static extern bool SetDefaultLayoutOrTip(string tip, uint flags);

        [ComImport, Guid("71C6E74C-0F28-11D8-A82A-00065B84435C"),
         InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
        interface ITfInputProcessorProfileMgr {
            [PreserveSig]
            int ActivateProfile(uint type, ushort language, [In] ref Guid service,
                                [In] ref Guid profile, IntPtr layout, uint flags);
        }

        static int Activate(ushort language, Guid service, Guid profile, uint flags) {
            var profiles = Type.GetTypeFromCLSID(new Guid("33C53A50-F456-4884-B049-85FD643ECFED"));
            var manager = (ITfInputProcessorProfileMgr)Activator.CreateInstance(profiles);
            try {
                return manager.ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, language,
                    ref service, ref profile, IntPtr.Zero, flags);
            } finally { Marshal.ReleaseComObject(manager); }
        }

        internal static int Select(Func<string, uint, bool> setDefault,
                                   Func<ushort, Guid, Guid, uint, int> activate) {
            // Apply the default to this thread too, so TSF can activate
            // the Japanese profile even when we started in another language.
            var tip = String.Format("0x{0:X4}:{1:B}{2:B}", Japanese, Service, Profile);
            bool saved = setDefault(tip, SDLOT_APPLYTOCURRENTTHREAD);
            int result = activate(Japanese, Service, Profile, TF_IPPMF_FORSESSION | TF_IPPMF_ENABLEPROFILE);
            // S_FALSE also means the profile did not activate.
            if (result != 0) return 2;
            // EnableTipProfile is best effort. Activation may just have made
            // the TIP available to the current user for the first time.
            if (!saved) saved = setDefault(tip, SDLOT_APPLYTOCURRENTTHREAD);
            return saved ? 0 : 3;
        }

        [STAThread]
        static int Main(string[] args) {
            if (args.Length != 1 || args[0] != "--select") return 1;
            try {
                if (!Environment.UserInteractive) return 0;
                using (var user = WindowsIdentity.GetCurrent()) {
                    if (user.IsSystem || user.User.IsWellKnown(WellKnownSidType.LocalServiceSid) ||
                        user.User.IsWellKnown(WellKnownSidType.NetworkServiceSid)) return 0;
                }

                return Select(SetDefaultLayoutOrTip, Activate);
            } catch (Exception) {
                // No dialogs during unattended updates. MSI logs the exit code.
                return 4;
            }
        }
    }
}
