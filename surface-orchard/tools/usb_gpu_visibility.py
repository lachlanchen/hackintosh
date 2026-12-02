"""Publish only the passive GPU visibility trial on the verified Kingston; never modify a default loader."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from prepare_live_check import disk
from stage_experiments import profiles
from stage_test_efi import ROOT, validate_pair
from verify_recovery import digest, verify_backup

ENTRY = b"if chainloader /SB2/gpu-visibility/OpenCore.efi; then\n  boot\nfi\n"


def inventory(root):
    result = {}
    for p in root.rglob("*"):
        if p.is_symlink():
            raise ValueError("Unexpected symlink in boot payload")
        if p.is_file():
            result[p.relative_to(root).as_posix()] = digest(p)
    return result


def verify_inputs(usb, installed):
    part = disk(usb)
    if (part.get("MountPoint") != str(usb) or part.get("Internal") is not False or
            part.get("BusProtocol") != "USB" or part.get("FilesystemType") != "msdos" or
            not part.get("Writable") or not part.get("ParentWholeDisk") or
            usb.stat().st_dev != os.stat(part["DeviceNode"]).st_rdev or
            usb.stat().st_dev == installed.stat().st_dev):
        raise ValueError("Not the mounted removable Kingston FAT volume")
    parent = disk(part["ParentWholeDisk"])
    if not parent.get("Removable") or parent.get("MediaName") != "DataTraveler 3.0":
        raise ValueError("Not the verified Kingston parent")
    kit = usb / "SB2"
    protected = [usb / name for name in ("EFI/boot/bootx64.efi", "EFI/boot/grubx64.efi",
                 "boot/grub/grub.cfg", "EFI/OC/OpenCore.efi", "EFI/OC/config.plist",
                 "SB2/trial.efi", "SB2/trial.cfg", "SB2/machine.json", "SB2/radio-before.plist",
                 "SB2/radio-rollback.json", "SB2/undo.py", "SB2/check.py", "SB2/verify_recovery.py")]
    before = {p:digest(p) for p in protected}
    for name,src in (("undo.py","undo_radio.py"), ("check.py","live_recovery_check.py"),
                     ("verify_recovery.py","verify_recovery.py")):
        if before[kit / name] != digest(ROOT / "tools" / src):
            raise ValueError("Recovery helper mismatch")
    settings = json.loads((kit / "machine.json").read_text())
    recorded = json.loads((kit / "radio-rollback.json").read_text())
    store = (installed / settings["kit"]).resolve(strict=True)
    if (installed == usb or installed not in store.parents or
            disk(installed).get("VolumeUUID","").lower() != settings["root_uuid"].lower() or
            digest(store / "manifest.json") != settings["manifest_sha256"]):
        raise ValueError("Installed recovery volume or manifest does not match")
    backup = verify_backup(store)
    original = {k.casefold():v for k,v in backup["files"].items()}
    if (not all((usb / "casper" / name).is_file() for name in ("initrd","vmlinuz")) or
            recorded["partuuid"].lower() != backup["efi_partuuid"].lower() or
            before[kit / "radio-before.plist"] != recorded["before"] or
            original["efi/oc/config.plist"] != recorded["before"] or
            digest(ROOT / "private/normal-radio-verified/normal-radio-bounded.plist") != recorded["after"] or
            any(original[k.casefold()] != v for k,v in recorded["loaders"].items())):
        raise ValueError("Recovery rollback pins do not match")
    print(f"Verified {len(original)} recovery files and the USB rollback helpers.", flush=True)
    source = ROOT / "private/experiments/gpu-visibility"
    prefix = "gpu-visibility/"
    expected = {k[len(prefix):]:v for k,v in json.loads((source.parent / "readback.json").read_text()).items()
                if k.startswith(prefix)}
    config = source / "config.plist"
    baseline = kit / "radio-before.plist"
    if (inventory(source) != expected or
            any(original.get(("efi/oc/"+k).casefold()) != v for k,v in expected.items() if k != "config.plist") or
            plistlib.loads(config.read_bytes()) != profiles(plistlib.loads(baseline.read_bytes()))["gpu-visibility"] or
            not validate_pair(ROOT / "build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",
                              baseline, config)["no_additional_validation_errors"]):
        raise ValueError("Visibility-only profile failed verification")
    return part, before, source, expected


def deploy(usb, installed):
    kit = usb / "SB2"
    final, entry = kit / "gpu-visibility", usb / "gpu.cfg"
    if final.exists() or entry.exists():
        raise FileExistsError("Existing trial or shortcut; no files overwritten")
    part, before, source, expected = verify_inputs(usb, installed)
    with tempfile.TemporaryDirectory(prefix=".gpu-stage-", dir=kit) as scratch:
        stage = Path(scratch) / "profile"
        shutil.copytree(source, stage, copy_function=shutil.copyfile)
        subprocess.run(["/bin/sync"], check=True)
        if inventory(stage) != expected:
            raise ValueError("USB payload readback failed")
        live = disk(usb)
        if (live.get("VolumeUUID") != part["VolumeUUID"] or live.get("DeviceIdentifier") != part["DeviceIdentifier"]
                or any(digest(p) != value for p,value in before.items()) or final.exists()):
            raise ValueError("Media identity or existing recovery files changed")
        stage.rename(final)
        with entry.open("xb") as f:
            f.write(ENTRY)
            f.flush()
            os.fsync(f.fileno())
        subprocess.run(["/bin/sync"], check=True)
        if entry.read_bytes() != ENTRY or inventory(final) != expected:
            raise ValueError("Final trial readback failed; do not boot it")
    print(f"Verified {len(expected)} GPU boot files and /gpu.cfg. Default boot and recovery unchanged.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("usb", type=Path)
    p.add_argument("installed_ubuntu", type=Path)
    args = p.parse_args()
    deploy(args.usb.resolve(strict=True), args.installed_ubuntu.resolve(strict=True))
