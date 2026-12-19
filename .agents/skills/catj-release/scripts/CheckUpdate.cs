// Run the previous MSI's .NET Framework client in a separate process.
// Use its embedded public key and its own parser. Never run Main or Install.
using System;
using System.IO;
using System.Linq;
using System.Net;
using System.Reflection;

internal static class CheckUpdate {
    const BindingFlags Static = BindingFlags.Static | BindingFlags.NonPublic;
    const BindingFlags Instance = BindingFlags.Instance | BindingFlags.NonPublic;
    const string Root = "https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/";

    static void Require(bool value, string message) {
        if (!value) throw new InvalidDataException(message);
    }

    static byte[] DownloadBytes(MethodInfo download, string url) {
        using (var bytes = new MemoryStream()) {
            download.Invoke(null, new object[] { url, bytes, 2048 });
            return bytes.ToArray();
        }
    }

    static int Main(string[] args) {
        try {
            // Run the checked-out parser before extracting the previous MSI.
            // No test signing key, installation or client entry point is needed.
            if (args[0] == "VerifyLocal") {
                string publicKey = File.ReadAllText(args[1]);
                var previous = CatJapaneseInput.Update.Parse(File.ReadAllBytes(args[2]), publicKey);
                var release = CatJapaneseInput.Update.Parse(File.ReadAllBytes(args[3]), publicKey);
                Require(release.IsNewerThan(previous.Version), "Expected a newer MSI");
                using (var file = File.OpenRead(args[4])) previous.Verify(file);
                using (var file = File.OpenRead(args[5])) release.Verify(file);
                Console.WriteLine("Verified both manifests and MSIs: {0} -> {1}", previous.Version, release.Version);
                return 0;
            }
            var assembly = Assembly.LoadFrom(args[0]);
            var client = assembly.GetType("CatJapaneseInput.Updater", true);
            var update = assembly.GetType("CatJapaneseInput.Update", true);
            var current = (Version)client.GetField("Current", Static).GetValue(null);
            Require(current.ToString() == args[1], "Wrong previous updater version");
            Require((string)update.GetField("Root", Static).GetRawConstantValue() == Root, "Unexpected channel");
            var target = new Version(args[2]);
            string manifest = args[3], msi = args[4];
            bool live = args[5] == "Published";
            Console.WriteLine("Client={0} Mode={1}", current, args[5]);
            var download = client.GetMethod("Download", Static);
            ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
            byte[] expected = File.ReadAllBytes(manifest);
            byte[] bytes = live ? DownloadBytes(download, Root + "latest-x64.txt") : expected;
            object candidate;
            using (var key = new StreamReader(assembly.GetManifestResourceStream("public-key.xml"))) {
                candidate = update.GetMethod("Parse", Static).Invoke(null, new object[] { bytes, key.ReadToEnd() });
            }
            var actual = (Version)update.GetField("Version", Instance).GetValue(candidate);
            Console.WriteLine("Signature=OK Target={0}", actual);
            Require(actual == target && bytes.SequenceEqual(expected), "Unexpected release or stale manifest");
            string url = (string)update.GetProperty("Url", Instance).GetValue(candidate, null);
            Require(url == Root + "CatJapaneseInput-" + target + "/" + Path.GetFileName(msi), "Wrong MSI URL");
            var newer = update.GetMethod("IsNewerThan", Instance);
            foreach (var version in args.Skip(6).Select(s => new Version(s)).Concat(new[] {current, target}).Distinct()) {
                bool offered = (bool)newer.Invoke(candidate, new object[] { version });
                Console.WriteLine("InstalledVersion={0} UpdateAvailable={1}", version, offered);
                Require(offered == (version != target), "Unexpected update decision");
            }

            var verify = update.GetMethod("Verify", Instance);
            using (var local = File.OpenRead(msi)) {
                verify.Invoke(candidate, new object[] { local });
                if (live) {
                    Console.WriteLine("GET " + url);
                    using (var package = new MemoryStream()) {
                        download.Invoke(null, new object[] { url, package, 100 * 1024 * 1024 });
                        Require(package.Length == local.Length, "Incorrect published MSI size");
                        package.Position = 0;
                        verify.Invoke(candidate, new object[] { package });
                    }
                    Require(DownloadBytes(download, url + ".sha256").SequenceEqual(File.ReadAllBytes(msi + ".sha256")),
                            "Published SHA-256 file differs");
                }
            }
            Console.WriteLine("MSI verification OK. No installation.");
            return 0;
        } catch (Exception e) {
            for (var error = e; error != null; error = error.InnerException)
                Console.Error.WriteLine("{0}: {1}", error.GetType().Name, error.Message);
            return 1;
        }
    }
}
