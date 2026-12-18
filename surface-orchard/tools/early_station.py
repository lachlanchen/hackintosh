"""Stage the normal binding-12 helper for next boot. Never start a job or touch EFI."""
import argparse
import os
from pathlib import Path
import subprocess

from check_restart import route_present
from check_startup import EARLY_PENDING, EARLY_PINS, NORMAL_PINS, NORMAL_SCRIPT, RADIO, radio_job
from native_startup import ROOT, SCRIPT, replace, trusted
from normal_station import verify_kit
from stage_all import detected_paths
from stage_fusion import mounted_identity
from usb_gpu_visibility import verify_inputs
from verify_recovery import digest

NAME = "normal-boot"
BACKUP = "normal-boot-login"
PREVIOUS = NORMAL_PINS[NAME]
EARLY = EARLY_PINS[NAME]


def signed(path):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", path], check=True, timeout=15)


def guard():
    if (not trusted(RADIO/SCRIPT, NORMAL_SCRIPT) or not radio_job() or
            os.path.lexists(RADIO/EARLY_PENDING) or not route_present() or
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=5).strip() != b"24G720" or
            b"AC Power" not in subprocess.check_output(["/usr/bin/pmset", "-g", "ps"], timeout=5)):
        raise ValueError("Require the original dispatch, idle job, no pending early start, 24G720, AC and en1")


def restore():
    if not trusted(RADIO/BACKUP, PREVIOUS) or not trusted(RADIO/SCRIPT, NORMAL_SCRIPT):
        raise ValueError("Unrecognized login backup or dispatch")
    signed(RADIO/BACKUP)
    if not trusted(RADIO/NAME, PREVIOUS):
        replace(RADIO/BACKUP, NAME, PREVIOUS, EARLY)


def install(source, recheck):
    if not trusted(RADIO/NAME, PREVIOUS):
        raise ValueError("Only the verified login-timed helper may be upgraded")
    if not os.path.lexists(RADIO/BACKUP):
        replace(RADIO/NAME, BACKUP, PREVIOUS, None)
    if not trusted(RADIO/BACKUP, PREVIOUS):
        raise ValueError("Login helper backup not verified")
    signed(RADIO/BACKUP)
    recheck()
    try:
        replace(source, NAME, EARLY, PREVIOUS)
        signed(RADIO/NAME)
        if not trusted(RADIO/NAME, EARLY):
            raise ValueError("Unconfirmed installed helper")
        recheck()
    except BaseException:
        if trusted(RADIO/NAME, EARLY):
            restore()
        raise


def run(action, builds):
    if os.getuid() == 0 or os.geteuid() != os.getuid():
        raise ValueError("Run from the desktop account")
    if action == "rollback" and not builds:
        restore()
        print("Original login timing restored for next boot. No activation.")
        return
    if action not in ("review", "enable") or len(builds) != 2:
        raise ValueError("Supply two independent helper builds for review or enable")
    binaries = [path.absolute() for path in builds]
    for path in binaries:
        if (path.parent.parent != ROOT/"build" or path.name != NAME or not path.is_file() or
                path.resolve(strict=True) != path or digest(path) != EARLY):
            raise ValueError("Unexpected early helper input")
        signed(path)
    if binaries[0].samefile(binaries[1]):
        raise ValueError("Need independent builds")
    guard()
    paths = detected_paths()
    identity = mounted_identity(paths)
    verify_inputs(*paths)
    kit = paths[0]/"SB2"
    recovery = verify_kit(kit)

    def recheck():
        guard()
        if mounted_identity(paths) != identity or verify_kit(kit) != recovery:
            raise ValueError("Recovery media changed")

    recheck()
    if action == "enable":
        install(binaries[0], recheck)
        print("Early normal Wi-Fi helper installed and login backup verified. No activation or restart.")
    else:
        print("Both signed helpers, normal dispatch and recovery verified. No installation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("review", "enable", "rollback"))
    parser.add_argument("builds", nargs="*", type=Path)
    args = parser.parse_args()
    try:
        run(args.action, args.builds)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
