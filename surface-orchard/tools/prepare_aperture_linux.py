"""Stage a private, three-file GPU delta on installed Ubuntu. The Kingston is only read."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile

from gp106_aperture import configuration, metadata, NEW
from prepare_live_check import disk
from publish_aperture_linux import DELTA, inventory
from stage_test_efi import ROOT
from usb_gpu_visibility import ENTRY
from usb_orchard_suite import menu
from verify_recovery import digest, safe_file, verify_backup


def usb_fingerprint(roots, bsd):
    def walk(n):
        yield n
        for c in n.get("IORegistryEntryChildren",[]):
            yield from walk(c)
    found = {n["IORegistryEntryID"]:n for r in roots for n in walk(r) if
             n.get("IOObjectClass") == "IOUSBHostDevice" and n.get("USB Product Name") == "DataTraveler 3.0" and n.get("idVendor") == 0x0951
             and type(n.get("idProduct")) is int and isinstance(n.get("USB Serial Number"),str)
             and any(m.get("IOObjectClass")=="IOMedia" and m.get("BSD Name")==bsd for m in walk(n))}
    if len(found) != 1:
        raise ValueError("Cannot bind one Kingston USB descriptor to this media")
    n, = found.values()
    serial = n["USB Serial Number"].strip()
    if not serial:
        raise ValueError("Missing USB identity")
    return f'{n["idVendor"]:04x}:{n["idProduct"]:04x}:'+hashlib.sha256(serial.encode()).hexdigest()


def prepare(installed, node, reviewed):
    drive = disk(installed)
    if (drive.get("Internal") is not True or drive.get("FilesystemType") != "ufsd_ExtFS" or
            installed.stat().st_dev != os.stat(drive["DeviceNode"]).st_rdev):
        raise ValueError("Not the mounted internal Ubuntu filesystem")
    part = disk(node)
    if (not re.fullmatch(r"/dev/disk\d+s1",node) or part["DeviceNode"] != node or
            part.get("BusProtocol") != "USB" or part.get("Internal") is not False or
            part.get("Content") != "Windows_FAT_32" or part.get("DeviceBlockSize") != 512):
        raise ValueError("Not a removable MBR FAT32 first partition")
    parent = disk(part["ParentWholeDisk"])
    if not parent.get("Removable") or parent.get("MediaName") != "DataTraveler 3.0":
        raise ValueError("Wrong USB media")
    records = plistlib.loads(subprocess.check_output(["/usr/sbin/ioreg","-alrn","DataTraveler 3.0"],timeout=30))
    fingerprint = usb_fingerprint(records,part["DeviceIdentifier"])
    relative = "home/lachlan/SurfaceBook2-Recovery-2026-11-26"
    backup = installed / relative
    old = verify_backup(backup)
    base = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
    normal = ROOT/"private/normal-radio-verified/normal-radio-bounded.plist"
    if old["files"].get("EFI/OC/config.plist") != digest(base):
        raise ValueError("Original OpenCore configuration not verified")
    passive_root = ROOT/"private/experiments/gpu-visibility"
    passive = {k.split("/",1)[1]:v for k,v in json.loads((passive_root.parent/"readback.json").read_bytes()).items()
               if k.startswith("gpu-visibility/")}
    trial = ROOT/"private/gp106-aperture"
    if (reviewed.name != NEW+".kext" or reviewed.parent.parent != ROOT/"build" or
            inventory(passive_root) != passive or plistlib.loads((trial/"config.plist").read_bytes()) !=
            configuration(plistlib.loads(base.read_bytes())) or
            plistlib.loads((reviewed/"Contents/Info.plist").read_bytes()) != metadata()):
        raise ValueError("Unverified trial inputs")
    delta = {k:digest(safe_file(trial,k)) for k in DELTA}
    if (inventory(trial) != passive | delta or any(delta[k] != digest(reviewed/k.split(".kext/",1)[1])
                                                   for k in DELTA[1:])):
        raise ValueError("Unexpected changes beyond the reviewed aperture probe")
    pins = {"SB2/radio-before.plist":digest(base), "gpu.cfg":hashlib.sha256(ENTRY).hexdigest(),
            "orchard.cfg":hashlib.sha256(menu()).hexdigest()}
    for k,v in (("undo.py","undo_radio.py"),("check.py","live_recovery_check.py"),("verify_recovery.py","verify_recovery.py")):
        pins["SB2/"+k] = digest(ROOT/"tools"/v)
    spec = dict(format=1, root_uuid=drive["VolumeUUID"].lower(), kit=relative, disk_size=parent["Size"],
                partition_size=part["Size"],usb_fingerprint=fingerprint,pins=pins,
                manifest_sha256=digest(backup/"manifest.json"), normal=digest(normal), passive=passive,delta=delta,
                backup_files=old["files"],efi_partuuid=old["efi_partuuid"].lower())
    home = backup.parent
    destination = home/"Orchard-GPU-Trial"
    if home.resolve() != home or home.stat().st_mode & 0o007 or os.path.lexists(destination):
        raise ValueError("Require a new handoff under the real installed Ubuntu home")
    with tempfile.TemporaryDirectory(dir=home) as tmp:
        package = Path(tmp)/"kit"
        # The enclosing Ubuntu home is private. Paragon may assign a different Linux UID.
        package.mkdir(mode=0o755)
        for k in DELTA:
            out = package/"delta"/k
            out.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(trial/k,out)
        for k in ("publish_aperture_linux.py","verify_recovery.py"):
            shutil.copyfile(ROOT/"tools"/k,package/k)
        manifest = package/"handoff.json"
        manifest.write_text(json.dumps(spec,sort_keys=True))
        expected = {"delta/"+k:v for k,v in delta.items()}
        expected["handoff.json"] = digest(manifest)
        expected.update({k:digest(ROOT/"tools"/k) for k in ("publish_aperture_linux.py","verify_recovery.py")})
        for path in (package,*package.rglob("*")):
            path.chmod(0o755 if path.is_dir() else 0o644)
        if (inventory(package) != expected or json.loads(manifest.read_bytes()) != spec or
                os.stat(drive["DeviceNode"]).st_rdev != home.stat().st_dev or os.path.lexists(destination)):
            raise ValueError("Handoff changed during staging")
        package.rename(destination)
        subprocess.run(["/bin/sync"],check=True)
        if inventory(destination) != expected:
            raise ValueError("Installed Ubuntu handoff readback failed")
    print(f"Verified {len(old['files'])} backup files, {len(passive)} passive profile files and {len(delta)} changed files.")
    print("On installed Ubuntu: python3 ~/Orchard-GPU-Trial/publish_aperture_linux.py")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("installed",type=Path); p.add_argument("usb_partition"); p.add_argument("reviewed",type=Path)
    a = p.parse_args()
    prepare(a.installed.resolve(strict=True),a.usb_partition,a.reviewed.resolve(strict=True))
