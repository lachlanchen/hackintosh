"""Add the exact manual GP106 + 8897 inventory to a checked Kingston. Never select it."""
import argparse
import os
from pathlib import Path
import plistlib
import subprocess

from check_restart import BOOT_FILES
from front_frame_on_mount import volumes
from gp106_imports import verify
from normal_station import verify_kit
from review_gpu_mapper import INVENTORY_HELPER, MANUAL, ROOT
from review_radio_mapper import SURVEY_TARGET, SURVEY_TREE, SURVEY_HELPER, manifest
from stage_compute import COMPUTE, INVENTORY, INVENTORY_TREE, PHYSICAL_TREE, validate
from stage_daily import add_profile, fingerprint
from stage_front_id import Trial
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest


class Pair(Trial):
    @property
    def profile(self):
        return SURVEY_TARGET


PAIR = Pair("pair", MANUAL, "Manual GP106 inventory and 8897 host mapping", "-1")


def check(folder, files):
    if (len(files) != 385 or fingerprint(files) != SURVEY_TREE or
            folder.resolve(strict=True) != folder or inventory(folder) != files):
        raise ValueError("Not the reviewed 385-file paired inventory")


def fallback(usb):
    kit = usb/"SB2"
    if kit.resolve(strict=True) != kit or kit.stat().st_dev != usb.stat().st_dev:
        raise ValueError("Unexpected recovery root")
    verify_kit(kit)
    for name, pin in BOOT_FILES.items():
        path = usb/name
        if path.resolve(strict=True) != path or digest(path) != pin:
            raise ValueError("Unexpected recovery boot files")
    shortcut = usb/"compute.cfg"
    if shortcut.is_symlink() or shortcut.read_bytes() != COMPUTE.shortcut:
        raise ValueError("Unexpected original compute shortcut")
    folder = kit/COMPUTE.slug
    validate(folder, inventory(folder), tree=PHYSICAL_TREE)


def run(mode, gpu, radio):
    parent = ROOT/"private"
    if (mode not in ("check", "publish", "review") or os.getuid() == 0 or
            parent.resolve(strict=True) != parent or parent.stat().st_uid != os.getuid() or
            parent.stat().st_mode & 0o077 or
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() != b"24G720"):
        raise ValueError("Require the original private checkout on the recorded host")
    for tool, pin in ((gpu/"request-qualification", INVENTORY_HELPER),
                      (radio/"request-radio-map", SURVEY_HELPER)):
        if tool.resolve(strict=True) != tool or not tool.is_file() or digest(tool) != pin:
            raise ValueError("Missing or mismatched manual helper")
    base = inventory(INVENTORY)
    validate(INVENTORY, base, tree=INVENTORY_TREE)
    files, _ = manifest(base, (INVENTORY/"config.plist").read_bytes(), survey=True)
    check(PAIR.profile, files)
    verify(PAIR.profile/"Kexts"/(MANUAL+".kext"), survey=True)
    if mode == "review":
        print("Exact paired profile and helpers. No USB access.")
        return
    mounted = volumes()
    if not mounted:
        raise ValueError("Need separate verified Kingston and Ubuntu volumes")
    usb, installed = mounted
    fallback(usb)
    if mode == "publish":
        add_profile(usb, installed, PAIR, files, check)
    else:
        verify_inputs(usb, installed)
    if volumes() != mounted:
        raise ValueError("Recovery media changed")
    shortcut = usb/"pair.cfg"
    if shortcut.is_symlink() or shortcut.read_bytes() != PAIR.shortcut:
        raise ValueError("Unexpected paired shortcut")
    check(usb/"SB2"/PAIR.slug, files)
    fallback(usb)
    print("Verified pair.cfg, 385 files, original compute.cfg and rollback kit. No hardware requests.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    p.add_argument("mode", choices=("check", "publish", "review"))
    p.add_argument("gpu", type=Path)
    p.add_argument("radio", type=Path)
    args = p.parse_args()
    try:
        run(args.mode, args.gpu.absolute(), args.radio.absolute())
    except (OSError, ValueError, KeyError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        p.exit(1, "Stopped: "+str(exc)+"\n")
