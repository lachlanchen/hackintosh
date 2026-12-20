"""Stage one daily binding-12 helper for next boot. Never start a job or touch EFI."""
import argparse
from dataclasses import dataclass
import os
from pathlib import Path
import subprocess

from check_restart import route_present
from check_startup import (EARLY_PENDING, EARLY_PINS, EARLY_USB_PENDING, EARLY_USB_PINS, FIRST_EARLY,
                           NATIVE_PINS, NORMAL_PINS, NORMAL_SCRIPT, RADIO, radio_job)
from native_startup import COMBO_SCRIPT, ROOT, SCRIPT, replace, trusted
from normal_station import verify_kit
from stage_all import detected_paths
from stage_fusion import mounted_identity
from usb_gpu_visibility import verify_inputs
from verify_recovery import digest


@dataclass(frozen=True)
class Policy:
    name: str
    previous: str
    early: str
    pending: str
    first: str = ""

    @property
    def backup(self):
        return self.name + "-login"


NORMAL = Policy("normal-boot", NORMAL_PINS["normal-boot"], EARLY_PINS["normal-boot"], EARLY_PENDING,
                FIRST_EARLY["normal-boot"])
USB = Policy("native-boot", NATIVE_PINS["native-boot"], EARLY_USB_PINS["native-boot"], EARLY_USB_PENDING,
             FIRST_EARLY["native-boot"])


def signed(path):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", path], check=True, timeout=15)


def guard(policy):
    if (not (trusted(RADIO/SCRIPT, NORMAL_SCRIPT) or trusted(RADIO/SCRIPT, COMBO_SCRIPT)) or not radio_job() or
            os.path.lexists(RADIO/policy.pending) or not route_present() or
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=5).strip() != b"24G720" or
            b"AC Power" not in subprocess.check_output(["/usr/bin/pmset", "-g", "ps"], timeout=5)):
        raise ValueError("Require the original dispatch, idle job, no pending early start, 24G720, AC and en1")


def restore(policy):
    if (not trusted(RADIO/policy.backup, policy.previous) or
            not (trusted(RADIO/SCRIPT, NORMAL_SCRIPT) or trusted(RADIO/SCRIPT, COMBO_SCRIPT))):
        raise ValueError("Unrecognized login backup or dispatch")
    signed(RADIO/policy.backup)
    if not trusted(RADIO/policy.name, policy.previous):
        current = policy.first if policy.first and trusted(RADIO/policy.name, policy.first) else policy.early
        replace(RADIO/policy.backup, policy.name, policy.previous, current)


def install(source, recheck, policy):
    upgrading = bool(policy.first and trusted(RADIO/policy.name, policy.first))
    original = policy.first if upgrading else policy.previous
    if not trusted(RADIO/policy.name, original):
        raise ValueError("Only the verified login or first early helper may be upgraded")
    if not upgrading and not os.path.lexists(RADIO/policy.backup):
        replace(RADIO/policy.name, policy.backup, policy.previous, None)
    if not trusted(RADIO/policy.backup, policy.previous):
        raise ValueError("Login helper backup not verified")
    signed(RADIO/policy.backup)
    fallback = policy.backup
    if upgrading:
        fallback = policy.name + "-v1"
        if not os.path.lexists(RADIO/fallback):
            replace(RADIO/policy.name, fallback, original, None)
        if not trusted(RADIO/fallback, original):
            raise ValueError("Previous early helper backup not verified")
        signed(RADIO/fallback)
    recheck()
    try:
        replace(source, policy.name, policy.early, original)
        signed(RADIO/policy.name)
        if not trusted(RADIO/policy.name, policy.early):
            raise ValueError("Unconfirmed installed helper")
        recheck()
    except BaseException:
        if trusted(RADIO/policy.name, policy.early):
            replace(RADIO/fallback, policy.name, original, policy.early)
            signed(RADIO/policy.name)
        raise


def run(action, builds, *, usb=False):
    policy = USB if usb else NORMAL
    if os.getuid() == 0 or os.geteuid() != os.getuid():
        raise ValueError("Run from the desktop account")
    if action == "rollback" and not builds:
        restore(policy)
        print("Original login timing restored for next boot. No activation.")
        return
    if action not in ("review", "enable") or len(builds) != 2:
        raise ValueError("Supply two independent helper builds for review or enable")
    binaries = [path.absolute() for path in builds]
    for path in binaries:
        if (path.parent.parent != ROOT/"build" or path.name != policy.name or not path.is_file() or
                path.resolve(strict=True) != path or digest(path) != policy.early):
            raise ValueError("Unexpected early helper input")
        signed(path)
    if binaries[0].samefile(binaries[1]):
        raise ValueError("Need independent builds")
    guard(policy)
    paths = detected_paths()
    identity = mounted_identity(paths)
    verify_inputs(*paths)
    if usb:
        from check_defaults import check_usb
        check_usb(paths[0])
    kit = paths[0]/"SB2"
    recovery = verify_kit(kit)

    def recheck():
        guard(policy)
        if mounted_identity(paths) != identity or verify_kit(kit) != recovery:
            raise ValueError("Recovery media changed")

    recheck()
    if action == "enable":
        install(binaries[0], recheck, policy)
        print(f"Early {policy.name} installed and login backup verified. No activation or restart.")
    else:
        print("Both signed helpers, normal dispatch and recovery verified. No installation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--usb", action="store_true", help="target USB Work instead of normal boot")
    parser.add_argument("action", choices=("review", "enable", "rollback"))
    parser.add_argument("builds", nargs="*", type=Path)
    args = parser.parse_args()
    try:
        run(args.action, args.builds, usb=args.usb)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
