"""Install a Surface Orchard touch or menu-bar build for the current GUI user only."""
import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    binary = parser.parse_args().binary.resolve(strict=True)
    components = {"OrchardTouch": ("Touch","touch"), "OrchardWiFi": ("Menu","wifi-menu")}
    if os.geteuid() == 0 or binary.name not in components:
        raise SystemExit("Use the logged-in user and an OrchardTouch or OrchardWiFi executable")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", binary], check=True)
    home = Path.home() / "Library"
    directory, suffix = components[binary.name]
    folder = home / "Application Support/SurfaceOrchard" / directory
    folder.mkdir(parents=True, exist_ok=True)
    exe = folder / binary.name
    label = "art.lazying.surface-orchard." + suffix
    agent = home / "LaunchAgents" / (label + ".plist")
    if exe.exists() or agent.exists():
        raise SystemExit("Installation already exists; not overwriting")
    with exe.open("xb") as dest, binary.open("rb") as src:
        shutil.copyfileobj(src, dest)
    exe.chmod(0o755)
    agent.parent.mkdir(exist_ok=True)
    try:
        with agent.open("xb") as f:
            plistlib.dump({"Label": label, "ProgramArguments": [str(exe)], "RunAtLoad": True}, f)
        try:
            subprocess.run(["/bin/launchctl", "bootstrap", f"gui/{os.getuid()}", agent], check=True)
        except Exception:
            agent.unlink()
            raise
    except Exception:
        exe.unlink()
        raise


if __name__ == "__main__":
    main()
