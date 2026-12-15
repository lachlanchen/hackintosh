"""Rehearse one normal-profile change and both rollback paths without mounting any volume."""
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import tempfile

from check_restart import check_picker
from stage_daily import VIDEO_TREE, fingerprint
from stage_front_id import BASE, DUAL, DUAL_SHA, ROOT
from stage_test_efi import normalized_validation, validate_pair
from undo_front import BUNDLE, NORMAL, candidate, state
from update_front_scene import EXE, KEY, LIVE, PREFIX, signature, swap_executable
from usb_gpu_visibility import inventory
from verify_recovery import digest

LIVE_BUNDLE = ROOT/"build/front-verified-live"/BUNDLE
VALIDATOR = ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate"
VALIDATOR_SHA = "bb2be1660a286e23262c7b0bd3b517b305cdf7133715db60f47516d2c62bca43"
FINDINGS = "53b24711a74d6d666a236e6ec5c9bcd9ae7453357ed6c77662596b2d80b7f931"
LOADERS = {
    "EFI/BOOT/bootx64.efi": "dae2434df445348d441237591b779e703df9af88fe63387074a61c0280f39224",
    "EFI/OC/OpenCore.efi": "8a6f819f2e9bcbe5b2619bc094e1431c540a210e23b7315a08e654b44f287797",
}
FRONT = "972adb8aff175b6edf5b319f30fdd8a4e8a15c7e681b9b63c43fbdd47c9b7758"
COLOR = "a8d7ba97df5479dce6e7c9f42f1e90b0a6f90d6726aacfb611d1ff206c946f56"


def compare_policy(normal, usb):
    """USB intentionally cannot appoint itself as the normal boot."""
    check_picker(normal)
    check_picker(usb)
    expected = plistlib.loads(plistlib.dumps(normal))
    misc = expected["Misc"]
    if (misc["Boot"].get("LauncherOption") != "Full" or
            misc["Security"].get("AllowSetDefault") is not True):
        raise ValueError("Unrecognized normal launcher policy")
    misc["Boot"]["LauncherOption"] = "Disabled"
    misc["Security"]["AllowSetDefault"] = False
    if plistlib.dumps(expected) != plistlib.dumps(usb):
        raise ValueError("Unexpected difference beyond the two USB picker settings")


def checked_source(path, pin):
    if path.resolve(strict=True) != path or not path.is_file() or digest(path) != pin:
        raise ValueError("Missing or changed local input: " + path.name)
    return path


def check_tree(profile, expected, fingerprint_pin):
    actual = inventory(profile)
    if actual != expected or fingerprint(actual) != fingerprint_pin:
        raise ValueError("Unexpected normal-profile inventory")
    signature(profile/PREFIX)


def private_folder():
    private = ROOT/"private"
    if (not os.getuid() or private.resolve(strict=True) != private or
            private.stat().st_uid != os.getuid() or private.stat().st_mode & 0o077 or
            private.stat().st_dev != ROOT.stat().st_dev):
        raise ValueError("Use this Surface's private desktop checkout without sudo")
    return private


def checked_workspace():
    private = private_folder()
    if DUAL.profile.resolve(strict=True) != DUAL.profile:
        raise ValueError("Expected the original dual-camera profile")
    return private


def review(*, with_station=False):
    private = checked_workspace()
    usb = inventory(DUAL.profile)
    if len(usb) != 385 or fingerprint(usb) != VIDEO_TREE or usb.get(KEY) != DUAL_SHA:
        raise ValueError("Expected the original dual-camera profile without IR or native radio")
    original = checked_source(BASE/"normal-radio-bounded.plist", NORMAL)
    normal = candidate(original.read_bytes())
    compare_policy(plistlib.loads(normal), plistlib.loads((DUAL.profile/"config.plist").read_bytes()))
    dual = usb | {"config.plist": sha256(normal).hexdigest()}
    front = dual | {KEY: LIVE}
    if fingerprint(front) != FRONT or fingerprint(dual) != COLOR:
        raise ValueError("Unexpected reconstructed normal configurations")
    checked_source(VALIDATOR, VALIDATOR_SHA)
    checked_source(LIVE_BUNDLE/EXE, LIVE)
    signature(LIVE_BUNDLE)
    signature(DUAL.profile/PREFIX)
    pin = {"loaders": LOADERS, "after": NORMAL}
    with tempfile.TemporaryDirectory(dir=private, prefix="review-video-") as folder:
        root = Path(folder)
        profile, rescue = root/"EFI/OC", root/"rescue"
        for name, sha in front.items():
            target = profile/name
            target.parent.mkdir(exist_ok=True, parents=True)
            if name == "config.plist":
                target.write_bytes(normal)
                continue
            source = LIVE_BUNDLE/name[len(PREFIX):] if name.startswith(PREFIX) else BASE/"EFI/OC"/name
            shutil.copyfile(checked_source(source, sha), target)
        for name, sha in LOADERS.items():
            target = root/name
            if not target.exists():
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(checked_source(BASE/name, sha), target)
        rescue.mkdir()
        shutil.copyfile(original, rescue/"config.plist")

        def unchanged():
            if state(root, rescue, pin) != "camera":
                raise ValueError("Camera recovery no longer recognizes the reconstructed profile")

        def rehearse(source, before, after, expected, tree):
            swap_executable(profile, source, before, after, unchanged)
            unchanged()
            check_tree(profile, expected, tree)

        unchanged()
        check_tree(profile, front, FRONT)
        result = validate_pair(VALIDATOR, original, profile/"config.plist")
        report = normalized_validation(result["baseline"]["output"], original)
        if (not result["no_additional_validation_errors"] or result["baseline"]["exit_code"] != 1 or
                sha256(report.encode()).hexdigest() != FINDINGS):
            raise ValueError("Unexpected OpenCore validator change")
        rehearse(DUAL.profile/KEY, LIVE, DUAL_SHA, dual, COLOR)
        # Simulate the recovery helper's config-only rollback on the dual
        # image. The driver files remain present but no longer referenced.
        config = profile/"config.plist"
        shutil.copyfile(rescue/"config.plist", config)
        if (state(root, rescue, pin) != "normal" or
                inventory(profile) != dual | {"config.plist": NORMAL}):
            raise ValueError("Camera-disabled fallback failed")
        config.write_bytes(normal)
        unchanged()
        rehearse(LIVE_BUNDLE/EXE, DUAL_SHA, LIVE, front, FRONT)
        if with_station:
            from review_normal_native import exercise
            exercise(root, front, normal, unchanged)
            unchanged()
            check_tree(profile, front, FRONT)
    print("Private rehearsal: 385 files; the dual-camera executable was the only change.")
    print("Restored the exact front-only tree and recognized the camera-disabled fallback.")
    print("OpenCore 1.0.6: the three recorded validator findings are unchanged.")
    print("Offline copies only. No boot volume, running driver or hardware test involved.")
