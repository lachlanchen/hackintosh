"""Identify both recovery devices without trusting a case-insensitive mount name."""
import os
from pathlib import Path
import plistlib
import re
import subprocess

from fusion_state import require
from prepare_live_check import disk

USB_BYTES = 62007541760
ROOT_BYTES = 184318689280


def candidates(rows):
    # An ExtFS volume can appear twice in the provider tree. Deduplicate
    # only the same BSD node; never choose the first disk of a given size.
    def find(size, pattern, label):
        names = {r["BSD Name"] for r in rows if isinstance(r, dict) and r.get("Leaf") is True
                 and r.get("Size") == size and isinstance(r.get("BSD Name"), str)
                 and re.fullmatch(pattern, r["BSD Name"])}
        require(len(names) == 1, f"Missing or ambiguous {label}. No mount operation.")
        return names.pop()

    return find(USB_BYTES, r"disk[0-9]+s1", "Kingston"), find(ROOT_BYTES, r"disk[0-9]+", "installed Ubuntu")


def devices(rows):
    usb, root = candidates(rows)
    stick, installed = disk(usb), disk(root)
    parent = disk(usb[:-2])
    require(parent.get("MediaName") == "DataTraveler 3.0" and parent.get("Size") == 62008590336
            and parent.get("Internal") is False and parent.get("Removable") is True
            and stick.get("ParentWholeDisk") == usb[:-2] and stick.get("Internal") is False
            and stick.get("BusProtocol") == "USB" and stick.get("FilesystemType") == "msdos"
            and stick.get("Size") == USB_BYTES, "Kingston hardware or partition does not match")
    require(installed.get("MediaName") == "Samsung SSD 970 EVO Plus 2TB" and installed.get("Internal") is True
            and installed.get("BusProtocol") == "PCI-Express" and installed.get("FilesystemType") == "ufsd_ExtFS"
            and installed.get("Size") == ROOT_BYTES, "Internal Ubuntu device does not match")
    for name, info in ((usb, stick), (root, installed)):
        uuid, label = info.get("VolumeUUID"), info.get("VolumeName")
        require(info.get("DeviceNode") == "/dev/" + name and isinstance(uuid, str) and uuid.strip()
                and isinstance(label, str) and label.casefold() == "ubuntu", "Unexpected recovery node or label")
    require(stick["VolumeUUID"].casefold() != installed["VolumeUUID"].casefold(), "Duplicate volume ID")
    return stick, installed


def status(info):
    path = Path(info.get("MountPoint") or "/")
    if path == Path("/"):
        return "not mounted"
    if (path.parent != Path("/Volumes") or path.is_symlink() or not path.is_mount()
            or path.stat().st_dev != os.stat(info["DeviceNode"]).st_rdev):
        return "hidden or mismatched mount"
    return "read-only" if os.statvfs(path).f_flag & os.ST_RDONLY else "writable"


def registry():
    return plistlib.loads(subprocess.check_output(
        ["/usr/sbin/ioreg", "-a", "-r", "-c", "IOMedia", "-d", "1"], timeout=12))


def scan():
    rows = registry()
    return rows, devices(rows)


def check():
    from stage_lease_all import base, old, verify_inputs
    _, info = scan()
    states = tuple(status(item) for item in info)
    for label, item, state in zip(("Kingston", "Internal Ubuntu"), info, states):
        print(f"{label} ({item['DeviceNode']}): {state}.")
    if states != ("writable", "read-only"):
        print("Need separate mounts with the internal copy read-only. No recovery verification or writes.")
        return 77
    mounts = tuple(Path(item["MountPoint"]) for item in info)
    require(old.detected_paths() == mounts, "Recovery paths do not match the two devices")
    original = base.mounted_identity(mounts)
    require(tuple(uid for _, uid in original) == tuple(item["VolumeUUID"] for item in info),
            "Recovery identity changed")
    verify_inputs(*mounts)
    require(base.mounted_identity(mounts) == original, "Recovery devices changed during verification")
    print("Recovery files verified. No boot selection or mount changes.")
    return 0
