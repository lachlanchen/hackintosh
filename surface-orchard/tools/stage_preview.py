"""Prepare or check a separate, non-default one-still camera trial. No hardware commands."""
import argparse
from hashlib import sha256
import os
import plistlib
import subprocess

from camera_runtime import PREVIEW_MARKER, verify_stream_release
from check_restart import check_picker, route_present
from front_frame_on_mount import volumes
from orchard_postboot import LAB_MARKER, LAB_PREVIEW, registry, report
from stage_daily import add_profile, fingerprint
from stage_devices import APP, KEY, WIFI_BIN, WLAN, validate
from stage_front_id import CIO2, Trial
from stage_lab import PATTERN_BINARY, RECOVERY, prepare, review
from stage_native import NORMAL_START, START, run as check_native
from stage_station import RADIO_12
from trial_devices import (GUARD, IR_PATTERN, IR_STILL, PINS, RECOVERY_ATTACH, TOOL, IMAGE,
                           camera_wiring, request, station_snapshot)
from update_front_scene import signature
from usb_gpu_visibility import inventory
from verify_recovery import digest

PREVIEW = Trial("preview", RECOVERY.driver, "Surface dual video and one passive IR still", "-1")
CAMERA = IR_STILL.parent / "OrchardFrontVideo.kext"
EXE = CAMERA / "Contents/MacOS/OrchardFrontVideo"
BINARY = "94b4020e284574a2674e246e342386ce39b35acc890674615b1c315aafd729c2"
SOURCE = "755e30e32d7fd928db68242ce66ae65614fc4b4a60f06f6d24ad6c6b7548964d"
TREE = "86781c26e85e51d0005566e126d6d50c41abfc594f634709cd2d3db123e2f3e6"


def configuration(cfg):
    check_picker(cfg)
    props = cfg["DeviceProperties"]["Add"]
    entries = cfg["Kernel"]["Add"]
    if (props.get(CIO2) != {"orchard,front-scene-trial":b"\1", LAB_MARKER:b"\1"} or
            props.get(WLAN) != {"orchard,native-wifi-trial":b"\1"} or
            any({START, PREVIEW_MARKER, "orchard,native-wifi-ready"}.intersection(p) for p in props.values()) or
            [row["BundlePath"] for row in entries[-2:]] != ["MarvellW8897Kext.kext", "OrchardFrontVideo.kext"] or
            any("gp106" in row["BundlePath"].casefold() for row in entries)):
        raise ValueError("Require the unarmed binding-12 lab, no GPU or automatic startup experiment")
    props[CIO2][PREVIEW_MARKER] = b"\1"
    entries[-1]["Comment"] = PREVIEW.comment
    return plistlib.dumps(cfg, sort_keys=False)


def expected(folder):
    files = inventory(folder)
    if (len(files)!=385 or fingerprint(files)!=SOURCE or files.get(KEY)!=PATTERN_BINARY or
            files.get(WIFI_BIN)!=RADIO_12):
        raise ValueError("Not the recorded lab inventory")
    encoded = configuration(plistlib.loads((folder/"config.plist").read_bytes()))
    changed = files | {KEY:BINARY, "config.plist":sha256(encoded).hexdigest()}
    if fingerprint(changed)!=TREE:
        raise ValueError("Unexpected passive preview inventory")
    return encoded, changed


def check_boot():
    """This is an initial-state check, not a receipt for later requests."""
    current = report()
    if current.get("lab_trial")!=LAB_PREVIEW:
        print("The passive-still lab pair is not running. No camera request.")
        return 77
    if (os.getuid()==0 or current.get("marvell_bluetooth_usb") is not False or
            current.get("front_camera_trial",{}).get("front_field")!="full" or
            registry("-k", START, 1) or registry("-k", NORMAL_START, 1) or
            registry("-c", "OrchardFrontVideoClient", 1) or
            not camera_wiring() or not route_present()):
        print("Need an idle camera, independent network and no automatic radio.")
        return 77
    verify_stream_release(("11",))
    # Use the same selector as the first attended check, never execute it.
    if request(current,"ir-pulse",station_snapshot(current))!=[GUARD,"--pulse"]:
        return 77
    print("Preview boot: build 11, locked IR, both color cameras idle, radio detached, GTX visible.")
    print("No indicator, frame, radio or GPU request was made.")
    return 0


def run(mode):
    parent = PREVIEW.profile.parent
    if (os.getuid()==0 or parent.stat().st_uid != os.getuid() or parent.stat().st_mode & 0o077 or
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()!=b"24G720" or
            RECOVERY.profile.resolve(strict=True)!=RECOVERY.profile):
        raise ValueError("Require the original private checkout and desktop on 24G720")
    for path in (GUARD, IR_PATTERN, IR_STILL, RECOVERY_ATTACH, TOOL, IMAGE, EXE):
        if path.resolve(strict=True)!=path or digest(path)!=(BINARY if path==EXE else PINS[path]):
            raise ValueError("Unexpected driver, helper or firmware")
    signature(CAMERA)
    encoded, files = expected(RECOVERY.profile)
    if digest(CAMERA/"Contents/Info.plist")!=files[APP+"/Contents/Info.plist"]:
        raise ValueError("Camera personality changed")
    if mode=="prepare":
        prepare(encoded, files, RECOVERY.profile/WIFI_BIN, camera=EXE, trial=PREVIEW)
        print("Private preview profile verified. No USB changes or camera activation.")
        return
    mounted = volumes()
    if not mounted or mode not in ("check","publish"):
        raise ValueError("Require both original volumes and a selected operation")
    validate(PREVIEW.profile, files)
    verify_stream_release(("11",))
    review("check-recovery")
    check_native("check")
    usb, installed = mounted
    if volumes()!=mounted:
        raise ValueError("Volume changed before preview check")
    if mode=="publish":
        add_profile(usb, installed, PREVIEW, files, validate)
    shortcut = usb/(PREVIEW.slug+".cfg")
    if volumes()!=mounted or shortcut.is_symlink() or shortcut.read_bytes()!=PREVIEW.shortcut:
        raise ValueError("Preview shortcut or mount changed")
    validate(usb/"SB2"/PREVIEW.slug, files)
    print("Verified optional preview.cfg. No automatic startup, exposure or GPU command.")


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("prepare","publish","check"))
    try:
        run(parser.parse_args().mode)
    except (KeyError, OSError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
