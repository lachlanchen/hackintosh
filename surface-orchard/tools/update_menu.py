"""Update the existing user menu. By default leave the running process alone."""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import stat
import subprocess
import tempfile

from update_camera_app import ROOT, exchange

LABEL = "art.lazying.surface-orchard.wifi-menu"


def owned(path, *, directory=False, limit=8*1024*1024):
    info = path.lstat()
    if (path.resolve(strict=True) != path or info.st_uid != os.getuid() or info.st_mode & 0o022
            or (not stat.S_ISDIR(info.st_mode) if directory else
                not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or not 0 < info.st_size <= limit)):
        raise ValueError("Expected a private user-owned Orchard path: " + str(path))
    return info


def verify(path):
    info = owned(path)
    if not info.st_mode & stat.S_IXUSR:
        raise ValueError("Menu is not executable")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", '-R=identifier "' + LABEL + '"', path],
                   check=True, timeout=10)
    data = path.read_bytes()
    if not os.path.samestat(info, path.lstat()) or len(data) != info.st_size:
        raise ValueError("Menu changed while checking")
    return data


def existing():
    if not os.getuid():
        raise ValueError("Run as the logged-in user")
    folder = Path.home() / "Library/Application Support/SurfaceOrchard/Menu"
    exe = folder / "OrchardWiFi"
    agent = Path.home() / "Library/LaunchAgents" / (LABEL + ".plist")
    owned(folder, directory=True)
    owned(agent, limit=65536)
    cfg = plistlib.loads(agent.read_bytes())
    if (not isinstance(cfg, dict) or cfg.get("Label") != LABEL or cfg.get("ProgramArguments") != [str(exe)]
            or cfg.get("Program", str(exe)) != str(exe)):
        raise ValueError("Not the existing user-owned Orchard install")
    return exe, verify(exe)


def install(source, *, restart=False):
    exe, old = existing()
    folder = exe.parent
    new = verify(source)
    if new == old:
        print("Matching Orchard menu already on disk. No changes.")
        return
    backup = folder / ("OrchardWiFi.previous-" + hashlib.sha256(old).hexdigest()[:16])
    if not backup.exists():
        with backup.open("xb") as f:
            f.write(old)
        backup.chmod(0o700)
    if verify(backup) != old:
        raise ValueError("Backup failed readback")
    # The swapped file may belong to a concurrent update. Never automatically
    # delete this directory on a failed readback.
    stage = Path(tempfile.mkdtemp(dir=folder, prefix=".menu-")) / exe.name
    shutil.copy2(source, stage)
    staged = stage.lstat()
    if verify(stage) != new or existing() != (exe, old):
        raise ValueError("Concurrent change. Inspect staging folder: " + str(stage.parent))
    kick = ["/bin/launchctl", "kickstart", "-k", f"gui/{os.getuid()}/{LABEL}"]
    exchange(stage, exe)
    try:
        if verify(stage) != old or verify(exe) != new or not os.path.samestat(staged, exe.lstat()):
            raise ValueError("Menu swap failed readback")
        if restart:
            subprocess.run(kick, check=True, timeout=20)
    except BaseException:
        if os.path.samestat(staged, exe.lstat()) and exe.read_bytes() == new:
            exchange(stage, exe)
            if restart:
                subprocess.run(kick, check=False, timeout=20)
        print("Check retained menu:", stage)
        raise
    stage.unlink()
    stage.parent.rmdir()
    print("Previous menu:", backup.name)
    if not restart:
        print("Staged for next normal launch. No running service or radio was restarted.")


def build_and_stage():
    existing()
    subprocess.run(["/bin/bash", ROOT/"scripts/build_menu.sh"], check=True, cwd=ROOT, timeout=240)
    source = ROOT/"build/OrchardWiFi"
    verify(source)
    for name in ("refresh", "airpods", "open", "decoder", "autojoin", "keychain-queue", "native-power"):
        subprocess.run([source, "--test-" + name], check=True, timeout=15)
    install(source)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("--restart", action="store_true", help="also restart an idle menu now")
    args = parser.parse_args()
    install(args.binary.absolute(), restart=args.restart)
