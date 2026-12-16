// Standalone .NET Framework program. The IME, broker and server never make
// update requests or pass text, user dictionaries or learning data to it.
using System;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Net;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

[assembly: AssemblyTitle("CatJapaneseInput の更新")]
[assembly: AssemblyProduct("CatJapaneseInput")]

namespace CatJapaneseInput {
    internal sealed class Update {
        internal const string Root = "https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/";
        internal readonly Version Version;
        internal readonly string Hash;

        private Update(Version version, string hash) {
            Version = version;
            Hash = hash;
        }

        internal string Url {
            get {
                string name = "CatJapaneseInput-" + Version;
                return Root + name + "/" + name + "-Windows-x64-unsigned.msi";
            }
        }

        internal static Update Parse(byte[] metadata, string publicKeyXml) {
            string[] lines = Encoding.ASCII.GetString(metadata).Split('\n');
            Version version;
            if (metadata.Length > 2048 || lines.Length != 5 || lines[4] != "" ||
                lines[0] != "CatJapaneseInput-Windows-x64" ||
                !System.Version.TryParse(lines[1], out version) || version.Revision < 0 ||
                version.ToString() != lines[1] || version.Major > 255 || version.Minor > 255 ||
                version.Build > 65535 || version.Revision > 65535 ||
                !Regex.IsMatch(lines[2], @"\A[0-9a-f]{64}\z") ||
                !Regex.IsMatch(lines[3], @"\A[A-Za-z0-9+/]{512}\z"))
                throw new InvalidDataException("更新情報の形式が正しくありません。");

            byte[] message = Encoding.ASCII.GetBytes(string.Join("\n", lines, 0, 3) + "\n");
            using (var rsa = new RSACryptoServiceProvider(new CspParameters(24))) {
                rsa.PersistKeyInCsp = false;
                rsa.FromXmlString(publicKeyXml);
                if (rsa.KeySize != 3072 ||
                    !rsa.VerifyData(message, "SHA256", Convert.FromBase64String(lines[3])))
                    throw new InvalidDataException("更新情報の署名を確認できません。");
            }
            return new Update(version, lines[2]);
        }

        internal bool IsNewerThan(Version installed) {
            // Windows Installer ignores the fourth part for major upgrades.
            return new Version(Version.Major, Version.Minor, Version.Build) >
                   new Version(installed.Major, installed.Minor, installed.Build);
        }

