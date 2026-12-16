"""Prepare a NEW SB2 folder on a mounted Ubuntu live USB on macOS."""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import subprocess
import uuid

from verify_recovery import digest, verify_backup


def disk(path):
    return plistlib.loads(subprocess.check_output(["diskutil", "info", "-plist", str(path)], timeout=12))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("media", type=Path)
    parser.add_argument("kit", type=Path)
    args = parser.parse_args()
    media, kit = args.media.resolve(), args.kit.resolve()
    live = disk(media)
    if (live.get("MountPoint") != str(media) or live.get("Internal") is not False
            or live.get("BusProtocol") != "USB" or not (media / "casper/vmlinuz").is_file()
            or "Ubuntu" not in (media / ".disk/info").read_text()):
        raise ValueError("Not an external Ubuntu live USB root")
    installed_mount = next(path for path in (kit, *kit.parents) if path.is_mount())
    installed = disk(installed_mount)
    if installed_mount == media or installed.get("FilesystemType") != "ufsd_ExtFS":
        raise ValueError("Expected the kit on the installed Ubuntu ext4 filesystem")
    manifest = verify_backup(kit)
    settings = {"kit": kit.relative_to(installed_mount).as_posix(),
                "root_uuid": str(uuid.UUID(installed["VolumeUUID"])),
                "manifest_sha256": digest(kit / "manifest.json")}
    dest = media / "SB2"
    dest.mkdir(exist_ok=False)
    for source, name in (("live_recovery_check.py", "check.py"), ("verify_recovery.py", "verify_recovery.py")):
        original = Path(__file__).with_name(source)
        shutil.copyfile(original, dest / name)
        if digest(original) != digest(dest / name):
            raise ValueError("USB helper readback failed")
    (dest / "machine.json").write_text(json.dumps(settings, indent=2) + "\n")
    shutil.copyfile(Path(__file__).resolve().parents[1] / "docs/LIVE-CHECK.txt", dest / "READ-ME.txt")
    if json.loads((dest / "machine.json").read_text()) != settings:
        raise ValueError("USB settings readback failed")
    print(f"Prepared {dest}; verified {len(manifest['files'])} recovery files. No boot files changed.")


if __name__ == "__main__":
    main()
