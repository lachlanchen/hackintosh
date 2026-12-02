"""Surface-specific normal camera configuration and rollback from the Kingston live USB."""
import hashlib
import json
import os
from pathlib import Path
import platform
import plistlib
import subprocess
import tempfile

from verify_recovery import digest, find_efi

NORMAL = "2f2d331d3d856119400226f7251c9aa1ed85ddafde25baab1920a4e937fddf37"
CIO2 = "PciRoot(0x0)/Pci(0x14,0x3)"
BUNDLE = "OrchardFrontVideo.kext"


def candidate(original):
    if hashlib.sha256(original).hexdigest() != NORMAL:
        raise ValueError("Unrecognized normal boot configuration")
    cfg = plistlib.loads(original)
    cfg["DeviceProperties"]["Add"][CIO2] = {"orchard,front-scene-trial": b"\x01"}
    cfg["Kernel"]["Add"].append(dict(Arch="x86_64", BundlePath=BUNDLE, Enabled=True,
        Comment="Front OV5693 scene only via approved CMIO extension",
        ExecutablePath="Contents/MacOS/OrchardFrontVideo", MinKernel="24.6.0",
        MaxKernel="24.6.0", PlistPath="Contents/Info.plist"))
    return plistlib.dumps(cfg, sort_keys=False)


def state(root, rescue, pin):
    for path in ("EFI/OC/OpenCore.efi", "EFI/BOOT/bootx64.efi"):
        if digest(root/path) != pin["loaders"][path]:
            raise ValueError("Unexpected internal EFI loader")
    before = (rescue/"config.plist").read_bytes()
    after = candidate(before)
    if pin["after"] != NORMAL:
        raise ValueError("Unrecognized recovery kit")
    cfg = root/"EFI/OC/config.plist"
    if not cfg.exists(): return "missing"
    live = cfg.read_bytes()
    if live == before: return "normal"
    if live == after: return "camera"
    raise ValueError("Unknown internal config; refusing to overwrite")


def restore():
    kit = Path(__file__).resolve().parent
    if (platform.system() != "Linux" or os.geteuid() != 0 or kit != Path("/cdrom/SB2")
            or not Path("/sys/firmware/efi").is_dir()):
        raise ValueError("Use sudo python3 /cdrom/SB2/undo_front.py from Try Ubuntu")
    from undo import replace_config  # Original, pinned Kingston recovery helper.
    pin = json.loads((kit/"radio-rollback.json").read_bytes())
    rescue = kit/"normal-rescue"
    devices = json.loads(subprocess.check_output(["lsblk","-Jpo","PATH,PARTUUID,PARTTYPE,FSTYPE"]))
    dev = find_efi(devices["blockdevices"],pin["partuuid"])
    if not Path(dev).is_block_device() or subprocess.run(["findmnt","-rn","-S",dev],
            stdout=subprocess.DEVNULL).returncode != 1:
        raise ValueError("Recorded EFI not a free block device")
    root = Path(tempfile.mkdtemp(dir="/run", prefix="sb2-camera-undo-"))
    mounted = False
    try:
        subprocess.run(["mount","-t","vfat","-o","ro,nodev,nosuid,noexec",dev,root],check=True)
        mounted = True
        if state(root,rescue,pin) != "normal":
            subprocess.run(["mount","-o","remount,rw,nodev,nosuid,noexec",dev,root],check=True)
            if state(root,rescue,pin) != "normal":
                replace_config(root/"EFI/OC/config.plist",rescue/"config.plist",NORMAL)
                os.sync()
        if state(root,rescue,pin) != "normal": raise ValueError("Rollback readback failed")
    finally:
        if mounted: subprocess.run(["umount",root],check=True)
        root.rmdir()
    print("Original normal radio/display configuration restored. Camera kext is not referenced.")


if __name__ == "__main__":
    restore()
