"""Check or switch only the approved Kingston front-scene executable on 24G720."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

from front_camera_identity import verify, verify_release
from normal_front import EXT, HELPER, RESCUE_ENTRY, mounted
from stage_front_id import ROOT, SCENE, stage_scene
from undo_front import BUNDLE, NORMAL
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest


PREFIX = f"Kexts/{BUNDLE}/"
EXE = "Contents/MacOS/OrchardFrontVideo"
KEY = PREFIX + EXE
ORIGINAL = "24e2ca4e0693f7c2b6bef953adf27461f7f183510e341d8c1036f3c990d8dbae"
SETTLED = "43a18567f8ee8ff1ca6e40f41bdc23305a35f0eb427125a69eea310c88a44138"
REAR = "9d61413c444e4510f07d100d186d72b6541ca68d6531c35b7260c34a7a68ec29"
VIDEO = "6100d08ef60b9bda1097fa41eeaf24b2481764efa300b6ecce4bf43313e61cf2"
LIVE = "eeb3b0197556db9a44a1d04a679cb52441443da2b54dbac1dd24d0af8bba7149"
NATIVE = "1751861918ce192848d41700bd88689e8b4556fb452459e1a47b1497ad5530a4"
BUILDS = {ORIGINAL:"original", SETTLED:"warmup", REAR:"warmup with manual rear ID",
          VIDEO:"four-frame video trial with optional wide mode",
          LIVE:"first continuous trial (standard field verified)",
          NATIVE:"continuous unbinned trial, wide by default, optional full or standard"}


def checked_state(usb, base):
    kit = usb/"SB2"
    rescue = {k:v for k,v in base.items() if not k.startswith(PREFIX)}
    rescue["config.plist"] = NORMAL
    if (len(base) != 385 or base.get(KEY) != ORIGINAL or len(rescue) != 382 or
            (usb/"normal.cfg").read_bytes() != RESCUE_ENTRY or
            (usb/"front-scene.cfg").read_bytes() != SCENE.shortcut or
            digest(kit/"undo_front.py") != digest(HELPER) or
            inventory(kit/"normal-rescue") != rescue):
        raise ValueError("Private original, shortcuts or rescue tree changed")
    current = inventory(kit/SCENE.slug)
    for pin in BUILDS:
        if current == {**base, KEY:pin}:
            return pin
    raise ValueError("Unknown USB scene profile; refusing replacement")


def swap_executable(trial, source, before, after, media, *, key=KEY):
    # Keep the temporary copy outside the boot profile but on the same volume.
    target = trial/key
    if (Path(key).is_absolute() or ".." in Path(key).parts or trial.is_symlink() or
            target.resolve(strict=True) != trial.resolve(strict=True)/key or not target.is_file() or
            source.is_symlink() or not source.is_file()):
        raise ValueError("Expected an existing regular executable in the trial")
    media()
    with tempfile.TemporaryDirectory(dir=trial.parent) as tmp:
        scratch = Path(tmp)/"driver"
        with scratch.open("xb") as f:
            f.write(source.read_bytes())
            f.flush()
            os.fsync(f.fileno())
        media()
        if digest(scratch) != after or digest(target) != before:
            raise ValueError("Executable changed during staging")
        os.replace(scratch, target)


def replace(trial, source, before, after, media, *, key=KEY):
    swap_executable(trial, source, before, after, media, key=key)
    subprocess.run(["/bin/sync"], check=True)
    media()
    if digest(trial/key) != after:
        raise ValueError("USB readback mismatch")


def signature(bundle):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", bundle], check=True)


def run(action, usb, installed):
    if subprocess.check_output(["sw_vers", "-buildVersion"], text=True).strip() != "24G720":
        raise ValueError("Unqualified macOS build")
    part, protected, _, _ = verify_inputs(usb, installed)
    def media():
        mounted(usb, part, False)
        if any(digest(p) != h for p,h in protected.items()):
            raise ValueError("Recovery media changed")

    media()
    base = inventory(SCENE.profile)
    original = SCENE.profile/KEY
    trial = usb/"SB2"/SCENE.slug
    signature(SCENE.profile/PREFIX)
    before = checked_state(usb, base)
    signature(trial/PREFIX)
    after = {"check":before, "install":SETTLED, "rear-id":REAR, "video":VIDEO,
             "live":LIVE, "native":NATIVE, "rollback":ORIGINAL}[action]
    if before == after:
        return before

    with tempfile.TemporaryDirectory(dir=ROOT/"build") as tmp:
        source = original
        if after != ORIGINAL:
            verify_release(EXT, verify(EXT))
            if stage_scene(EXT, None) != base:
                raise ValueError("Original does not reproduce")
            env = dict(os.environ, ORCHARD_CAMERA_OUT=tmp, ORCHARD_SCENE_WARMUP="3",
                       ORCHARD_REAR_ID="1" if after in (REAR,VIDEO,LIVE,NATIVE) else "0",
                       ORCHARD_VIDEO_BURST="1" if after in (VIDEO,LIVE,NATIVE) else "0",
                       ORCHARD_VIDEO_LIVE="1" if after in (LIVE,NATIVE) else "0",
                       ORCHARD_NATIVE_FIELD="1" if after == NATIVE else "0",
                       ORCHARD_CAMERA_SIGNED_EXTENSION=str(EXT))
            subprocess.run(["bash", ROOT/"scripts/build_camera.sh", "front-video"],
                           env=env, cwd=ROOT, check=True)
            bundle = Path(tmp)/BUNDLE
            signature(bundle)
            if inventory(bundle) != {**inventory(SCENE.profile/PREFIX), EXE:after}:
                raise ValueError("Unexpected warmup build")
            source = bundle/EXE
        media()
        if checked_state(usb, base) != before:
            raise ValueError("Trial changed during build")
        previous = Path(tmp)/"previous"
        previous.write_bytes((trial/KEY).read_bytes())
        if digest(previous) != before:
            raise ValueError("Cannot verify previous executable")
        try:
            replace(trial, source, before, after, media)
            if checked_state(usb, base) != after:
                raise ValueError("Unexpected profile after replacement")
            signature(trial/PREFIX)
        except Exception:
            media()
            if digest(trial/KEY) == after:
                replace(trial, previous, after, before, media)
            raise
    return after


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("check", "install", "rear-id", "video", "live", "native", "rollback"))
    parser.add_argument("kingston", type=Path)
    parser.add_argument("installed_ubuntu", type=Path)
    args = parser.parse_args()
    result = run(args.action, args.kingston.resolve(strict=True), args.installed_ubuntu.resolve(strict=True))
    print("Verified front-scene.cfg:", BUILDS[result])
