"""Prepare a *separate* camera.cfg on the verified Kingston; never replace an entry."""
import argparse
from pathlib import Path
import subprocess

from normal_camera_warmup import verify_stream_release
from stage_front_id import CAMERA, CALIBRATION_SHA, SCENE, publish, stage
from undo_front import BUNDLE
from update_front_scene import KEY, NATIVE, ORIGINAL, checked_state, signature
from usb_gpu_visibility import inventory, verify_inputs


def compare(base, candidate):
    if (len(base)!=385 or base.get(KEY)!=ORIGINAL or
            candidate!={**base, KEY:CALIBRATION_SHA}):
        raise ValueError("Trial must differ only by the single camera executable")


def inspect(usb, installed, base, expected, *, ready):
    verify_inputs(usb, installed)
    if checked_state(usb,base)!=NATIVE:
        raise ValueError("Keep the unbinned front-scene and normal rescue intact")
    entry = usb / "camera.cfg"
    folder = usb / "SB2" / CAMERA.slug
    if ready:
        if entry.read_bytes()!=CAMERA.shortcut or inventory(folder)!=expected:
            raise ValueError("Camera trial readback mismatch")
        signature(folder / "Kexts" / BUNDLE)
    elif entry.exists() or folder.exists():
        raise FileExistsError("Camera trial already present; use --check. No overwrite")


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("bundle",type=Path)
    group=p.add_mutually_exclusive_group()
    for option in ("usb","check"):
        group.add_argument("--"+option,nargs=2,type=Path,metavar=("KINGSTON","INSTALLED_UBUNTU"))
    args=p.parse_args()
    if subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"],text=True).strip()!="24G720":
        raise ValueError("Unqualified build")
    bundle=args.bundle.resolve(strict=True)
    if bundle.name!=BUNDLE:
        raise ValueError("Use the isolated camera trial bundle")
    verify_stream_release()
    base=inventory(SCENE.profile)
    if args.check:
        signature(bundle)
        candidate=inventory(CAMERA.profile)
        if inventory(bundle)!=inventory(CAMERA.profile/"Kexts"/BUNDLE):
            raise ValueError("Different local bundle")
    else:
        candidate=stage(CAMERA,scene_bundle=bundle)
    compare(base,candidate)
    print("Verified private camera profile: one executable differs, OpenCore settings unchanged.")
    if args.usb or args.check:
        paths=[p.resolve(strict=True) for p in (args.usb or args.check)]
        if args.usb:
            inspect(*paths,base,candidate,ready=False)
            publish(*paths,candidate,CAMERA,scene_bundle=bundle)
        inspect(*paths,base,candidate,ready=True)
        print("Verified camera.cfg, front-scene.cfg and normal rescue. No reboot or sensor request.")


if __name__=="__main__":
    main()
