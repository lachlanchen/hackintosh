"""Prepare a separate camera.cfg (bars) or video.cfg (scene); never replace an entry."""
import argparse
from pathlib import Path
import subprocess

from normal_camera_warmup import verify_stream_release
from orchard_postboot import SCENE_ATTACHED, registry, report
from stage_front_id import CAMERA, CALIBRATION_SHA, DUAL, DUAL_SHA, SCENE, publish, stage
from undo_front import BUNDLE
from update_front_scene import KEY, NATIVE, ORIGINAL, checked_state, signature
from usb_gpu_visibility import inventory, verify_inputs


def compare(base, candidate, trial=CAMERA):
    pins = {CAMERA:CALIBRATION_SHA, DUAL:DUAL_SHA}
    if (len(base)!=385 or base.get(KEY)!=ORIGINAL or
            trial not in pins or candidate!={**base, KEY:pins[trial]}):
        raise ValueError("Trial must differ only by the single camera executable")


def require_calibration(data):
    cam = data.get("front_camera_trial") or {}
    if (data.get("macos_build")!="24G720" or data.get("ac_power") is not True or
            data.get("legacy_camera_kext_loaded") is not False or
            cam.get("front_scene")!=SCENE_ATTACHED or cam.get("front_field")!="full" or
            cam.get("scene_build")!="packed video and rear bars trial" or
            cam.get("driver_status")!="stream stopped" or cam.get("rear_id")!="idle" or
            cam.get("rear_pattern")!="OV8865 bars verified" or
            registry("-c","OrchardFrontVideoClient",1)):
        raise ValueError("Require the stopped full-field calibration trial and a verified OV8865 chart on AC")


def inspect(usb, installed, base, expected, *, ready, trial=CAMERA):
    verify_inputs(usb, installed)
    if checked_state(usb,base)!=NATIVE:
        raise ValueError("Keep the unbinned front-scene and normal rescue intact")
    if trial == DUAL:
        compare(base, expected, DUAL)
        calibration = usb/"SB2"/CAMERA.slug
        compare(base, inventory(calibration))
        if (usb/"camera.cfg").read_bytes()!=CAMERA.shortcut:
            raise ValueError("Calibration shortcut changed")
        signature(calibration/"Kexts"/BUNDLE)
    entry = usb / (trial.slug+".cfg")
    folder = usb / "SB2" / trial.slug
    if ready:
        if entry.read_bytes()!=trial.shortcut or inventory(folder)!=expected:
            raise ValueError("Camera trial readback mismatch")
        signature(folder / "Kexts" / BUNDLE)
    elif entry.exists() or folder.exists():
        raise FileExistsError("Camera trial already present; use --check. No overwrite")


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("bundle",type=Path)
    p.add_argument("--dual",action="store_true",help="prepare video.cfg only after the OV8865 colour-bar test")
    group=p.add_mutually_exclusive_group()
    for option in ("usb","check"):
        group.add_argument("--"+option,nargs=2,type=Path,metavar=("KINGSTON","INSTALLED_UBUNTU"))
    args=p.parse_args()
    if subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"],text=True).strip()!="24G720":
        raise ValueError("Unqualified build")
    bundle=args.bundle.resolve(strict=True)
    if bundle.name!=BUNDLE:
        raise ValueError("Use the isolated camera trial bundle")
    trial=DUAL if args.dual else CAMERA
    verify_stream_release(("5",) if args.dual else ("4","5"))
    base=inventory(SCENE.profile)
    if args.check:
        signature(bundle)
        candidate=inventory(trial.profile)
        if inventory(bundle)!=inventory(trial.profile/"Kexts"/BUNDLE):
            raise ValueError("Different local bundle")
    else:
        candidate=stage(trial,scene_bundle=bundle)
    compare(base,candidate,trial)
    print("Verified private camera profile: one executable differs, OpenCore settings unchanged.")
    if args.usb or args.check:
        paths=[p.resolve(strict=True) for p in (args.usb or args.check)]
        if args.usb:
            inspect(*paths,base,candidate,ready=False,trial=trial)
            if args.dual:
                require_calibration(report())
            publish(*paths,candidate,trial,scene_bundle=bundle)
        inspect(*paths,base,candidate,ready=True,trial=trial)
        print("Verified " + ("video.cfg, " if args.dual else "") +
              "camera.cfg, front-scene.cfg and normal rescue. No reboot or sensor request.")


if __name__=="__main__":
    main()
