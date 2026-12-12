"""Upgrade only the previously installed front executable after a successful USB trial."""
import argparse
import json
from pathlib import Path
import subprocess

from front_camera_identity import IDENTIFIER, verify, verify_release
from normal_front import EXT, mounted
from orchard_postboot import SCENE_ATTACHED, report
from prepare_live_check import disk
from stage_front_id import ROOT, SCENE
from undo_front import BUNDLE, state
from update_front_scene import (EXE, KEY, ORIGINAL, PREFIX, REAR, SETTLED, VIDEO, LIVE, NATIVE, checked_state,
                                replace, signature)
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest


def confirmed(result):
    camera = result.get("front_camera_trial", {})
    return (isinstance(camera,dict) and result.get("macos_build") == "24G720"
            and result.get("legacy_camera_kext_loaded") is False
            and camera.get("front_scene") == SCENE_ATTACHED
            and camera.get("scene_build") == "warmup, fourth complete frame"
            and camera.get("driver_status") == "complete scene")


def normal_build(root, base):
    bundle = root/PREFIX
    expected = {name[len(PREFIX):]:h for name,h in base.items() if name.startswith(PREFIX)}
    if expected.get(EXE) != ORIGINAL or len(expected) != 3:
        raise ValueError("Unexpected original camera bundle")
    current = inventory(bundle)
    for pin in (ORIGINAL, SETTLED):
        if current == {**expected, EXE:pin}:
            return pin
    raise ValueError("Unknown normal driver or diagnostic build; no upgrade")


def run(action, esp, usb, installed):
    write = action != "check"
    if subprocess.check_output(["sw_vers","-buildVersion"], text=True).strip() != "24G720":
        raise ValueError("Unqualified system build")
    part, protected, _, _ = verify_inputs(usb, installed)
    d = disk(esp)
    kit, root = usb/"SB2", esp/"EFI/OC"
    pin = json.loads((kit/"radio-rollback.json").read_bytes())
    if (d.get("Content") != "EFI" or d.get("DiskUUID","").lower() != pin["partuuid"].lower()
            or d.get("WritableVolume") is not write):
        raise ValueError("Require recorded internal ESP, read-only for check")
    base = inventory(SCENE.profile)
    cfg = digest(root/"config.plist")
    def media():
        mounted(esp, d, True)
        mounted(usb, part, False)
        if (any(digest(p) != v for p,v in protected.items()) or digest(root/"config.plist") != cfg
                or state(esp, kit/"normal-rescue", pin) != "camera"):
            raise ValueError("Recovery media or boot configuration changed")
    media()
    if checked_state(usb, base) not in (SETTLED, REAR, VIDEO, LIVE, NATIVE):
        raise ValueError("Missing independent warmup profile")
    if any(digest(root/name) != h for name,h in base.items()
           if name != "config.plist" and not name.startswith(PREFIX)):
        raise ValueError("Normal boot dependencies changed")
    before = normal_build(root, base)
    signature(root/PREFIX)
    signature(SCENE.profile/PREFIX)
    if action == "check":
        print("Verified internal front camera:", "warmup" if before == SETTLED else "original")
        return
    after = SETTLED if action == "install" else ORIGINAL
    if before == after:
        print("Already at requested version")
        return
    sources = {SETTLED:ROOT/"build/front-warmup"/BUNDLE, ORIGINAL:SCENE.profile/PREFIX}
    for version, bundle in sources.items():
        if inventory(bundle) != {**inventory(SCENE.profile/PREFIX),EXE:version}:
            raise ValueError("Unrecognized source bundle")
        signature(bundle)
    if action == "install":
        if not confirmed(report()):
            raise ValueError("Need a completed front exposure on the approved warmup boot")
        team = verify(EXT)
        verify_release(EXT, team)
        lines = subprocess.check_output(["systemextensionsctl","list"],text=True).splitlines()
        if not any(l.split()[:4]==["*","*",team,IDENTIFIER] and l.endswith("[activated enabled]") for l in lines):
            raise ValueError("Camera extension is not active")
    media()
    if normal_build(root,base) != before or checked_state(usb,base) not in (SETTLED, REAR, VIDEO, LIVE, NATIVE):
        raise ValueError("Driver or recovery changed before replacement")
    try:
        replace(root, sources[after]/EXE, before, after, media)
        if normal_build(root,base) != after:
            raise ValueError("Normal boot readback failed")
        signature(root/PREFIX)
    except Exception:
        media()
        if digest(root/KEY) == after:
            replace(root, sources[before]/EXE, after, before, media)
        raise
    print("Verified front executable replacement; config and recovery unchanged. No restart.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("check","install","rollback"))
    for name in ("esp","kingston","installed_ubuntu"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    run(args.action, *(p.resolve(strict=True) for p in (args.esp,args.kingston,args.installed_ubuntu)))
