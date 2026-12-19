"""Restore the original input selection without rolling back the daily station or video."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile

import undo_station as station
from verify_recovery import digest, find_efi

BACKUP = "before-typing.plist"
ACTIVE = "be8b0dd90e843076e7cecd7284d1c326b79704ed3af9c477a3c49205a878e9e1"
FIXED = "1546f894c9241a5e60d0dd956e6e17bab9bc4270596f98700dc49dcef873b881"
ADDED = ("kexts/bigsurfacehiddriver.kext/", "kexts/orchardstockhid.kext/")


def recovery(kit):
    station.check_files(kit, {BACKUP: station.AFTER})
    return station.recovery(kit)


def state(root, kit):
    pin = recovery(kit)
    station.check_files(root, {key: pin["loaders"][key] for key in
                               ("EFI/BOOT/bootx64.efi", "EFI/OC/OpenCore.efi")})
    oc = root/"EFI/OC"
    # Linux vfat may display short names with different case. Neither
    # additional bundle is needed to recover the original input selection.
    original = {}
    for path in oc.rglob("*"):
        name = path.relative_to(oc).as_posix().casefold()
        if path.is_symlink() or name in original:
            raise ValueError("Redirected or ambiguous boot file")
        if path.is_file() and name != "config.plist" and not name.startswith(ADDED):
            original[name] = digest(path)
    encoded = json.dumps(original, sort_keys=True, separators=(",", ":")).encode()
    if len(original) != 400 or sha256(encoded).hexdigest() != FIXED:
        raise ValueError("Daily fallback files changed")
    cfg = oc/"config.plist"
    if not cfg.exists():
        return "missing"
    current = digest(cfg)
    if current == station.AFTER:
        return "stock"
    if current == ACTIVE:
        return "guarded"
    raise ValueError("Unrecognized internal configuration")


def restore(root, kit, replace):
    if state(root, kit) != "stock":
        replace(root/"EFI/OC/config.plist", kit/BACKUP, station.AFTER)
    if state(root, kit) != "stock":
        raise ValueError("Input recovery failed readback")


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--restore", action="store_true")
    args = parser.parse_args()
    kit = Path(__file__).resolve().parent
    if (platform.system() != "Linux" or os.geteuid() != 0 or kit != Path("/cdrom/SB2")
            or not Path("/sys/firmware/efi").is_dir()):
        raise ValueError("Use sudo python3 -B /cdrom/SB2/undo_typing.py from Try Ubuntu")
    pin = recovery(kit)
    from undo import replace_config
    devices = json.loads(subprocess.check_output(["lsblk", "-Jpo", "PATH,PARTUUID,PARTTYPE,FSTYPE"]))
    dev = find_efi(devices["blockdevices"], pin["partuuid"])
    if not Path(dev).is_block_device() or subprocess.run(
            ["findmnt", "-rn", "-S", dev], stdout=subprocess.DEVNULL).returncode != 1:
        raise ValueError("The recorded EFI must be unmounted")
    root = Path(tempfile.mkdtemp(dir="/run", prefix="sb2-undo-typing-"))
    mounted = False
    try:
        subprocess.run(["mount", "-t", "vfat", "-o", "ro,nodev,nosuid,noexec", dev, root], check=True)
        mounted = True
        before = state(root, kit)
        print("Internal input selection:", before)
        if args.restore and before != "stock":
            subprocess.run(["mount", "-o", "remount,rw,nodev,nosuid,noexec", dev, root], check=True)
            if state(root, kit) != before:
                raise ValueError("Configuration changed during remount")
            restore(root, kit, replace_config)
            os.sync()
            print("Stock input restored. Daily Wi-Fi and camera configuration retained.")
    finally:
        if mounted:
            subprocess.run(["umount", root], check=True)
        root.rmdir()


if __name__ == "__main__":
    main()
