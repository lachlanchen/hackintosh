"""Additive native.cfg rehearsal. No boot selection, driver load or firmware requests."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from check_restart import check_picker, verify_media
from check_startup import radio_job
from front_frame_on_mount import volumes
from stage_daily import add_profile, fingerprint
from stage_devices import DUAL, WIFI_BIN, WIFI_INFO, WLAN, validate
from stage_front_id import CIO2, Trial
from stage_lab import IGPU, LAB_MARKER, RECOVERY
from stage_station import RADIO_12, SOURCES, expected as station_files, verify_build
from update_camera_app import exchange
from usb_gpu_visibility import inventory

NATIVE = Trial("native", DUAL.driver, "Surface native station 12 and dual color video", "-12")
START = "orchard,station-start"
NORMAL_START = "orchard,normal-station"
TREE = "8fd43c3d045fa452bb0e4eb09afce78ce39689fac9da07ad03e5c3d3eb5e294f"


def configuration(cfg):
    """The input is the freshly generated station configuration, never a lab boot."""
    check_picker(cfg)
    props = cfg["DeviceProperties"]["Add"]
    controls = [row for row in cfg["ACPI"]["Add"] if row["Path"] == "SSDT-RMDGPU.aml"]
    add = cfg["Kernel"]["Add"]
    if (len(controls) != 1 or controls[0]["Enabled"] is not True or
            props[IGPU].get("disable-external-gpu") != b"\1\0\0\0" or
            props.get(WLAN) != {"orchard,native-wifi-trial": b"\1"} or
            props.get(CIO2) != {"orchard,front-scene-trial": b"\1"} or
            any({START, NORMAL_START, LAB_MARKER, "orchard,native-wifi-ready"}.intersection(p) for p in props.values()) or
            cfg["Kernel"]["Quirks"]["DisableIoMapper"] is not True or
            any("gp106" in e["BundlePath"].casefold() for e in add)):
        raise ValueError("Require the dual camera, Intel-only, unarmed station profile")
    props[WLAN][START] = b"\x0c"
    add[-2]["Comment"] = "Marvell 24G720: opt-in native station 12 startup"
    return plistlib.dumps(cfg, sort_keys=False)


def expected():
    video = inventory(DUAL.profile)
    station, files = station_files(video, (DUAL.profile/"config.plist").read_bytes())
    encoded = configuration(plistlib.loads(station))
    files = files | {WIFI_BIN: RADIO_12, "config.plist": sha256(encoded).hexdigest()}
    if (fingerprint(files) != TREE or
            {k for k in files if video.get(k) != files[k]} != {WIFI_BIN, WIFI_INFO, "config.plist"}):
        raise ValueError("Unexpected difference from video.cfg")
    return encoded, files


def check(folder, files):
    # validate() checks all hashes, including the two files whose UUID and
    # imports were already checked on the pinned source for this run.
    validate(folder, files)
    info = plistlib.loads((folder/WIFI_INFO).read_bytes())
    if info["IOKitPersonalities"]["MarvellW8897-PCIe"].get("MarvellAutoStart") is not False:
        raise ValueError("Kernel auto-start must remain disabled")


def prepare(encoded, files):
    folder = NATIVE.profile
    if folder.is_symlink():
        raise ValueError("Refuse linked profile")
    if not folder.exists():
        with tempfile.TemporaryDirectory(dir=folder.parent) as tmp:
            ready = Path(tmp)/"profile"
            shutil.copytree(DUAL.profile, ready, symlinks=True, copy_function=shutil.copyfile)
            if inventory(ready) != inventory(DUAL.profile):
                raise ValueError("Dual source changed")
            for key in SOURCES:
                shutil.copyfile(RECOVERY.profile/key, ready/key, follow_symlinks=False)
            (ready/"config.plist").write_bytes(encoded)
            check(ready, files)
            exchange(ready, folder, exclusive=True)
    check(folder, files)


def run(mode):
    parent = NATIVE.profile.parent
    if (os.getuid() == 0 or parent.resolve(strict=True) != parent or
            parent.stat().st_uid != os.getuid() or parent.stat().st_mode & 0o077 or
            any(f.resolve(strict=True) != f for f in (DUAL.profile, RECOVERY.profile)) or
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() != b"24G720" or
            not radio_job()):
        raise ValueError("Require the original 24G720 desktop, private profiles and approved radio policy")
    verify_build((RECOVERY.profile/WIFI_INFO).parents[1], revision=12)
    encoded, files = expected()
    if mode == "prepare":
        prepare(encoded, files)
        print("Verified private native profile. No boot or device changes.")
        return
    mounted = volumes()
    if not mounted or mode not in ("publish", "check"):
        raise ValueError("Require distinct recovery and internal volumes")
    check(NATIVE.profile, files)
    usb, installed = mounted
    verify_media(usb, installed, DUAL)
    if mode == "publish":
        add_profile(usb, installed, NATIVE, files, check)
        verify_media(usb, installed, DUAL)
    shortcut = usb/"native.cfg"
    if volumes() != mounted or shortcut.is_symlink() or shortcut.read_bytes() != NATIVE.shortcut:
        raise ValueError("Recovery mount or shortcut changed")
    check(usb/"SB2/native", files)
    print("Verified optional native.cfg: 385 files, dual video, binding-12, Intel display.")
    print("Startup helper and post-login traffic require separate checks. No selection or restart.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("prepare", "publish", "check"))
    try:
        run(parser.parse_args().mode)
    except (OSError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
