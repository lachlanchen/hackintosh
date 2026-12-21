"""Manual cross-device checks. No recipient lookup or clipboard reads."""
import os
from pathlib import Path
import secrets
import stat
import subprocess
import sys
import tempfile
import time


def ticket():
    def segment():
        return "".join(secrets.choice("ABCDEFGHJKLMNPQRSTUVWXYZ") for _ in range(4))
    return segment() + "-" + segment()


def panel(code, *, available_only=False, returned=None):
    with tempfile.TemporaryDirectory(prefix="orchard-airdrop-") as folder:
        exe = Path(folder) / "OrchardShare"
        subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("share_test.m"), "-framework", "AppKit", "-o", exe],
                       check=True, timeout=60)
        mode = "--available" if available_only else "--panel"
        if returned is not None and not available_only:
            mode = "--return-panel"
            code += returned
        return subprocess.run([exe, mode], input=code.encode("ascii"), timeout=200).returncode


def _receive(folder, name, expected):
    """Read only a single, new regular file. Never enumerate Downloads."""
    try:
        seen = os.stat(name, dir_fd=folder, follow_symlinks=False)
    except FileNotFoundError:
        return None
    if (not stat.S_ISREG(seen.st_mode) or seen.st_uid != os.getuid() or
            seen.st_nlink != 1 or seen.st_size > len(expected)):
        return False
    if seen.st_size < len(expected):
        return None
    fd = os.open(name, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW, dir_fd=folder)
    try:
        def same(info):
            return (os.path.samestat(seen, info) and info.st_nlink == 1 and
                    info.st_uid == seen.st_uid and info.st_size == seen.st_size and
                    info.st_mtime_ns == seen.st_mtime_ns and info.st_ctime_ns == seen.st_ctime_ns)
        return (same(os.fstat(fd)) and os.read(fd, len(expected) + 1) == expected and
                same(os.fstat(fd)) and same(os.stat(name, dir_fd=folder, follow_symlinks=False)))
    finally:
        os.close(fd)


def round_trip():
    from check_airdrop import observe
    if observe() != 0:
        print("Local AirDrop prerequisites missing. No file created or chooser opened.")
        return 77
    code, suffix = ticket(), ticket()
    name = f"Orchard-AirDrop-{suffix}.txt"
    expected = f"Orchard AirDrop check: {code}\n".encode("ascii")
    folder = os.open(Path.home() / "Downloads", os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        try:
            os.stat(name, dir_fd=folder, follow_symlinks=False)
        except FileNotFoundError:
            pass
        else:
            print("Test name already in use. No file shared.")
            return 77
        print("Choose your iPad in AirDrop. Share that same file back to the Mac, unchanged.", flush=True)
        if panel(code, returned=suffix):
            print("No completed AirDrop panel.")
            return 77
        deadline = time.monotonic() + 120
        while time.monotonic() < deadline:
            result = _receive(folder, name, expected)
            if result is not None:
                if result:
                    print("Exact test file returned to Downloads. Sender and transport not independently verified.")
                    return 0
                break
            time.sleep(0.5)
        print("No matching return file confirmed. Panel completion alone does not prove delivery.")
        return 77
    finally:
        os.close(folder)


def run(method, *, paired=False):
    if method not in ("airdrop", "clipboard"):
        raise ValueError("Select a single sharing test")
    if paired and method != "airdrop":
        raise ValueError("Round trip requires AirDrop")
    if (os.geteuid() == 0 or os.getuid() != os.geteuid() or not sys.stdin.isatty()
            or not sys.stdout.isatty() or os.stat("/dev/console").st_uid != os.getuid()):
        raise ValueError("Run this check in Terminal as the signed-in Mac user, without sudo")
    try:
        if paired:
            return round_trip()
        if method == "clipboard":
            print("This replaces the Mac clipboard with temporary test text. It does not read the old contents.")
            if input("Type COPY to continue: ").strip() != "COPY":
                print("Cancelled. Clipboard unchanged.")
                return 77
            code = ticket()
            subprocess.run(["/usr/bin/pbcopy"], input=f"Orchard Clipboard check: {code}".encode("ascii"),
                           check=True, timeout=10)
            print("Paste now on the other device, for example in a new note.")
        else:
            code = ticket()
            print("Choose your device in Apple's AirDrop panel. Only a generated test file is shared.", flush=True)
            if panel(code) != 0:
                print("No confirmed AirDrop delivery.")
                return 77
            print("Panel closed. Open Orchard-AirDrop-Test.txt on the receiving device.")
        answer = input("Enter the Orchard label shown there (ABCD-EFGH), or Return if missing: ")
        if answer.strip().upper() != code:
            print("Receipt not confirmed. Do not enter an account or login code.")
            return 77
        print("Matching label reported by the operator. This does not verify the reverse direction.")
        return 0
    except (EOFError, KeyboardInterrupt):
        print("Receipt not confirmed.")
        return 77
