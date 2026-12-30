#!/usr/bin/env python3
"""Build the IBus edition in a disposable copy of the pinned Mozc source."""

import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import tempfile
import unicodedata

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
NATIVE = ROOT / "native/mozc"
PATCHES = ROOT / "tools/mozc"
PIN = "a4541df29db443b49f81cf54665873b68fde9efa"


def run(*args, **kwargs):
    subprocess.run(args, check=True, **kwargs)


def dictionary():
    # Both platforms keep the originals first, in manifest order.
    # Half-width voiced kana must remain two scalars in the TSV loader.
    narrow = {}
    for code in range(0xff61, 0xffa0):
        half = chr(code)
        narrow[unicodedata.normalize("NFKC", half)] = half
    entries, variants = [], []
    names = (NATIVE / "dictionaries.txt").read_text(encoding="utf-8-sig").splitlines()
    if not names or len(names) != len(set(names)):
        raise ValueError("Empty or duplicate dictionary list in dictionaries.txt")
    for name in names:
        if not re.fullmatch(r"[a-z0-9-]+-dictionary\.tsv", name):
            raise ValueError(f"Invalid dictionary name in dictionaries.txt: {name}")
        path = NATIVE / name
        rows = path.read_text(encoding="utf-8-sig").splitlines()
        if not rows:
            raise ValueError(f"Empty dictionary file {path}.")
        for line, row in enumerate(rows, 1):
            match = re.fullmatch(r"([^\t]+)((?:\t[0-9]+){3}\t[^\t]+)", row)
            if not match:
                raise ValueError(f"Invalid dictionary entry in {path} at line {line}.")
            reading, definition = match.groups()
            katakana = "".join(chr(ord(c) + 0x60) if "ぁ" <= c <= "ゖ" else c
                               for c in reading)
            half = "".join(narrow.get(c, c) for c in unicodedata.normalize("NFD", katakana))
            entries.append(row)
            variants.extend((katakana + definition, half + definition + "\tCATJ_LITERAL_READING"))
    return "\n".join(entries + variants) + "\n"


def apply(checkout, patch, *opts):
    run("git", "apply", "--whitespace=error", *opts, patch, cwd=checkout)


def stage_dictionary(checkout):
    apply(checkout, PATCHES / "catj-english-dictionary.patch")
    (checkout / "src/data_manager/oss/catj_english_dictionary.tsv").write_text(
        dictionary(), encoding="utf-8")


def stage_engine(checkout, model, library):
    apply(checkout, PATCHES / "catj-context-licenses.patch")
    for part in ("product-name", "protocol", "engine", "session", "version"):
        apply(checkout, PATCHES / f"catj-{part}.patch")
    apply(checkout, PATCHES / "catj-settings.patch", "--include=src/gui/config_dialog/*")
    apply(checkout, HERE / "mozc-linux.patch")
    src = checkout / "src"
    for folder, dest in ((".", "catj"), ("engine", "engine"),
                         ("gui/config_dialog", "gui/config_dialog")):
        (src / dest).mkdir(exist_ok=True)
        for path in (NATIVE / folder).iterdir():
            if path.suffix in (".cc", ".h") or path.name == "BUILD.bazel":
                shutil.copyfile(path, src / dest / path.name)
    # Retain the common adapter's include paths. Only the libsecret, Qt
    # and IBus bridges need platform-specific native glue.
    profile = src / "win32/catj"
    profile.mkdir(exist_ok=True)
    for name in ("input_history.cc", "input_history.h", "efficiency_log.cc", "efficiency_log.h"):
        shutil.copyfile(NATIVE / "win32" / name, profile / name)
    for name in ("BUILD.bazel", "secret_service.cc", "profile_test.cc"):
        shutil.copyfile(NATIVE / "linux" / name, profile / name)
    for path in (NATIVE / "linux").glob("catj_ibus*"):
        shutil.copyfile(path, src / "unix/ibus" / path.name)
    shutil.copyfile(model, src / "catj/catj-model.bin")
    shutil.copyfile(library, src / "catj/libcatj_core.a")


def smoke(handler, work):
    fixtures = sorted((ROOT / "test/fixtures").glob("mozc-*.tsv"))
    if not fixtures:
        raise ValueError("No Mozc conversion fixtures found")
    for fixture in fixtures:
        commands = fixture.read_text(encoding="utf-8").rstrip("\n")
        if not re.search(r"^EXPECT_", commands, re.M):
            raise ValueError(f"No assertions in {fixture}")
        # The pinned interpreter also succeeds on unreadable input. SHOW's
        # cursor proves that it actually reached the end of the file.
        script = work / fixture.name
        script.write_text(commands + "\nSHOW\n", encoding="utf-8")
        result = subprocess.check_output(
            [handler, "--dictionary=oss", "--test", f"--profile={work / fixture.stem}",
             f"--input={script}"], cwd=work, text=True,
            env={**os.environ, "DBUS_SESSION_BUS_ADDRESS": f"unix:path={work}/no-bus"})
        if not re.search(r"\([0-9]+\)$", result, re.M):
            raise ValueError(f"Missing SHOW output for {fixture}")
        print(f"Passed {fixture.name}")


