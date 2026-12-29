"""Install or undo the marker-only dispatch of the existing radio job. Never run the job."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import tempfile
from uuid import uuid4

from check_restart import route_present
from check_startup import (COMBO_SCRIPT, EARLY_PINS, EARLY_USB_PINS, FIRST_EARLY, LEGACY_SCRIPT, NATIVE_PINS, NATIVE_SCRIPT,
                           NORMAL_PINS, NORMAL_SCRIPT, RADIO, RADIO_JOB, REGISTRY_PINS, ROOT, SECOND_EARLY,
                           SETTLED_PINS, LOGIN_PINS, SNAPSHOT_PINS, radio_job)
from check_station import ipv4, join_generation, station
from orchard_postboot import report
from stage_native import run as review
from verify_recovery import digest

SCRIPT = "start-trial.sh"


def compose(original, prefix):
    if (sha256(original).hexdigest() != LEGACY_SCRIPT or
            sha256(prefix + original).hexdigest() != NATIVE_SCRIPT):
        raise ValueError("Radio dispatch or fallback has changed")
    return prefix + original


def trusted(path, expected):
    return (not any(p.is_symlink() or p.lstat().st_uid or p.lstat().st_mode & 0o6022
                    for p in (path, *path.parents)) and
            path.is_file() and path.stat().st_nlink == 1 and path.stat().st_gid == 0 and
            path.stat().st_mode & 0o777 == 0o755 and digest(path) == expected)


def normal_dispatch():
    return trusted(RADIO/SCRIPT, COMBO_SCRIPT) or trusted(RADIO/SCRIPT, NORMAL_SCRIPT)


def admin(*args):
    subprocess.run(["/usr/bin/sudo", "-n", "--", *args], check=True, timeout=15)


def replace(source, name, pin, old):
    """Check root-owned bytes before atomic rename. No execution or job reload."""
    target = RADIO/name
    tmp = RADIO/(".stage-" + uuid4().hex)
    early = {**EARLY_PINS, **EARLY_USB_PINS, **{k+"-v1": v for k,v in FIRST_EARLY.items()},
             **{k+"-v2": v for k,v in SECOND_EARLY.items()}, **{k+"-v3": v for k,v in SETTLED_PINS.items()},
             **{k+"-v4": v for k,v in REGISTRY_PINS.items()}, **{k+"-v5": v for k,v in LOGIN_PINS.items()},
             **{k+"-v6": v for k,v in SNAPSHOT_PINS.items()}}
    if name not in (SCRIPT, *NATIVE_PINS, *early) or source.is_symlink() or digest(source) != pin:
        raise ValueError("Unexpected input")
    if name.endswith(("-login", "-v1", "-v2", "-v3", "-v4", "-v5", "-v6")) and (old is not None or pin != early[name]):
        raise ValueError("A startup backup can only be created once from the original helper")
    def unchanged():
        if old is None:
            return not target.is_symlink() and not target.exists()
        return trusted(target, old)
    if not unchanged():
        raise ValueError("Destination changed before staging")
    admin("/usr/bin/install", "-m", "0755", "-o", "root", "-g", "wheel", source, tmp)
    if not trusted(tmp, pin) or not unchanged():
        raise ValueError("Staged bytes differ. Original entry retained.")
    admin("/bin/mv", "-f" if old else "-n", tmp, target)
    if tmp.exists() or not trusted(target, pin):
        raise ValueError("No confirmed atomic replacement")


def live():
    current = report()
    link = station(linked=True)
    generation = join_generation(link) if link else None
    if (current.get("macos_build") != "24G720" or current.get("native_revision") != "binding-12" or
            current.get("ac_power") is not True or current.get("intel_accelerator_attached") is not True or
            not current.get("boot_session") or not route_present() or
            not generation or generation[1] != "binding-12" or
            generation[3] != generation[4] or generation[4] < 2 or not ipv4(link[0])):
        raise ValueError("Need the tested station, rejoin, IPv4, independent en1, AC and Intel display")
    return current["boot_session"], link, generation


def activate(original, dispatch, before):
    for name, pin in NATIVE_PINS.items():
        dest = RADIO/name
        if not dest.exists() and not dest.is_symlink():
            replace(ROOT/"build"/name, name, pin, None)
        if not trusted(dest, pin):
            raise ValueError("Unrecognized installed helper")
    if live() != before or not radio_job():
        raise ValueError("Boot or connection changed before applying dispatch")
    try:
        replace(dispatch, SCRIPT, NATIVE_SCRIPT, LEGACY_SCRIPT)
        if not radio_job() or live() != before:
            raise ValueError("Post-install check failed")
    except BaseException:
        if trusted(RADIO/SCRIPT, NATIVE_SCRIPT):
            replace(original, SCRIPT, LEGACY_SCRIPT, NATIVE_SCRIPT)
        raise


def run(mode):
    if os.getuid() == 0:
        raise ValueError("Use the desktop account")
    original = ROOT/"radio"/SCRIPT
    target = RADIO/SCRIPT
    if (original.is_symlink() or digest(original) != LEGACY_SCRIPT or
            digest(RADIO_JOB) != digest(ROOT/"radio"/RADIO_JOB.name)):
        raise ValueError("Unrecognized original job")
    if mode == "rollback":
        if not trusted(target, LEGACY_SCRIPT):
            replace(original, SCRIPT, LEGACY_SCRIPT, NATIVE_SCRIPT)
        print("Original startup restored. Native helpers are inert; no job restarted.")
        return
    if not radio_job():
        raise ValueError("Radio job, its files or previous exit were not verified")
    if mode == "check":
        if not (trusted(target, NATIVE_SCRIPT) or normal_dispatch()):
            raise ValueError("No native dispatch installed")
        print("Pinned native startup dispatch and original fallback present. No firmware test.")
        return
    if mode not in ("rehearse", "enable") or not trusted(target, LEGACY_SCRIPT):
        raise ValueError("Need the original startup policy")
    code = compose(original.read_bytes(), (ROOT/"radio/start-native.sh").read_bytes())
    for name, pin in NATIVE_PINS.items():
        path = ROOT/"build"/name
        if path.resolve(strict=True) != path or digest(path) != pin:
            raise ValueError("Private helper build mismatch")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", ROOT/"build/native-boot"], check=True)
    with tempfile.TemporaryDirectory(dir=ROOT/"build") as folder:
        dispatch = Path(folder)/SCRIPT
        dispatch.write_bytes(code)
        subprocess.run(["/bin/sh", "-n", dispatch], check=True)
        before = live()
        review("check")
        if live() != before:
            raise ValueError("Joined station changed during media checks")
        if mode == "enable":
            activate(original, dispatch, before)
            print("Dispatch installed for native.cfg only. No activation, service reload or reboot.")
        else:
            print("Startup inputs, confirmed link and USB readback passed. No installation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=("rehearse", "enable", "check", "rollback"))
    try:
        run(parser.parse_args().mode)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
