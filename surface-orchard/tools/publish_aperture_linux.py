"""Run as the logged-in user on installed Ubuntu. Publish only the opt-in SB2 GPU trial."""
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tempfile

from verify_recovery import digest, safe_file, verify_backup

BUNDLE = "Kexts/OrchardGP106Aperture.kext/Contents/"
DELTA = ("config.plist", BUNDLE+"Info.plist", BUNDLE+"MacOS/OrchardGP106Aperture")
ENTRY = b"if chainloader /SB2/gp106-aperture/OpenCore.efi; then\n  boot\nfi\n"
PROTECTED = ("EFI/boot/bootx64.efi","EFI/boot/grubx64.efi","boot/grub/grub.cfg",
             "EFI/OC/OpenCore.efi","EFI/OC/config.plist","SB2/trial.efi","SB2/trial.cfg",
             "SB2/machine.json","SB2/radio-before.plist","SB2/radio-rollback.json",
             "SB2/undo.py","SB2/check.py","SB2/verify_recovery.py","gpu.cfg","orchard.cfg")


def select(devices, spec):
    matches = []
    for parent in devices:
        if (parent.get("type") != "disk" or parent.get("tran") != "usb" or
                parent.get("rm") not in (True, 1, "1") or parent.get("ro") not in (False, 0, "0") or
                (parent.get("model") or "").strip() != "DataTraveler 3.0" or
                int(parent.get("size") or 0) != spec["disk_size"]):
            continue
        for p in parent.get("children", []):
            if (p.get("type") == "part" and p.get("fstype") == "vfat" and
                    p.get("ro") in (False, 0, "0") and int(p.get("size") or 0) == spec["partition_size"]
                    and p.get("uuid")):
                matches.append(p)
    if len(matches) != 1:
        raise ValueError("Expected one matching Kingston FAT partition; nothing selected")
    return matches[0]


def usb_fingerprint(sys_partition):
    for parent in sys_partition.resolve(strict=True).parents:
        if (parent/"idVendor").is_file() and (parent/"idProduct").is_file():
            serial = (parent/"serial").read_text().strip()
            if not serial:
                break
            return ":".join([(parent/k).read_text().strip().lower() for k in ("idVendor","idProduct")] +
                            [hashlib.sha256(serial.encode()).hexdigest()])
    raise ValueError("Cannot bind partition to a USB serial descriptor")


def inventory(tree):
    if tree.is_symlink() or not tree.is_dir():
        raise ValueError("Missing or linked boot profile")
    result = {}
    for p in tree.rglob("*"):
        if p.is_symlink():
            raise ValueError("Unexpected symlink")
        if p.is_file():
            result[p.relative_to(tree).as_posix()] = digest(p)
        elif not p.is_dir():
            raise ValueError("Unexpected file type")
    return result


def publish(root, package, spec, recheck):
    passive = root / "SB2/gpu-visibility"
    target = root / "SB2/gp106-aperture"
    entry = root / "aperture.cfg"
    expected = spec["passive"] | spec["delta"]
    def protected():
        return {k:digest(safe_file(root,k)) for k in PROTECTED}
    before = protected()
    if (set(spec["delta"]) != set(DELTA) or inventory(passive) != spec["passive"] or
            inventory(package/"delta") != spec["delta"] or
            any(before.get(k) != h for k,h in spec["pins"].items())):
        raise ValueError("Baseline, rollback pins or trial delta changed")
    recheck()
    if entry.exists() and (not target.is_dir() or entry.read_bytes() != ENTRY):
        raise ValueError("Existing shortcut conflicts; not overwriting")
    if target.exists():
        if inventory(target) != expected:
            raise ValueError("Existing trial conflicts; not overwriting")
    else:
        with tempfile.TemporaryDirectory(prefix=".aperture-",dir=target.parent) as tmp:
            new = Path(tmp)/"profile"
            shutil.copytree(passive,new,copy_function=shutil.copyfile)
            for k in DELTA:
                dest = new/k
                dest.parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(safe_file(package/"delta",k),dest)
            os.sync()
            if inventory(new) != expected or protected() != before:
                raise ValueError("Staged payload or recovery readback failed")
            recheck()
            if target.exists() or entry.exists():
                raise ValueError("Destination appeared during verification")
            new.rename(target)
    recheck()
    if not entry.exists():
        with entry.open("xb") as f:
            f.write(ENTRY)
            f.flush()
            os.fsync(f.fileno())
    os.sync()
    recheck()
    if entry.read_bytes() != ENTRY or inventory(target) != expected or protected() != before:
        raise ValueError("Final USB readback failed; do not select the new entry")
    return len(expected)


