"""Install only the reviewed pre-login Wi-Fi power job for the next startup."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import stat
import subprocess
import tempfile
from uuid import uuid4

LABEL = "art.lazying.surface-orchard.boot-power"
HELPER = Path("/Library/Application Support/SurfaceOrchard/boot-power")
JOB = Path("/Library/LaunchDaemons") / (LABEL + ".plist")
FIRST = "f4a970a9c1eb95dd2e140588910743d1b62ab0e18ccd9df3b4e2a2e166d42936"
SECOND = "f48dce7d2ba155fc0cebb4b1ab3350b12211d9c3a69265fd4716d045ae3f35be"
THIRD = "fecedad37641294ad247ded3da8993c26d9c60a4a6405ba2ca2192facf0eeeea"
PIN = "74369c64e103b33d6d7baed7a791b086edff21a36a6ac430d722c663c3fd7804"
FLOW_PIN = "1f7aa61b66321cb3ef18074fda011affd84f5f93cb0cf8366593189dbe89fa26"
REPLY_PIN = "b0fa6fb8922bf2d51639b71c836fe1ab1f094ae8ed0107fa876cf66f6f9f9bf6"
BURST_PIN = "e48b28f7c5811c86befe4960b757032aea3987c1cbd11ad2ba7f2b508f009e8a"
SEND_PIN = "eb9a0b7a4e4069fd22685e2dc6bf9383f6c5e80dda9889aae5b3ea7b5ffbc83e"
NEAR_PIN = "a0f63e31c4b7d3300803c60cf7e23959c4a34d69855d67a7d9436fa7b6811f30"
WAVE_PIN = "d75f80339cb4ab4b755d45c46d8744508409c4030dc52c772475e4ade1ea1de4"
CARRY_PIN = "ab73130bc40282c9d51b9d8228e4b9cf949570e2020c20dae690af5384a37d20"
SIGNAL_PIN = "f9fe130a6e50524085e9d3bd79de18a245194866cba5ce8f3fac7d21d33101c4"
RETRY_PIN = "2fffdc8b56fe8adb3a76ebe9968c0b2293c604568bdc180c91a73a6f1704d2f3"
PULSE_PIN = "de288d311b47e40530cc8a0345214c0b1a6d844221e0fa232d658a8a41c91dbc"
RECEIPT_PIN = "39809672a0baa660b2e4d168b4aa4e1f3da51952b1c1bf721664cc754e29abdb"


def job():
    return plistlib.dumps(dict(Label=LABEL, ProgramArguments=[str(HELPER)],
                               RunAtLoad=True, LaunchOnlyOnce=True))


def verify(path, pin, mode):
    info = path.lstat()
    if (not stat.S_ISREG(info.st_mode) or info.st_uid != 0 or info.st_gid != 0 or
            info.st_nlink != 1 or stat.S_IMODE(info.st_mode) != mode or
            sha256(path.read_bytes()).hexdigest() != pin):
        raise ValueError("Unrecognized installed file: " + str(path))


def inspect():
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", HELPER], check=True, timeout=10)
    subprocess.run([HELPER, "--inspect"], check=True, timeout=8)


def admin(*args):
    subprocess.run(["/usr/bin/sudo", "-n", *args], check=True, timeout=15)


def swap(source, previous, new, *, target=None):
    target = HELPER if target is None else target
    stage = target.with_name(".boot-power-" + uuid4().hex)
    verify(target, previous, 0o755)
    admin("/usr/bin/install", "-o", "root", "-g", "wheel", "-m", "755", source, stage)
    try:
        verify(stage, new, 0o755)
        verify(target, previous, 0o755)
        admin("/bin/mv", "-f", stage, target)
        verify(target, new, 0o755)
    finally:
        if os.path.lexists(stage):
            admin("/bin/rm", stage)


def prior(helper, name, pins, action):
    # Retain each prior generation. A damaged recent backup must block a
    # restore, not silently select an older version of a different profile.
    if not stat.S_ISREG(helper.lstat().st_mode):
        raise ValueError("Expected a regular boot helper")
    active = sha256(helper.read_bytes()).hexdigest()
    for number, pin in reversed(list(enumerate(pins, start=1))):
        archive = helper.with_name(f"{name}-v{number}")
        if os.path.lexists(archive) or (action == "upgrade" and active == pin):
            return archive, pin
    raise ValueError("No matching boot helper or backup")


def run(action, source=None):
    if action not in ("check", "enable", "upgrade", "restore", "rollback") or os.geteuid() == 0 or os.getuid() != os.geteuid():
        raise ValueError("Use the regular desktop account")
    contents = job()
    files = [(HELPER, PIN, 0o755), (JOB, sha256(contents).hexdigest(), 0o644)]
    for path, _, _ in files:
        for folder in path.parents:
            mode = folder.lstat()
            if not stat.S_ISDIR(mode.st_mode) or mode.st_uid or mode.st_mode & 0o022:
                raise ValueError("Unexpected startup folder: " + str(folder))
    if action in ("enable", "upgrade"):
        if not source or source.name != "boot-power" or not source.is_file() or source.is_symlink() or (
                sha256(source.read_bytes()).hexdigest() != PIN):
            raise ValueError("Expected exact reviewed helper")
    if action in ("upgrade", "restore"):
        verify(*files[1])
        backup, previous = prior(HELPER, "boot-power", (FIRST, SECOND, THIRD), action)
        if action == "restore":
            verify(backup, previous, 0o755)
            swap(backup, PIN, previous)
            print("Restored the previous helper for next boot.")
            return
        verify(HELPER, previous, 0o755)
        if not os.path.lexists(backup):
            admin("/usr/bin/install", "-o", "root", "-g", "wheel", "-m", "755", HELPER, backup)
        verify(backup, previous, 0o755)
        swap(source.resolve(strict=True), previous, PIN)
        try:
            verify(*files[1])
            inspect()
        except BaseException:
            swap(backup, PIN, previous)
            raise
        print("Updated only the pre-login helper. No job reload or power request.")
        return
    if action == "enable":
        if any(os.path.lexists(row[0]) for row in files):
            raise ValueError("Already installed or unexpected files; use check")
        with tempfile.TemporaryDirectory() as tmp:
            plist = Path(tmp) / JOB.name
            plist.write_bytes(contents)
            subprocess.run(["/usr/bin/plutil", "-lint", plist], check=True, timeout=5)
            installed = []
            try:
                for row, origin in zip(files, (source.resolve(strict=True), plist)):
                    dest, _, mode = row
                    admin("/usr/bin/install", "-o", "root", "-g", "wheel", "-m", format(mode, "o"),
                          origin, dest)
                    verify(*row)
                    installed.append(row)
                    if dest == HELPER:
                        inspect()
            except BaseException:
                for row in reversed(installed):
                    verify(*row)
                    admin("/bin/rm", row[0])
                raise
        print("Installed for next boot. No job load or power request.")
        return
    if action == "check" and HELPER.is_file() and not HELPER.is_symlink():
        pin = sha256(HELPER.read_bytes()).hexdigest()
        if pin in (FLOW_PIN, REPLY_PIN, BURST_PIN, SEND_PIN, NEAR_PIN, WAVE_PIN, CARRY_PIN, SIGNAL_PIN, RETRY_PIN, PULSE_PIN, RECEIPT_PIN):
            files[0] = (HELPER, pin, 0o755)
    for row in files:
        verify(*row)
    if action == "rollback":
        for path, _, _ in reversed(files):
            admin("/bin/rm", path)
        print("Removed the two matching next-boot files. Login menu unchanged.")
    else:
        print("Both pre-login files verified. Not proof of early power.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("check", "enable", "upgrade", "restore", "rollback"))
    parser.add_argument("helper", type=Path, nargs="?")
    try:
        args = parser.parse_args()
        run(args.action, args.helper)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
