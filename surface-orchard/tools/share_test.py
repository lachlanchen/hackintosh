"""Manual cross-device checks. No recipient lookup or clipboard reads."""
import os
from pathlib import Path
import secrets
import subprocess
import sys
import tempfile


def ticket():
    def segment():
        return "".join(secrets.choice("ABCDEFGHJKLMNPQRSTUVWXYZ") for _ in range(4))
    return segment() + "-" + segment()


def panel(code, *, available_only=False):
    with tempfile.TemporaryDirectory(prefix="orchard-airdrop-") as folder:
        exe = Path(folder) / "OrchardShare"
        subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("share_test.m"), "-framework", "AppKit", "-o", exe],
                       check=True, timeout=60)
        cmd = [exe, "--available" if available_only else "--panel"]
        return subprocess.run(cmd, input=code.encode("ascii"), timeout=200).returncode


def run(method):
    if method not in ("airdrop", "clipboard"):
        raise ValueError("Select a single sharing test")
    if (os.geteuid() == 0 or os.getuid() != os.geteuid() or not sys.stdin.isatty()
            or not sys.stdout.isatty() or os.stat("/dev/console").st_uid != os.getuid()):
        raise ValueError("Run this check in Terminal as the signed-in Mac user, without sudo")
    try:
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