def build(pristine, work, output, jobs):
    bazel = os.getenv("BAZEL", "bazelisk")
    for tool in ("cargo", "git", "node", "dpkg-shlibdeps", "dpkg-deb", bazel):
        if not shutil.which(tool):
            raise SystemExit(f"Missing build tool: {tool}")
    unicode_version = subprocess.check_output(
        ["node", "-p", "process.versions.unicode"], text=True).strip()
    if unicode_version not in ("17.0", "17.0.0"):
        raise SystemExit("Use Node.js with Unicode 17.0 data.")
    run("pkg-config", "--print-errors", "--exists", "ibus-1.0 >= 1.5.26",
        "libsecret-1", "libsodium", "Qt6Widgets")
    checkout = work / "mozc"
    src = checkout / "src"
    if not pristine:
        pristine = work / "pristine"
        run("git", "init", "-q", pristine)
        run("git", "fetch", "--depth=1", "https://github.com/google/mozc.git", PIN, cwd=pristine)
        run("git", "checkout", "--detach", "FETCH_HEAD", cwd=pristine)
    head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=pristine, text=True).strip()
    if head != PIN:
        raise ValueError(f"Mozc must be at {PIN}")
    run("git", "diff", "--quiet", "HEAD", "--", cwd=pristine)
    run("git", "init", "-q", checkout)
    with tempfile.TemporaryFile(dir=work) as archive:
        run("git", "archive", PIN, cwd=pristine, stdout=archive)
        archive.seek(0)
        run("tar", "-xf", "-", cwd=checkout, stdin=archive)

    flags = ["--config=release_build", f"--jobs={jobs}"]

    def compile_targets(*targets):
        run(bazel, "--batch", "build", *flags, *targets, cwd=src)

    cargo = ["--manifest-path", NATIVE / "rust/Cargo.toml", "--target-dir",
             work / "cargo", "--locked", "--offline", "--features", "linux-ibus"]
    run("cargo", "test", *cargo)
    run("cargo", "build", "--release", *cargo)
    compile_targets("//converter:converter_main")
    converter = work / "converter_main"
    shutil.copy(src / "bazel-bin/converter/converter_main", converter)
    stage_dictionary(checkout)
    compile_targets("//data_manager/oss:mozc.data")
    data = src / "bazel-bin/data_manager/oss/mozc.data"
    samples, weights, model = (work / s for s in ("samples.jsonl", "model.json", "model.bin"))
    run("node", PATCHES / "capture.mjs", pristine, converter, data,
        NATIVE / "smoke-training-input.jsonl", "--output", samples)
    run("node", ROOT / "tools/train.mjs", samples, weights, "--epochs", "480", "--seed", "9")
    run("node", PATCHES / "export-model.mjs", weights, model)
    stage_engine(checkout, model, work / "cargo/release/libcatj_core.a")
    compile_targets("//unix/ibus:ibus_mozc", "//server:mozc_server", "//gui/tool:mozc_tool",
                    "//session:session_handler_main", "//data_manager/oss:mozc.data")
    with data.open("rb") as source:
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    if model.read_bytes()[16:80] != digest.encode():
        raise ValueError("Packaged dictionary differs from the training dictionary")
    run(bazel, "--batch", "test", *flags, "--test_output=errors", "//catj:context_test",
        "//catj:commit_tracker_test", "//catj:correction_history_test",
        "//engine:catj_reranker_test", "//unix/ibus:catj_ibus_test",
        "//win32/catj:catj_profile_test", cwd=src)
    smoke(src / "bazel-bin/session/session_handler_main", work)
    run("python3", HERE / "package.py", checkout, output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--mozc", type=Path, help="Existing clean checkout at " + PIN)
    parser.add_argument("--output", type=Path, default=ROOT / "dist/linux")
    parser.add_argument("--jobs", type=int, default=min(8, os.cpu_count() or 1))
    args = parser.parse_args()
    if platform.system() != "Linux" or platform.machine() != "x86_64":
        parser.error("Build on x86-64 Linux")
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    with tempfile.TemporaryDirectory(prefix="catj-linux-") as tmp:
        os.environ["XDG_CONFIG_HOME"] = str(Path(tmp) / "config")
        Path(os.environ["XDG_CONFIG_HOME"]).mkdir()
        build(args.mozc and args.mozc.resolve(), Path(tmp), args.output.resolve(), args.jobs)
