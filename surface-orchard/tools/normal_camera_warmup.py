"""Upgrade only the previously installed front executable after a successful USB trial."""
import argparse
import json
from pathlib import Path
import plistlib
import stat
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

FIELD_LABEL = "art.lazying.surface-orchard.camera-field"
FIELD_DIR = Path("/Library/Application Support/SurfaceOrchard/Camera")
FIELD_JOB = Path("/Library/LaunchDaemons")/(FIELD_LABEL+".plist")
FIELD_HASH = "9583cd69a5c97ae10051d35833e6d8cc5c9a4cb7bee839022cd00e7c73b06a42"


def verify_field_setup():
    """Check the one-shot that selects the **tested** mode of the precise live driver."""
    expected = {
        FIELD_JOB: digest(ROOT/"camera"/FIELD_JOB.name),
        FIELD_DIR/"start-standard.sh": digest(ROOT/"camera/start-standard.sh"),
        FIELD_DIR/"front-field": FIELD_HASH,
    }
    for path, pin in expected.items():
        for item in (path, *path.parents):
            s = item.lstat()
            # The stock Application Support parent is root:admin, mode 0755.
            if s.st_uid != 0 or (item==path and s.st_gid!=0) or s.st_mode & 0o6022 or item.is_symlink():
                raise ValueError("Unsafe camera startup path: " + str(item))
        if not stat.S_ISREG(path.lstat().st_mode) or digest(path) != pin:
            raise ValueError("Unrecognized camera startup file: " + str(path))
    signature(FIELD_DIR/"front-field")
    subprocess.run(["/bin/launchctl","print","system/"+FIELD_LABEL],
                   stdout=subprocess.DEVNULL,check=True,timeout=10)


def confirmed_stream(result):
    camera = result.get("front_camera_trial")
    return (isinstance(camera,dict) and result.get("macos_build")=="24G720"
            and result.get("legacy_camera_kext_loaded") is False and result.get("ac_power") is True
            and camera.get("front_scene")==SCENE_ATTACHED
            and camera.get("scene_build")=="continuous video trial"
            and camera.get("driver_status")=="stream stopped"
            and camera.get("front_field")=="standard")


DUAL_RELEASES = ("5", "6", "7", "8", "9")
STREAM_RELEASES = ("4", *DUAL_RELEASES)


def release_build(extension):
    builds = [plistlib.loads((p/"Contents/Info.plist").read_bytes()).get("CFBundleVersion")
              for p in (extension, extension.parents[3])]
    if builds[0] != builds[1] or builds[0] not in STREAM_RELEASES:
        raise ValueError(f"Require a matched viewer and extension release (4 through {STREAM_RELEASES[-1]})")
    return builds[0]


def verify_stream_release(allowed=("4",)):
    team=verify(EXT)
    verify_release(EXT,team)
    build=release_build(EXT)
    if build not in allowed:
        raise ValueError("Camera release not qualified for this operation")
    lines = subprocess.check_output(["systemextensionsctl","list"],text=True,timeout=15).splitlines()
    active=[l.split()[:5] for l in lines if l.split()[3:4]==[IDENTIFIER] and l.endswith("[activated enabled]")]
    if active!=[["*","*",team,IDENTIFIER,f"(0.1/{build})"]]:
        raise ValueError("Require the matching active camera extension")
    return team


def confirmed(result):
    camera = result.get("front_camera_trial", {})
    return (isinstance(camera,dict) and result.get("macos_build") == "24G720"
            and result.get("legacy_camera_kext_loaded") is False
            and camera.get("front_scene") == SCENE_ATTACHED
            and camera.get("scene_build") == "warmup, fourth complete frame"
            and camera.get("driver_status") == "complete scene")


def normal_build(root, base, *, allow_stream=False):
    bundle = root/PREFIX
    expected = {name[len(PREFIX):]:h for name,h in base.items() if name.startswith(PREFIX)}
    if expected.get(EXE) != ORIGINAL or len(expected) != 3:
        raise ValueError("Unexpected original camera bundle")
    current = inventory(bundle)
    pins = (ORIGINAL, SETTLED, LIVE) if allow_stream else (ORIGINAL, SETTLED)
    for pin in pins:
        if current == {**expected, EXE:pin}:
            return pin
    raise ValueError("Unknown normal driver or diagnostic build; no upgrade")


def run(action, esp, usb, installed):
    if action not in ("check","install","rollback","stream","restore-warmup"):
        raise ValueError("Unknown camera operation")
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
    before = normal_build(root, base, allow_stream=True)
    signature(root/PREFIX)
    signature(SCENE.profile/PREFIX)
    if action == "check":
        if before == LIVE:
            verify_field_setup()
            verify_stream_release(STREAM_RELEASES)
        print("Verified internal front camera:", {LIVE:"continuous, standard at startup",
              SETTLED:"warmup",ORIGINAL:"original"}[before])
        return
    if action in ("stream","restore-warmup"):
        if before not in (SETTLED,LIVE):
            raise ValueError("Verify the ordinary warmup installation before changing streaming")
        after=LIVE if action=="stream" else SETTLED
    else:
        if before==LIVE:
            raise ValueError("Use restore-warmup to revert a continuous installation")
        after = SETTLED if action == "install" else ORIGINAL
    if before == after:
        print("Already at requested version")
        return
    bundles = {SETTLED:ROOT/"build/front-warmup"/BUNDLE, ORIGINAL:SCENE.profile/PREFIX,
               LIVE:ROOT/"build/front-verified-live"/BUNDLE}
    sources={version:bundles[version] for version in (before,after)}
    for version, bundle in sources.items():
        if inventory(bundle) != {**inventory(SCENE.profile/PREFIX),EXE:version}:
            raise ValueError("Unrecognized source bundle")
        signature(bundle)
    if action == "stream":
        verify_field_setup()
        verify_stream_release()
        if not confirmed_stream(report()):
            raise ValueError("Require a stopped, standard-field stream on the tested continuous USB boot, on AC")
    elif action == "install":
        if not confirmed(report()):
            raise ValueError("Need a completed front exposure on the approved warmup boot")
        team = verify(EXT)
        verify_release(EXT, team)
        lines = subprocess.check_output(["systemextensionsctl","list"],text=True).splitlines()
        if not any(l.split()[:4]==["*","*",team,IDENTIFIER] and l.endswith("[activated enabled]") for l in lines):
            raise ValueError("Camera extension is not active")
    media()
    if normal_build(root,base,allow_stream=True) != before or checked_state(usb,base) not in (SETTLED, REAR, VIDEO, LIVE, NATIVE):
        raise ValueError("Driver or recovery changed before replacement")
    try:
        replace(root, sources[after]/EXE, before, after, media)
        if normal_build(root,base,allow_stream=True) != after:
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
    parser.add_argument("action", choices=("check","install","rollback","stream","restore-warmup"))
    for name in ("esp","kingston","installed_ubuntu"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    run(args.action, *(p.resolve(strict=True) for p in (args.esp,args.kingston,args.installed_ubuntu)))
