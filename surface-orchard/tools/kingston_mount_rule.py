"""Pin only the previously verified Kingston's macOS mount path; never select a boot device."""
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess
import uuid

from prepare_aperture_linux import usb_fingerprint
from prepare_live_check import disk
from stage_test_efi import ROOT

TARGET = Path("/private/var/SurfaceOrchard-Kingston")
TABLE = Path("/etc/fstab")


def rule_for(old, identifier):
    key = "UUID="+str(uuid.UUID(identifier)).upper()
    rule = f"{key} {TARGET} msdos rw,nosuid,nodev 0 0"
    found = False
    for line in old.decode().splitlines():
        fields = line.partition("#")[0].split()
        if not fields:
            continue
        if len(fields) < 4:
            raise ValueError("Cannot interpret current mount rules")
        if line == rule and not found:
            found = True
        elif (fields[0].casefold() in (key.casefold(),"label=ubuntu") or fields[1] == str(TARGET)):
            raise ValueError("Conflicting mount rule; no edit")
    if old and not old.endswith(b"\n"):
        raise ValueError("Review non-terminated fstab before appending")
    return key, rule, old if found else old+rule.encode()+b"\n"


def parsed(key):
    # Use the OS fstab parser, not just a text comparison.
    class Entry(ctypes.Structure):
        _fields_ = [(k,ctypes.c_char_p) for k in ("spec","where","kind","opts")]
    libc = ctypes.CDLL("/usr/lib/libSystem.B.dylib")
    fn = libc.getfsspec
    fn.argtypes,fn.restype = [ctypes.c_char_p],ctypes.POINTER(Entry)
    p = fn(key.encode())
    return bool(p and p.contents.where == os.fsencode(TARGET) and p.contents.kind == b"msdos"
                and p.contents.opts == b"rw,nosuid,nodev")


def install(partition, installed):
    handoff = installed/"home/lachlan/Orchard-GPU-Trial/handoff.json"
    spec = json.loads(handoff.read_bytes())
    drive,part = disk(installed),disk(partition)
    if (drive.get("Internal") is not True or drive.get("VolumeUUID","").lower() != spec["root_uuid"]
            or installed.stat().st_dev != os.stat(drive["DeviceNode"]).st_rdev or
            part.get("Internal") is not False or part.get("BusProtocol") != "USB"
            or part.get("FilesystemType") != "msdos" or part.get("Size") != spec["partition_size"]
            or part.get("VolumeUUID","").lower() == spec["root_uuid"]):
        raise ValueError("Unexpected devices")
    roots = plistlib.loads(subprocess.check_output(["ioreg","-alrn","DataTraveler 3.0"],timeout=30))
    if usb_fingerprint(roots,part["DeviceIdentifier"]) != spec["usb_fingerprint"]:
        raise ValueError("Wrong physical Kingston")
    old = TABLE.read_bytes()
    key,rule,new = rule_for(old,part["VolumeUUID"])
    if TARGET.is_symlink() or (TARGET.exists() and
            (not TARGET.is_dir() or TARGET.stat().st_uid != 0 or any(TARGET.iterdir()))):
        raise ValueError("Mount destination is not a new or empty root-owned directory")
    if not TARGET.exists():
        subprocess.run(["sudo","-n","/bin/mkdir","-m","755",TARGET],check=True)
    if old != new:
        backup = ROOT/"private"/("fstab-before-kingston-"+hashlib.sha256(old).hexdigest()[:16])
        if not backup.exists():
            with backup.open("xb") as f:
                f.write(old)
        if backup.read_bytes() != old or TABLE.read_bytes() != old:
            raise ValueError("Backup or active mount table changed")
        # vifs locks the table; ed appends a single validated line, preserving other entries.
        subprocess.run(["sudo","-n","/usr/bin/env","EDITOR=/bin/ed","/usr/sbin/vifs"],
                       input=("$a\n"+rule+"\n.\nw\nq\n").encode(),capture_output=True,check=True,timeout=15)
    if TABLE.read_bytes() != new or not parsed(key):
        raise ValueError("Mount rule did not pass readback; do not reboot")
    print("Darwin fstab parser verified one Kingston-specific mount rule; all prior rules preserved.")
    print(f"Next macOS mount: {TARGET}. Firmware boot order is unchanged.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("partition"); p.add_argument("installed_ubuntu",type=Path)
    a = p.parse_args()
    install(a.partition,a.installed_ubuntu.resolve(strict=True))
