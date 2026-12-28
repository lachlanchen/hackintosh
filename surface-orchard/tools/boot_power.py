"""Install only the reviewed pre-login Wi-Fi power job for the next startup."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import stat
import subprocess
import tempfile

LABEL = "art.lazying.surface-orchard.boot-power"
HELPER = Path("/Library/Application Support/SurfaceOrchard/boot-power")
JOB = Path("/Library/LaunchDaemons") / (LABEL + ".plist")
PIN = "f4a970a9c1eb95dd2e140588910743d1b62ab0e18ccd9df3b4e2a2e166d42936"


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


def run(action, source=None):
    if action not in ("check", "enable", "rollback") or os.geteuid() == 0 or os.getuid() != os.geteuid():
        raise ValueError("Use the regular desktop account")
    contents = job()
    files = [(HELPER, PIN, 0o755), (JOB, sha256(contents).hexdigest(), 0o644)]
    for path, _, _ in files:
        for folder in path.parents:
            mode = folder.lstat()
            if not stat.S_ISDIR(mode.st_mode) or mode.st_uid or mode.st_mode & 0o022:
                raise ValueError("Unexpected startup folder: " + str(folder))
    if action == "enable":
        if not source or source.name != "boot-power" or not source.is_file() or source.is_symlink() or (
                sha256(source.read_bytes()).hexdigest() != PIN):
            raise ValueError("Expected exact reviewed helper")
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
    parser.add_argument("action", choices=("check", "enable", "rollback"))
    parser.add_argument("helper", type=Path, nargs="?")
    try:
        args = parser.parse_args()
        run(args.action, args.helper)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
