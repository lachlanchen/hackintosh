"""Read installed daily startup inputs, even from a different running profile."""
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess

from camera_runtime import verify_stream_release
from check_native_startup import startup_profile
from check_startup import NORMAL_SCRIPT, RADIO, agent, camera_job, radio_job
from fusion_state import wifi_status
from native_startup import SCRIPT, trusted
from normal_front import mounted
from orchard_postboot import report
from prepare_live_check import disk
from review_normal_video import LOADERS, checked_source
from stage_daily import fingerprint
from undo_station import AFTER
from update_menu import existing
from usb_gpu_visibility import inventory
from verify_recovery import digest

# Recorded internal readback, not a recipe for building a different Surface.
NORMAL_TREE = "480df8363879836bf4d25741e34123ee52a59223b8dd9779ca5dc92b0bdd67c1"
MENU = "d52589eba7284e780bc4ded0243a4dd3c723cac3437aae3784c7887c5a9aaf46"
TOUCH = "d757d89a87ba5784a57525d7f2ea82ec11baa90285d747384b5fe8c84b842d6e"


def verify_payload(root):
    for name, pin in LOADERS.items():
        checked_source(root/name, pin)
    files = inventory(root/"EFI/OC")
    if len(files) != 401 or files.get("config.plist") != AFTER or fingerprint(files) != NORMAL_TREE:
        raise ValueError("Normal OpenCore tree changed")
    return {"EFI/OC/"+name for name in files} | set(LOADERS)


def verify_efi(esp):
    """Only an existing read-only internal mount. No recovery USB required."""
    if esp.parent != Path("/Volumes") or esp.resolve(strict=True) != esp or not esp.is_mount():
        raise ValueError("Use the existing read-only EFI mount")
    identity = disk("disk0s1")

    def guard():
        d = mounted(esp, identity, True)
        if (d.get("Content") != "EFI" or d.get("FilesystemType") != "msdos" or
                d.get("BusProtocol") != "PCI-Express" or d.get("DeviceIdentifier") != "disk0s1" or
                not d.get("DiskUUID") or d.get("WritableVolume") is not False or
                not (os.statvfs(esp).f_flag & os.ST_RDONLY)):
            raise ValueError("Need internal disk0s1 already mounted read-only")

    guard()
    verify_payload(esp)
    guard()
    return True


def menu():
    return agent("wifi-menu", "Menu", "OrchardWiFi") and sha256(existing()[1]).hexdigest() == MENU


def touch():
    path = Path.home()/"Library/Application Support/SurfaceOrchard/Touch/OrchardTouch"
    return (agent("touch", "Touch", "OrchardTouch") and path.resolve(strict=True) == path and
            digest(path) == TOUCH)


def check(esp=None):
    if not os.getuid() or not os.geteuid():
        raise ValueError("Check the login jobs as the desktop user, without sudo")
    data = report()
    status = startup_profile(data)
    if status == "normal":
        print("Running: direct-start station marker. Use ./orchard check-normal-boot for live Wi-Fi.")
    elif status == "native":
        print("Running: native USB trial marker, not the direct-start marker.")
    elif data.get("fusion_trial"):
        print("Running:", wifi_status(data))
    elif data.get("compute_trial"):
        print("Running: GPU test profile. It does not enable the normal radio and camera pair.")
    else:
        print("Running: direct-start marker not confirmed.")
    checks = {
        "Recorded macOS 24G720": lambda: data.get("macos_build") == "24G720",
        "Normal radio dispatch, helper files and job": lambda: trusted(RADIO/SCRIPT, NORMAL_SCRIPT) and radio_job(),
        "Native Wi-Fi menu for next login": menu,
        "Camera startup files and job": camera_job,
        "Camera viewer and active extension 11": lambda: bool(verify_stream_release(("11",))),
        "Surface touch agent": touch,
    }
    if esp is not None:
        checks["Internal EFI, five-second picker, native station, Bluetooth support and dual video"] = (
            lambda: verify_efi(esp))
    passed = True
    for label, probe in checks.items():
        try:
            ok = probe()
        except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
            ok = False
        print(("  OK: " if ok else "  CHECK: ") + label)
        passed = passed and bool(ok)
    if esp is None:
        print("EFI not checked. --efi accepts the existing read-only internal mount.")
    if passed:
        print("For normal macOS, power on directly on AC and sign in within three minutes.")
    print("No boot selection, firmware start, camera capture or connection test. GTX, AWDL and IR are not daily features.")
    return 0 if passed else 77