        internal void Verify(Stream msi) {
            using (var sha = SHA256.Create()) {
                string actual = BitConverter.ToString(sha.ComputeHash(msi)).Replace("-", "");
                if (!actual.Equals(Hash, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException("ダウンロードしたファイルが更新情報と一致しません。");
            }
        }
    }

    internal static class Updater {
        const string Title = "CatJapaneseInput の更新";
        const string Settings = @"HKEY_CURRENT_USER\Software\CatJapaneseInput\Update";
        static readonly Version Current = Assembly.GetExecutingAssembly().GetName().Version;

        static bool Enabled {
            get { return !object.Equals(Registry.GetValue(Settings, "Automatic", 1), 0); }
        }

        static void Download(string url, Stream destination, int limit) {
            var request = (HttpWebRequest)WebRequest.Create(url);
            request.AllowAutoRedirect = false;
            request.Timeout = request.ReadWriteTimeout = 15000;
            request.UserAgent = "CatJapaneseInput-Update";
            var timer = Stopwatch.StartNew();
            using (var response = (HttpWebResponse)request.GetResponse())
            using (var input = response.GetResponseStream()) {
                if (response.StatusCode != HttpStatusCode.OK || response.ContentLength > limit)
                    throw new InvalidDataException("配布元の応答を確認できません。");
                var buffer = new byte[65536];
                int n;
                while ((n = input.Read(buffer, 0, buffer.Length)) > 0) {
                    if ((limit -= n) < 0 || timer.Elapsed.TotalMinutes > 3)
                        throw new InvalidDataException("ダウンロードの上限を超えました。");
                    destination.Write(buffer, 0, n);
                }
            }
        }

        static int Install(Update update, bool automatic) {
            string dir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
                                      "CatJapaneseInput", "Updates", Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(dir);
            string path = Path.Combine(dir, "CatJapaneseInput-" + update.Version + ".msi");
            try {
                using (var output = new FileStream(path, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                    Download(update.Url, output, 100 * 1024 * 1024);
                // Verify the downloaded bytes, then deny writes and deletion
                // until Windows Installer has finished reading the same file.
                using (var input = File.OpenRead(path)) {
                    update.Verify(input);
                    if (automatic && !Enabled) return 1602;
                    var start = new ProcessStartInfo(Path.Combine(Environment.SystemDirectory, "msiexec.exe"),
                        "/i \"" + path + "\" /passive /norestart") {
                        UseShellExecute = false, WorkingDirectory = Environment.SystemDirectory
                    };
                    using (var process = Process.Start(start)) {
                        process.WaitForExit();
                        return process.ExitCode;
                    }
                }
            } finally {
                try { File.Delete(path); Directory.Delete(dir); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }

        // The Start menu shortcut also provides a way to opt out before
        // making any network requests. Store the preference per Windows user.
        static bool ShowSettings() {
            using (var form = new Form {
                Text = Title, StartPosition = FormStartPosition.CenterScreen,
                Font = new Font("Yu Gothic UI", 10), AutoScaleMode = AutoScaleMode.Dpi,
                FormBorderStyle = FormBorderStyle.FixedDialog, MaximizeBox = false,
                MinimizeBox = false, ClientSize = new Size(435, 174)
            }) {
                var enabled = new CheckBox {
                    Text = "Windows へのサインイン時に自動更新する",
                    Checked = Enabled, AutoSize = true, Location = new Point(19, 48)
                };
                enabled.CheckedChanged += delegate {
                    Registry.SetValue(Settings, "Automatic", enabled.Checked ? 1 : 0);
                };
                var check = new Button { Text = "今すぐ更新を確認", DialogResult = DialogResult.OK,
                                         Location = new Point(148, 124), Size = new Size(155, 34) };
                var close = new Button { Text = "閉じる", DialogResult = DialogResult.Cancel,
                                         Location = new Point(312, 124), Size = new Size(102, 34) };
                form.Controls.Add(new Label { Text = "現在のバージョン　" + Current, AutoSize = true,
                                              Location = new Point(16, 14) });
                form.Controls.Add(enabled);
                form.Controls.Add(new Label { Text = "GitHub から新版を取得します。適用には管理者権限が必要です。",
                                              AutoSize = true, Location = new Point(16, 80) });
                form.Controls.Add(check);
                form.Controls.Add(close);
                form.CancelButton = close;
                return form.ShowDialog() == DialogResult.OK;
            }
        }

        [STAThread]
        static int Main(string[] args) {
            bool automatic = args.Length == 1 && args[0] == "--auto";
            if (!automatic && args.Length != 0) return 1;
            bool installing = false;
            try {
                if (!Environment.UserInteractive || (automatic && !Enabled)) return 0;
                Application.EnableVisualStyles();
                if (!automatic && !ShowSettings()) return 0;
                bool first;
                using (var mutex = new Mutex(false, @"Local\CatJapaneseInput.Update", out first)) {
                    if (!first) {
                        if (!automatic) MessageBox.Show("すでに更新を確認しています。", Title);
                        return 0;
                    }
                    ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
                    Update update;
                    using (var bytes = new MemoryStream())
                    using (var key = new StreamReader(Assembly.GetExecutingAssembly()
                                                     .GetManifestResourceStream("public-key.xml"))) {
                        Download(Update.Root + "latest-x64.txt", bytes, 2048);
                        update = Update.Parse(bytes.ToArray(), key.ReadToEnd());
                    }
                    if (!update.IsNewerThan(Current)) {
                        if (!automatic) MessageBox.Show("新しいバージョンはありません。", Title);
                        return 0;
                    }
                    if (automatic && !Enabled) return 0;
                    if (!automatic && MessageBox.Show("バージョン " + update.Version +
                        " に更新しますか？\n変換中の文字を確定し、設定画面を閉じてください。", Title,
                        MessageBoxButtons.YesNo) != DialogResult.Yes) return 0;
                    installing = true;
                    int result = Install(update, automatic);
                    if (result == 1602 || result == 1223) return result; // Cancelled by user.
                    if (result != 0 && result != 3010)
                        throw new InvalidOperationException("Windows Installer の終了コード " + result);
                    if (result == 3010 && !FilesReady(update.Version))
                        MessageBox.Show("更新を完了するには Windows を再起動してください。", Title);
                    else if (!automatic)
                        MessageBox.Show("更新が完了しました。開いていたアプリは開き直すと新版に切り替わります。", Title);
                    return result;
                }
            } catch (Exception error) {
                // Offline sign-ins must not interrupt typing.
                if (!automatic || installing)
                    MessageBox.Show("更新できませんでした。\n" + error.Message, Title,
                                    MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return 1;
            }
        }

        static bool FilesReady(Version version) {
            string dir = AppDomain.CurrentDomain.BaseDirectory;
            foreach (string name in new[] { "catj_server.exe", "catj_broker.exe", "catj_renderer.exe",
                    "catj_tool.exe", "catj_cache_service.exe", version + "-mozc_tip32.dll",
                    version + "-mozc_tip64.dll", version + "-catj_update.exe" }) {
                string path = Path.Combine(dir, name);
                if (!File.Exists(path)) return false;
                var info = FileVersionInfo.GetVersionInfo(path);
                if (new Version(info.FileMajorPart, info.FileMinorPart, info.FileBuildPart,
                                info.FilePrivatePart) != version) return false;
            }
            return true;
        }
    }
}
