"""On the recorded Ubuntu live stick, restore the exact previous normal config."""
import argparse
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile

from verify_recovery import digest, find_efi

BEFORE = "a926f0b9bb7faef8789811d2f67720a5a01328739a3076124a660207d502c40d"
AFTER = "a6c1496d28edad203e16a87ca59389e7fc1eb859a731051f9e499a5d3dba419b"
BACKUP = "before-station.plist"
KIT = {
    BACKUP: BEFORE,
    "radio-rollback.json": "91bcb48b8c770d9749767c762e54aa97f17e754ac8900701710c6c954f486e68",
    "undo.py": "fb2f21b0cdc67af61dca00d2a8b5ec94e08cff20c7be5eeee30ebabea7ad85d8",
    "verify_recovery.py": "1bc5f943da1fe91c63dc3a074091cc1f8a4dee15c5cc3e362f93d0d8f25f7719",
}
CAM = "EFI/OC/Kexts/OrchardFrontVideo.kext/Contents/"
WLAN = "EFI/OC/Kexts/MarvellW8897Kext.kext/Contents/"
FALLBACK = {
    CAM+"Info.plist": "a0392ffa9d1bd057616d01d4dd8da153b5d714672ee6e54733ec4d1032d025b5",
    CAM+"_CodeSignature/CodeResources": "6686de10a28a2fe11b36cbb86dcbacc827cfc4ea116b4dabf1845e5aee629e9b",
    CAM+"MacOS/OrchardFrontVideo": "eeb3b0197556db9a44a1d04a679cb52441443da2b54dbac1dd24d0af8bba7149",
    WLAN+"Info.plist": "18d85effe00a27e1291664e8d5881f72a673cff1dd6a70db31105fc7c2f7a2e4",
    WLAN+"MacOS/MarvellW8897Kext": "6b05550ea5250fec86ffb91be5968fb297426c3dcf2c7077b4628dc2d18db6d3",
}


def check_files(folder, files):
    for name, pin in files.items():
        path = folder/name
        if path.resolve(strict=True) != path or not path.is_file() or digest(path) != pin:
            raise ValueError("Unrecognized recovery input: " + path.name)


def recovery(kit):
    check_files(kit, KIT)
    return json.loads((kit/"radio-rollback.json").read_bytes())


def state(root, kit):
    pin = recovery(kit)
    check_files(root, {name: pin["loaders"][name]
                       for name in ("EFI/OC/OpenCore.efi", "EFI/BOOT/bootx64.efi")})
    check_files(root, FALLBACK)
    cfg = root/"EFI/OC/config.plist"
    if cfg.resolve(strict=False) != cfg:
        raise ValueError("Refusing a redirected configuration")
    if not cfg.exists():
        return "missing"
    if cfg.is_file():
        value = digest(cfg)
        if value == BEFORE:
            return "previous"
        if value == AFTER:
            return "station"
    raise ValueError("Unknown internal configuration; refusing to overwrite")


def restore(root, kit, replace):
    if state(root, kit) != "previous":
        replace(root/"EFI/OC/config.plist", kit/BACKUP, BEFORE)
    if state(root, kit) != "previous":
        raise ValueError("Configuration recovery readback failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--restore", action="store_true", help="restore the recorded fallback on this Surface")
    args = parser.parse_args()
    kit = Path(__file__).resolve().parent
    if (platform.system() != "Linux" or os.geteuid() != 0 or kit != Path("/cdrom/SB2")
            or not Path("/sys/firmware/efi").is_dir()):
        raise ValueError("Use sudo python3 -B /cdrom/SB2/undo_station.py from Try Ubuntu")
    pin = recovery(kit)
    from undo import replace_config
    devices = json.loads(subprocess.check_output(["lsblk", "-Jpo", "PATH,PARTUUID,PARTTYPE,FSTYPE"]))
    dev = find_efi(devices["blockdevices"], pin["partuuid"])
    if not Path(dev).is_block_device() or subprocess.run(
            ["findmnt", "-rn", "-S", dev], stdout=subprocess.DEVNULL).returncode != 1:
        raise ValueError("Recorded EFI is not a free block device")
    root = Path(tempfile.mkdtemp(dir="/run", prefix="sb2-undo-station-"))
    mounted = False
    try:
        subprocess.run(["mount", "-t", "vfat", "-o", "ro,nodev,nosuid,noexec", dev, root], check=True)
        mounted = True
        before = state(root, kit)
        print("Internal configuration:", before)
        if args.restore and before != "previous":
            subprocess.run(["mount", "-o", "remount,rw,nodev,nosuid,noexec", dev, root], check=True)
            if state(root, kit) != before:
                raise ValueError("Configuration changed during remount")
            restore(root, kit, replace_config)
            os.sync()
            print("Previous front camera and radio configuration restored.")
    finally:
        if mounted:
            subprocess.run(["umount", root], check=True)
        root.rmdir()


if __name__ == "__main__":
    main()