def main():
    if platform.system() != "Linux" or os.geteuid() == 0:
        raise ValueError("Run with python3, without sudo, on the installed Ubuntu")
    pkg = Path(__file__).resolve().parent
    spec = json.loads((pkg/"handoff.json").read_text())
    def cmd(*args):
        return subprocess.check_output(args,text=True,timeout=30).strip()
    if cmd("findmnt","-nro","UUID","--target","/").lower() != spec["root_uuid"]:
        raise ValueError("Not the installed Ubuntu root filesystem")
    backup = Path("/") / spec["kit"]
    if backup != Path.home()/"SurfaceBook2-Recovery-2026-11-26" or backup.resolve() != backup:
        raise ValueError("Installed recovery kit not recognized")
    if os.access(backup,os.R_OK|os.X_OK):
        if digest(safe_file(backup,"manifest.json")) != spec["manifest_sha256"]:
            raise ValueError("Recovery manifest changed")
        efi_partuuid = verify_backup(backup)["efi_partuuid"].lower()
    else:
        # Some Paragon mounts create the private backup as a different Linux UID.
        # Only the OS checksum program needs elevated read access, never this installer.
        checks = []
        for name,h in (spec["backup_files"] | {"manifest.json":spec["manifest_sha256"]}).items():
            if (not re.fullmatch("[0-9a-f]{64}",h) or
                    not (name in ("manifest.json","README.txt","verify_recovery.py") or name.startswith("EFI/")) or
                    ".." in Path(name).parts or any(c in name for c in "\r\n\\")):
                raise ValueError("Unexpected recovery filename or checksum")
            checks.append(f"{h}  {backup/name}\n")
        print("Ubuntu may ask for sudo to read the recovery backup for checksum verification.", flush=True)
        subprocess.run(["sudo","/usr/bin/sha256sum","--check","--strict","--status","-"],
                       input="".join(checks),text=True,check=True)
        efi_partuuid = spec["efi_partuuid"]
    def device():
        return select(json.loads(cmd("lsblk","-Jb","-o",
            "NAME,PATH,TYPE,TRAN,MODEL,RM,RO,FSTYPE,UUID,SIZE,MOUNTPOINTS"))["blockdevices"],spec)
    part = device()
    dev = Path(part["path"])
    sysdev = Path("/sys/class/block")/dev.name
    if not dev.is_block_device() or usb_fingerprint(sysdev) != spec["usb_fingerprint"]:
        raise ValueError("USB physical identity mismatch")
    if not any(part.get("mountpoints") or []):
        subprocess.run(["udisksctl","mount","--block-device",dev],check=True)
        part = device()
    mounts = [s for s in part.get("mountpoints", []) if s]
    if len(mounts) != 1:
        raise ValueError("USB does not have a unique mount")
    root = Path(mounts[0])
    def recheck():
        data = json.loads(cmd("findmnt","-J","-T",str(root),"-o","SOURCE,TARGET,FSTYPE,OPTIONS"))["filesystems"]
        if (len(data) != 1 or data[0]["target"] != str(root) or data[0]["fstype"] != "vfat"
                or "rw" not in data[0]["options"].split(",") or not os.path.samefile(data[0]["source"],dev)
                or usb_fingerprint(sysdev) != spec["usb_fingerprint"]
                or root.stat().st_dev != dev.stat().st_rdev or root.stat().st_dev == backup.stat().st_dev
                or not (Path("/media") in root.parents or Path("/run/media") in root.parents)):
            raise ValueError("Not the writable removable desktop mount")
    recheck()
    settings = json.loads(safe_file(root,"SB2/machine.json").read_text())
    rollback = json.loads(safe_file(root,"SB2/radio-rollback.json").read_text())
    if (any(settings[k] != spec[k] for k in ("kit","manifest_sha256")) or
            settings["root_uuid"].lower() != spec["root_uuid"] or
            rollback["partuuid"].lower() != efi_partuuid or
            rollback["before"] != spec["pins"]["SB2/radio-before.plist"] or rollback["after"] != spec["normal"]):
        raise ValueError("Recovery configuration mismatch")
    # Holding this working directory prevents an ordinary unmount while copying.
    os.chdir(root)
    print(f"PASS: {publish(root,pkg,spec,recheck)} USB files and /aperture.cfg verified. No reboot requested.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as exc:
        sys.exit(f"STOP: {exc}")
