#!/usr/bin/env python3
"""Assemble a Debian IBus package without installing it or changing user settings."""

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[2]
NAME = "ibus-catj"
HOMEPAGE = "https://github.com/azusanakano/CatJapaneseInput"


def install(source, dest, mode=0o644):
    dest.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
    shutil.copyfile(source, dest)
    dest.chmod(mode)
    return dest


def package_version(bin_dir, component):
    # Mozc adjusts the revision for each platform before compiling the tools.
    lines = (bin_dir / "base/mozc_version.txt").read_text(encoding="utf-8").splitlines()
    fields = dict(line.split("=", 1) for line in lines if "=" in line)
    version = ".".join(fields[key] for key in ("MAJOR", "MINOR", "BUILD", "REVISION"))
    if component.findtext("version") != version:
        raise ValueError(f"IBus version differs from the compiled version {version}")
    return version + "-1"


def package(checkout, output):
    bin_dir = checkout / "src/bazel-bin"
    with tempfile.TemporaryDirectory(prefix="ibus-catj-") as tmp:
        work = Path(tmp)
        pkg = work / "debian" / NAME
        lib = pkg / "usr/lib/catj"
        share = pkg / "usr/share"
        doc = share / "doc" / NAME
        programs = [
            install(bin_dir / "unix/ibus/ibus_mozc", lib / "ibus-engine-catj", 0o755),
            install(bin_dir / "server/mozc_server", lib / "mozc_server", 0o755),
            install(bin_dir / "gui/tool/mozc_tool", lib / "mozc_tool", 0o755),
        ]
        component = install(bin_dir / "unix/ibus/mozc.xml", share / "ibus/component/catj.xml")
        xml = ET.parse(component)
        if xml.findtext("exec") != "/usr/lib/catj/ibus-engine-catj --ibus":
            raise ValueError("Not a CatJapaneseInput build")
        version = package_version(bin_dir, xml)
        with ZipFile(bin_dir / "unix/icons.zip") as icons:
            for name in icons.namelist():
                if not name.endswith(".png") or "/" in name:
                    continue
                filename = "product_icon.png" if name == "mozc.png" else name
                dest = share / NAME / filename
                dest.parent.mkdir(exist_ok=True)
                dest.write_bytes(icons.read(name))
        if not (share / NAME / "product_icon.png").is_file():
            raise ValueError("Missing IBus icon")
        desktop = share / "applications/catj-config.desktop"
        desktop.parent.mkdir()
        desktop.write_text("""[Desktop Entry]
Type=Application
Name=CatJapaneseInput Settings
Name[ja]=CatJapaneseInput の設定
Exec=/usr/lib/catj/mozc_tool --mode=config_dialog
Icon=/usr/share/ibus-catj/product_icon.png
Categories=Settings;Utility;
Terminal=false
""", encoding="utf-8")
        install(checkout / "LICENSE", doc / "copyright")
        install(checkout / "src/data/installer/credits_en.html", doc / "credits.html")
        install(ROOT / "native/mozc/third_party/utf8proc/LICENSE.md", doc / "utf8proc-LICENSE.md")
        install(ROOT / "docs/linux.md", doc / "README.ja.md")
        (doc / "NOTICE").write_text(
            f"CatJapaneseInput\n{HOMEPAGE}\nBased on Mozc (see copyright and credits.html).\n"
            "Includes utf8proc (see utf8proc-LICENSE.md), Google Material icons "
            "(Apache-2.0, /usr/share/common-licenses/Apache-2.0) and the Rust standard "
            "library (Apache-2.0 or MIT). Qt is dynamically linked.\n", encoding="utf-8")
        (work / "debian/control").write_text(
            f"Source: {NAME}\n\nPackage: {NAME}\nArchitecture: amd64\n", encoding="utf-8")
        # dpkg-shlibdeps locates the staged package by its DEBIAN directory.
        (pkg / "DEBIAN").mkdir()
        binaries = [p.relative_to(work) for p in programs]
        deps = subprocess.check_output(
            ["dpkg-shlibdeps", "-O", *binaries], cwd=work, text=True).strip()
        if not deps.startswith("shlibs:Depends="):
            raise ValueError(f"Could not determine runtime dependencies: {deps}")
        (pkg / "DEBIAN/control").write_text(f"""Package: {NAME}
Version: {version}
Section: utils
Priority: optional
Architecture: amd64
Maintainer: CatJapaneseInput contributors <azusanakano@users.noreply.github.com>
Homepage: {HOMEPAGE}
Depends: ibus (>= 1.5.26), qt6-qpa-plugins, {deps.split("=", 1)[1]}
Recommends: gnome-keyring, fonts-noto-cjk
Description: CatJapaneseInput Japanese input method for IBus
 Japanese conversion based on Mozc with on-device contextual ranking,
 custom dictionaries, a settings dialog and local correction history.
""", encoding="utf-8")
        output.mkdir(parents=True, exist_ok=True)
        deb = output / f"{NAME}_{version}_amd64.deb"
        subprocess.run(["dpkg-deb", "--build", "--root-owner-group", pkg, deb], check=True)
        with deb.open("rb") as source:
            digest = hashlib.file_digest(source, "sha256").hexdigest()
        deb.with_suffix(".deb.sha256").write_text(f"{digest}  {deb.name}\n", encoding="ascii")
        print(deb, digest)


if __name__ == "__main__":
    os.umask(0o022)
    package(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve())
