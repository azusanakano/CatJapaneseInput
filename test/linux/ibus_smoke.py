"""Exercise the installed package on a private D-Bus, IBus and virtual display."""

from contextlib import contextmanager
import os
from pathlib import Path
import secrets
import struct
import subprocess
import sys
import tempfile
import time


def launch():
    with tempfile.TemporaryDirectory(prefix="catj-ibus-") as home:
        env = {"PATH": "/usr/local/bin:/usr/bin:/bin", "LANG": "C.UTF-8", "HOME": home,
               "XDG_RUNTIME_DIR": home, "GSETTINGS_BACKEND": "memory",
               "CATJ_TEST_HOME": home}
        for name in ("CONFIG", "DATA", "CACHE"):
            directory = Path(home) / name.lower()
            directory.mkdir()
            env[f"XDG_{name}_HOME"] = str(directory)
        subprocess.run(["dbus-run-session", "--", "xvfb-run", "-a", sys.executable,
                        str(Path(__file__).resolve()), *sys.argv[1:]], env=env,
                       timeout=90, check=True)


@contextmanager
def running(*args):
    with subprocess.Popen(args) as process:
        try:
            yield process
        finally:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()


def exercise():
    import gi
    gi.require_version("IBus", "1.0")
    from gi.repository import GLib, IBus

    def wait_until(condition, seconds=6):
        end = time.monotonic() + seconds
        loop = GLib.MainContext.default()
        while time.monotonic() < end:
            while loop.pending():
                loop.iteration(False)
            if condition():
                return
            time.sleep(0.01)
        raise TimeoutError(f"IBus timed out. Preedit {preedit!r}, commits {commits!r}")

    def settle():
        until = time.monotonic() + 0.08
        wait_until(lambda: time.monotonic() >= until)

    preedit, commits, candidates = [], [], []
    IBus.init()
    wait_until(IBus.get_address)
    bus = IBus.Bus.new()
    wait_until(bus.is_connected)
    assert "catj-jp" in {e.get_name() for e in bus.list_engines()}
    ic = bus.create_input_context("catj-smoke")
    ic.connect("commit-text", lambda _, text: commits.append(text.get_text()))
    ic.connect("update-preedit-text",
               lambda _, text, cursor, visible: preedit.append(text.get_text()))
    ic.connect("update-lookup-table", lambda _, table, visible:
               candidates.extend(table.get_candidate(i).get_text()
                                 for i in range(table.get_number_of_candidates())))
    flags = IBus.Capabilite
    ic.set_capabilities(flags.PREEDIT_TEXT | flags.FOCUS | flags.SURROUNDING_TEXT |
                        flags.LOOKUP_TABLE | flags.AUXILIARY_TEXT | flags.PROPERTY)
    ic.focus_in()
    assert bus.set_global_engine("catj-jp")
    wait_until(lambda: ic.get_engine() and ic.get_engine().get_name() == "catj-jp")
    settle()

    def surrounding(text):
        ic.set_surrounding_text(IBus.Text.new_from_string(text), len(text), len(text))
        settle()

    def key(symbol):
        assert ic.process_key_event(symbol, 0, 0), f"Unhandled key {symbol}"
        settle()

    def convert(romaji, kana, result, prefix):
        surrounding(prefix)
        for ch in romaji:
            key(ord(ch))
        assert preedit[-1] == kana, preedit
        key(IBus.KEY_space)
        assert preedit[-1] == result, preedit
        count = len(commits)
        key(IBus.KEY_Return)
        assert commits[count:] == [result], commits
        surrounding(prefix + result)
        print(f"{romaji} → {kana} → {result}", flush=True)

    profile = Path(os.environ["XDG_CONFIG_HOME"]) / "catj"
    history = profile / "catj-input-history.bin"
    efficiency = profile / "catj-input-history.bin.efficiency"
    convert("nihongo", "にほんご", "日本語", "入力例：")
    convert("hashi", "はし", "箸", "夕食のため、箸を探した。\n")
    convert("hashi", "はし", "橋", "川を渡るため、橋を探した。\n")
    for ch in "yu-chu-bu":
        key(ord(ch))
    key(IBus.KEY_space)
    key(IBus.KEY_space)
    assert "YouTube" in candidates, candidates
    ic.reset()
    settle()
    time.sleep(0.6)
    if "--keyring" in sys.argv:
        wait_until(history.exists)
        saved = history.read_bytes()
        assert saved.startswith(b"CATJLNX1") and "日本語".encode() not in saved
        assert history.stat().st_mode & 0o777 == 0o600
        counts = efficiency.read_bytes()
        # Three commits, five Unicode scalars, 17 letters, 3 Spaces and 3 Enters.
        day = struct.unpack_from("<11Q", counts, 16)
        assert day[1:4] == (3, 5, 23), day
        print("Efficiency counters match 3 commits, 5 characters and 23 keys", flush=True)
    else:
        assert not history.exists()
        assert not efficiency.exists()
        saved = None
        counts = None
    ic.set_content_type(IBus.InputPurpose.FREE_FORM, IBus.InputHints.PRIVATE)
    settle()
    convert("nihongo", "にほんご", "日本語", "非公開：")
    time.sleep(0.6)
    assert (history.read_bytes() if history.exists() else None) == saved
    assert (efficiency.read_bytes() if efficiency.exists() else None) == counts
    for purpose in (IBus.InputPurpose.PASSWORD, IBus.InputPurpose.PIN):
        ic.set_content_type(purpose, 0)
        settle()
        assert not ic.process_key_event(ord("a"), 0, 0)
    print("Candidate list, private input, password, PIN and history passed", flush=True)
    ic.focus_out()
    assert not (Path(os.environ["XDG_CONFIG_HOME"]) / "mozc").exists()


if __name__ == "__main__":
    if not __debug__ or sys.argv[1:] not in ([], ["--keyring"]):
        sys.exit("Usage: /usr/bin/python3 ibus_smoke.py [--keyring]")
    if os.getenv("CATJ_TEST_HOME") and os.environ["CATJ_TEST_HOME"] == os.environ["HOME"]:
        if "--keyring" in sys.argv:
            subprocess.run(["gnome-keyring-daemon", "--unlock", "--components=secrets"],
                           input=secrets.token_hex().encode(), check=True)
            # Simulate the original settings dialog opting in before the
            # server starts. Only initialize a new file in this private home.
            profile = Path(os.environ["XDG_CONFIG_HOME"]) / "catj"
            profile.mkdir(mode=0o700, exist_ok=True)
            log = profile / "catj-input-history.bin.efficiency"
            log.touch(mode=0o600, exist_ok=False)
            log.write_bytes(struct.pack("<8sQ", b"CATJEFF1", 1) + bytes(30 * 88))
        # A server auto-started by the engine would outlive this private bus.
        with running("/usr/lib/catj/mozc_server") as server:
            ipc = Path(os.environ["XDG_CONFIG_HOME"]) / "catj/.session.ipc"
            deadline = time.monotonic() + 10
            while not ipc.exists():
                if server.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError("CatJapaneseInput server failed to start")
                time.sleep(0.02)
            with running("ibus-daemon", "--single", "--cache=none",
                         "--emoji-extension=disable"):
                exercise()
    else:
        launch()
