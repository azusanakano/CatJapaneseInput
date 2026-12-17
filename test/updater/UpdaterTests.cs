using System;
using System.IO;
using System.Security.Cryptography;
using System.Text;
using CatJapaneseInput;

internal static class UpdaterTests {
    // SHA-256 of the three ASCII bytes "abc".
    const string Hash = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const string Payload = "CatJapaneseInput-Windows-x64\n3.35.6387.100\n" + Hash + "\n";

    static byte[] Sign(RSA key, string payload) {
        byte[] signature = key.SignData(Encoding.ASCII.GetBytes(payload),
            HashAlgorithmName.SHA256, RSASignaturePadding.Pkcs1);
        return Encoding.ASCII.GetBytes(payload + Convert.ToBase64String(signature) + "\n");
    }

    static void Reject(string test, Action action) {
        try { action(); }
        catch (Exception) { return; }
        throw new Exception("Unexpectedly accepted " + test);
    }

    static void TestClient(string releaseKey) {
        using (var key = new RSACng(3072)) {
            string xml = key.ToXmlString(false);
            byte[] wire = Sign(key, Payload);
            Update update = Update.Parse(wire, xml);
            if (update.Version != new Version("3.35.6387.100") || update.Hash != Hash ||
                update.Url != "https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/" +
                    "CatJapaneseInput-3.35.6387.100/CatJapaneseInput-3.35.6387.100-Windows-x64-unsigned.msi")
                throw new Exception("Unexpected update fields or download URL.");
            if (!update.IsNewerThan(new Version("3.35.6386.100")) ||
                !update.IsNewerThan(new Version("3.35.6386.999")) ||
                update.IsNewerThan(new Version("3.35.6387.99")) ||
                update.IsNewerThan(update.Version) || update.IsNewerThan(new Version("3.35.6388.0")))
                throw new Exception("Unexpected MSI version comparison.");

            update.Verify(new MemoryStream(Encoding.ASCII.GetBytes("abc")));
            Reject("altered MSI", () => update.Verify(new MemoryStream(Encoding.ASCII.GetBytes("abd"))));
            Reject("untrusted key", () => Update.Parse(wire, releaseKey));
            var tampered = Encoding.ASCII.GetString(wire).Replace("6387", "6388");
            Reject("altered metadata", () => Update.Parse(Encoding.ASCII.GetBytes(tampered), xml));

            // Sign malformed inputs so a signature failure cannot mask parser errors.
            foreach (string invalid in new[] {
                Payload.Replace("x64", "x86"), Payload.Replace("6387", "06387"),
                Payload.Replace(Hash, Hash.ToUpperInvariant()), Payload.Replace("\n", "\r\n")
            }) {
                byte[] signed = Sign(key, invalid);
                Reject("noncanonical payload", () => Update.Parse(signed, xml));
            }
            Array.Resize(ref wire, wire.Length - 1);
            Reject("missing final LF", () => Update.Parse(wire, xml));
        }
    }

    static int Main(string[] args) {
        try {
            string publicKey = File.ReadAllText(args[0]);
            TestClient(publicKey);
            if (args.Length >= 2) {
                Update update = Update.Parse(File.ReadAllBytes(args[1]), publicKey);
                if (args.Length == 3) {
                    Update previous = Update.Parse(File.ReadAllBytes(args[2]), publicKey);
                    if (!update.IsNewerThan(previous.Version))
                        throw new InvalidDataException("Expected a newer MSI than " + previous.Version);
                    Console.WriteLine("Verified update from " + previous.Version + " to " + update.Version);
                }
                string name = "CatJapaneseInput-" + update.Version;
                string msi = Path.Combine(Path.GetDirectoryName(args[1]), name, name + "-Windows-x64-unsigned.msi");
                using (var file = File.OpenRead(msi)) update.Verify(file);
                Console.WriteLine("Verified signed metadata and MSI for " + update.Version);
            }
            Console.WriteLine("Offline updater tests passed.");
            return 0;
        } catch (Exception e) {
            Console.Error.WriteLine(e);
            return 1;
        }
    }
}
