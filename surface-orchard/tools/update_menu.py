"""Atomically update only the existing per-user Orchard menu; keep the old binary."""
import argparse
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile


def install(source):
    if not os.getuid():
        raise ValueError("Run as the logged-in user")
    folder = Path.home() / "Library/Application Support/SurfaceOrchard/Menu"
    exe = folder / "OrchardWiFi"
    label = "art.lazying.surface-orchard.wifi-menu"
    agent = Path.home() / "Library/LaunchAgents" / (label + ".plist")
    cfg = plistlib.loads(agent.read_bytes())
    if (cfg.get("Label") != label or cfg.get("ProgramArguments") != [str(exe)] or
            exe.is_symlink() or not exe.is_file() or exe.stat().st_uid != os.getuid()):
        raise ValueError("Not the existing user-owned Orchard install")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", source], check=True)
    old = exe.read_bytes()
    backup = folder / ("OrchardWiFi.previous-" + hashlib.sha256(old).hexdigest()[:16])
    if not backup.exists():
        with backup.open("xb") as f:
            f.write(old)
        backup.chmod(0o700)
    if backup.is_symlink() or backup.read_bytes() != old:
        raise ValueError("Backup failed readback")
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        stage = Path(tmp) / exe.name
        shutil.copy2(source, stage)
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", stage], check=True)
        os.replace(stage, exe)
        kick = ["/bin/launchctl", "kickstart", "-k", f"gui/{os.getuid()}/{label}"]
        try:
            subprocess.run(kick, check=True)
        except Exception:
            shutil.copy2(backup, stage)
            os.replace(stage, exe)
            subprocess.run(kick, check=False)
            raise
    print("Previous menu:", backup.name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    install(parser.parse_args().binary.resolve(strict=True))
