"""Prepare independent normal-boot rescue before enabling only the approved front camera."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from front_camera_identity import IDENTIFIER, verify, verify_release
from prepare_live_check import disk
from stage_front_id import SCENE, stage_scene
from stage_test_efi import ROOT, validate_pair
from undo_front import BUNDLE, NORMAL, candidate, state
from undo_radio import replace_config
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest

RESCUE_ENTRY = b"if chainloader /SB2/normal-rescue/OpenCore.efi; then\n  boot\nfi\n"
HELPER = ROOT/"tools/undo_front.py"
EXT = Path("/Applications/Orchard Camera.app/Contents/Library/SystemExtensions")/(IDENTIFIER+".systemextension")


def mounted(path, identity, internal):
    d = disk(path)
    if (d.get("Internal") is not internal or d.get("MountPoint") != str(path) or
        d.get("DeviceIdentifier") != identity.get("DeviceIdentifier") or not path.is_mount() or
        d.get("VolumeUUID") != identity.get("VolumeUUID") or d.get("DiskUUID") != identity.get("DiskUUID") or
        path.stat().st_dev != os.stat(d["DeviceNode"]).st_rdev):
        raise ValueError("Mounted volume changed")
    return d


def new_file(path, data):
    if not path.exists():
        with path.open("xb") as f:
            f.write(data); f.flush(); os.fsync(f.fileno())
    if path.read_bytes() != data: raise ValueError("Existing recovery file differs")


def run(esp, usb, installed, enable):
    part, protected, _, _ = verify_inputs(usb,installed)
    kit, root = usb/"SB2", esp/"EFI/OC"
    pin = json.loads((kit/"radio-rollback.json").read_bytes())
    d = disk(esp)
    if (d.get("Content") != "EFI" or d.get("DiskUUID","").lower() != pin["partuuid"].lower()
            or d.get("WritableVolume") is not enable):
        raise ValueError("Expected recorded internal ESP, read-only for prepare, writable only for install")
    def media():
        mounted(esp,d,True); mounted(usb,part,False)
        if any(digest(p) != v for p,v in protected.items()):
            raise ValueError("Existing recovery files changed")
    media()
    if subprocess.check_output(["sw_vers","-buildVersion"],text=True).strip() != "24G720":
        raise ValueError("Unqualified macOS build")
    team = verify(EXT)
    verify_release(EXT,team)
    lines = subprocess.check_output(["systemextensionsctl","list"],text=True).splitlines()
    if not any(l.split()[:4] == ["*","*",team,IDENTIFIER] and l.endswith("[activated enabled]") for l in lines):
        raise ValueError("Expected enabled, signed camera extension")
    tested = stage_scene(EXT,None)
    if inventory(kit/SCENE.slug) != tested or (usb/(SCENE.slug+".cfg")).read_bytes() != SCENE.shortcut:
        raise ValueError("USB camera profile differs from fresh team-bound build")
    original = ROOT/"private/normal-radio-verified/normal-radio-bounded.plist"
    normal = original.read_bytes()
    new = candidate(normal)
    normal_cfg, trial_cfg = plistlib.loads(new), plistlib.loads((SCENE.profile/"config.plist").read_bytes())
    if any(normal_cfg[k] != trial_cfg[k] for k in ("Kernel","DeviceProperties")):
        raise ValueError("Camera setup differs from separate trial")
    expected = {n:v for n,v in tested.items() if not n.startswith("Kexts/"+BUNDLE+"/")}
    expected["config.plist"] = NORMAL
    for n,v in expected.items():
        if n != "config.plist" and digest(root/n) != v:
            raise ValueError("Internal loader, settings dependency or driver changed")
    rescue, entry, helper = kit/"normal-rescue", usb/"normal.cfg", kit/"undo_front.py"
    cfg, dest = root/"config.plist",root/"Kexts"/BUNDLE
    if cfg.read_bytes() not in (normal,new): raise ValueError("Normal configuration changed")
    with tempfile.TemporaryDirectory(dir=ROOT/"private") as tmp:
        newcfg = Path(tmp)/"config.plist"
        newcfg.write_bytes(new)
        if not validate_pair(ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",
                             original,newcfg)["no_additional_validation_errors"]:
            raise ValueError("New OpenCore validation finding")
        media()
        if not enable:
            if not rescue.exists():
                with tempfile.TemporaryDirectory(dir=kit,prefix="normal-rescue-") as scratch:
                    tree=Path(scratch)/"profile"; tree.mkdir()
                    for n in expected:
                        dst=tree/n; dst.parent.mkdir(parents=True,exist_ok=True)
                        shutil.copyfile(original if n=="config.plist" else root/n,dst)
                    if inventory(tree)!=expected: raise ValueError("Independent rescue copy differs")
                    media()
                    if rescue.exists(): raise FileExistsError("Rescue appeared during copy")
                    tree.rename(rescue)
            if inventory(rescue)!=expected: raise ValueError("Unexpected rescue tree")
            new_file(helper,HELPER.read_bytes())
            new_file(entry,RESCUE_ENTRY)
            subprocess.run(["/bin/sync"],check=True)
        if (inventory(rescue)!=expected or entry.read_bytes()!=RESCUE_ENTRY or digest(helper)!=digest(HELPER)
                or state(esp,rescue,pin) not in ("normal","camera")):
            raise ValueError("Rescue readback failed")
        media()
        if not enable:
            print(f"Independent normal rescue: {len(expected)} files, /normal.cfg and Linux undo verified.")
            return
        source=SCENE.profile/"Kexts"/BUNDLE
        hashes=inventory(source)
        if not dest.exists():
            with tempfile.TemporaryDirectory(dir=dest.parent,prefix="camera-stage-") as scratch:
                ready=Path(scratch)/BUNDLE
                shutil.copytree(source,ready,copy_function=shutil.copyfile)
                if inventory(ready)!=hashes: raise ValueError("Internal kext copy failed")
                if dest.exists(): raise FileExistsError("Destination appeared during copy")
                ready.rename(dest)
        if inventory(dest)!=hashes: raise ValueError("Existing internal kext differs")
        subprocess.run(["/bin/sync"],check=True)
        media()
        changed = state(esp,rescue,pin) == "normal"
        try:
            if changed: replace_config(cfg,newcfg,hashlib.sha256(new).hexdigest())
            subprocess.run(["/bin/sync"],check=True)
            if state(esp,rescue,pin)!="camera" or inventory(dest)!=hashes:
                raise ValueError("Install readback failed")
        except Exception:
            media()
            if changed and state(esp,rescue,pin) in ("camera","missing"):
                replace_config(cfg,rescue/"config.plist",NORMAL)
                subprocess.run(["/bin/sync"],check=True)
            raise
        print("Normal boot now references only the additional camera driver and CIO2 marker. No restart.")


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("mode",choices=["prepare","install"])
    for n in ("esp","kingston","installed_ubuntu"): p.add_argument(n,type=Path)
    a=p.parse_args()
    run(*(x.resolve(strict=True) for x in (a.esp,a.kingston,a.installed_ubuntu)),a.mode=="install")
