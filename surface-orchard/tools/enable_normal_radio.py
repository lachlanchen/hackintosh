"""Explicit two-phase installation: prepare rollback first, then publish only one verified kext."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import uuid

from prepare_live_check import disk
from stage_test_efi import BUNDLE, ROOT, candidate_config, validate_pair
from undo_radio import inspect, replace_config
from verify_recovery import digest


def hashes(folder):
    return {str(p.relative_to(folder)): digest(p) for p in folder.rglob("*") if p.is_file()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["prepare", "install"])
    for key in ("media", "backup", "staged", "validator"):
        parser.add_argument(key, type=Path)
    parser.add_argument("esp")
    parser.add_argument("partuuid", type=uuid.UUID)
    a = parser.parse_args()
    media, backup, staged = (p.resolve() for p in (a.media, a.backup, a.staged))
    prop, usb = disk(a.esp), disk(media)
    if (not prop["Internal"] or prop["Content"] != "EFI" or prop.get("MountPoint")
            or uuid.UUID(prop["DiskUUID"]) != a.partuuid or usb["Internal"]
            or usb.get("BusProtocol") != "USB" or usb.get("MountPoint") != str(media)):
        raise ValueError("EFI or USB identity mismatch, or internal EFI already mounted")
    if any(ROOT / "private" not in p.parents for p in (backup, staged)):
        raise ValueError("Require private baseline and staged tree")
    kit = media / "SB2"
    if digest(kit / "verify_recovery.py") != digest(ROOT / "tools/verify_recovery.py"):
        raise ValueError("Wrong recovery USB")
    original, new = (p / "OC/config.plist" for p in (backup, staged))
    baseline = plistlib.loads(original.read_bytes())
    config = candidate_config(baseline)
    if config != plistlib.loads(new.read_bytes()):
        raise ValueError("Candidate contains untested settings")
    config["Kernel"]["Add"][-1].update(MinKernel="24.6.0", MaxKernel="24.6.0")
    new = staged.parent / "normal-radio-bounded.plist"
    bounded = plistlib.dumps(config, sort_keys=False)
    if a.mode == "prepare" and not new.exists():
        with new.open("xb") as f:
            f.write(bounded)
    if (new.read_bytes() != bounded or
            not validate_pair(a.validator.resolve(), original, new)["no_additional_validation_errors"]):
        raise ValueError("Bounded config failed validation")
    bundle = staged / "OC/Kexts" / BUNDLE
    tested = media / "EFI/OC/Kexts" / BUNDLE
    expected = hashes(bundle)
    if (not expected or hashes(tested) != expected or
            expected.get("Contents/MacOS/MarvellW8897Kext") !=
            "6b05550ea5250fec86ffb91be5968fb297426c3dcf2c7077b4628dc2d18db6d3"):
        raise ValueError("Candidate does not match the hardware-tested USB driver")
    pin = {"before": digest(original), "after": digest(new), "partuuid": str(a.partuuid),
           "loaders": {f"EFI/{name}": digest(backup / name)
                       for name in ("OC/OpenCore.efi", "BOOT/bootx64.efi")}}
    files = {"radio-rollback.json": (json.dumps(pin, indent=2) + "\n").encode(),
             "radio-before.plist": original.read_bytes(), "undo.py": (ROOT / "tools/undo_radio.py").read_bytes()}
    for name, content in files.items():
        dest = kit / name
        if a.mode == "prepare" and not dest.exists():
            with dest.open("xb") as f:
                f.write(content)
                f.flush()
                os.fsync(f.fileno())
        if dest.read_bytes() != content:
            raise ValueError("USB rollback readback mismatch")
    if a.mode == "prepare":
        print("Original plist, bootloader pins and rollback command verified on Kingston.")
        return
    if os.geteuid() != 0:
        raise ValueError("Explicit install requires administrator access")
    subprocess.run(["diskutil", "mount", a.esp], check=True)
    try:
        current = disk(a.esp)
        if not current["MountPoint"] or uuid.UUID(current["DiskUUID"]) != a.partuuid:
            raise ValueError("Mount identity changed")
        root = Path(current["MountPoint"])
        if inspect(root, kit, pin) != "restored":
            raise ValueError("Internal configuration changed since backup")
        target = root / "EFI/OC/Kexts" / BUNDLE
        tmp = target.with_name("OrchardRadio.pending")
        if target.exists() or tmp.exists():
            raise ValueError("Existing kext or interrupted install; review manually")
        shutil.copytree(bundle, tmp)
        if hashes(tmp) != expected:
            raise ValueError("Internal kext readback mismatch")
        tmp.rename(target)
        try:
            replace_config(root / "EFI/OC/config.plist", new, pin["after"])
            if inspect(root, kit, pin) != "changed" or hashes(target) != expected:
                raise ValueError("Installed files failed final readback")
        except Exception:
            replace_config(root / "EFI/OC/config.plist", original, pin["before"])
            raise
        os.sync() if hasattr(os, "sync") else subprocess.run(["/bin/sync"], check=True)
    finally:
        subprocess.run(["diskutil", "unmount", a.esp], check=True)
    print("Normal EFI: only the verified kext and one Kernel.Add entry installed.")


if __name__ == "__main__":
    main()
