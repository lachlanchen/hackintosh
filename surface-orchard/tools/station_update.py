"""Replace the two binding-12 startup helpers for next boot. No job reload or firmware access."""
import argparse
import fcntl
import os
from pathlib import Path
import re
import stat
import subprocess
from typing import NamedTuple
from uuid import UUID

from check_defaults import check_usb
from check_native_startup import startup_profile, token
from check_restart import route_present
from check_startup import (COMBO_SCRIPT, EARLY_PENDING, EARLY_USB_PENDING, RADIO, RADIO_JOB, ROOT,
                           LOGIN_PINS, REGISTRY_PINS, RESAMPLE_PINS, SECOND_EARLY, SETTLED_PINS, SNAPSHOT_PINS,
                           DIRECT_PINS, camera_job, radio_job)
from early_station import detected_paths, mounted_identity, signed, verify_inputs, verify_kit
from fusion_state import require
from native_startup import SCRIPT, replace, trusted
from orchard_postboot import report
from verify_recovery import digest

LOG = Path("/private/var/log/surface-orchard-radio.log")
CLAIM = re.compile(rb"Orchard normal: claim, console=(system|user), uptime=([0-9]{1,9})s")
STOP = b"Orchard station stopped: environment No retry."


def refusal(tail):
    lines = tail.split(b"\n")
    return len(lines) >= 3 and bool(CLAIM.fullmatch(lines[-3])) and lines[-2:] == [STOP, b""]


def claim_tail(session):
    require(token(session), "No current station claim")
    path = Path("/private/var/run/orchard-station-" + str(UUID(session)).upper())
    claim = path.lstat()
    with os.fdopen(os.open(LOG, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as stream:
        meta = os.fstat(stream.fileno())
        require(stat.S_ISREG(meta.st_mode) and not meta.st_uid and meta.st_nlink == 1 and
                not meta.st_mode & 0o022 and 0 <= meta.st_mtime - claim.st_mtime <= 180,
                "No trusted log of the current claim")
        stream.seek(max(0, meta.st_size - 8192))
        tail = stream.read(8193)
        after = LOG.lstat()
        require(os.path.samestat(meta, after) and meta.st_size == after.st_size and
                meta.st_mtime_ns == after.st_mtime_ns and token(session) and
                os.path.samestat(claim, path.lstat()), "Station evidence changed")
    return tail, (session, claim.st_ino, meta.st_ino, meta.st_size, meta.st_mtime_ns)


def startup_reason(tail):
    """Report only a known final check. Never use this diagnostic to authorize an update."""
    if refusal(tail):
        return "environment (previous helper, individual check unknown)"
    lines = tail.split(b"\n")
    if len(lines) < 3 or lines[-1]:
        return None
    stop = re.fullmatch(rb"Orchard normal: stopped: ([a-zA-Z]+)\. No retry\., "
                        rb"console=(?:system|user|unknown), uptime=([0-9]{1,9})s", lines[-2])
    if not stop or stop[1] not in (b"power", b"console", b"configuration", b"registryChanged", b"route", b"platform",
                                   b"accelerator", b"mapper", b"profile", b"cover", b"cameraClient",
                                   b"cameraState", b"media", b"deadline"):
        return None
    previous = int(stop[2])
    for line in reversed(lines[:-2]):
        start = CLAIM.fullmatch(line)
        if start:
            return stop[1].decode("ascii") if int(start[2]) <= previous else None
        change = re.fullmatch(rb"Orchard normal: (?:waiting before (?:attachment|firmware): "
                              rb"(?:power|console|configuration|registryChanged)"
                              rb"|stable before (?:attachment|firmware)), console=(?:system|user|unknown), "
                              rb"uptime=([0-9]{1,9})s", line)
        if not change or int(change[1]) > previous:
            return None
        previous = int(change[1])
    return None


def publication_timing(tail, *, usb=False):
    """Only summarize a complete final attempt. Never use log text to authorize a driver."""
    lines = tail.split(b"\n")
    if len(lines) < 4 or lines[-1]:
        return None
    prefix = b"Orchard USB: " if usb else b"Orchard normal: "
    header = re.compile(prefix + rb"claim, console=(system|user), uptime=([0-9]{1,9})s")
    claim = next((i for i in range(len(lines)-2, -1, -1) if header.fullmatch(lines[i])), None)
    if claim is None:
        return None
    start = previous = int(header.fullmatch(lines[claim])[2])
    pending = None
    requested = published = None
    before_firmware = False
    for line in lines[claim+1:-1]:
        record = re.fullmatch(prefix + rb"(.+), console=(?:system|user|unknown), uptime=([0-9]{1,9})s", line)
        if not record or published is not None:
            return None
        event, tick = record[1], int(record[2])
        if not previous <= tick <= start+180:
            return None
        previous = tick
        if requested is not None:
            if event != b"native port published":
                return None
            published = tick
        elif event == b"firmware request" and pending is None:
            requested = tick
        elif pending and event == b"stable before " + pending:
            pending = None
        else:
            wait = re.fullmatch(rb"waiting before (attachment|firmware): (power|console|configuration|registryChanged)", event)
            if not wait or (pending and pending != wait[1]) or (before_firmware and wait[1] == b"attachment"):
                return None
            pending = wait[1]
            before_firmware = pending == b"firmware"
    if published is not None:
        return start, requested, published
    return None


def stopped_attempt(data):
    session = data["boot_session"]
    require(startup_profile(data) == "normal" and data.get("marvell_controller_attached") is True and
            data.get("marvell_interface_published") is False and data.get("marvell_bluetooth_usb") is False,
            "Expected the claimed but unpublished plain station")
    tail, identity = claim_tail(session)
    require(refusal(tail), "Not the known pre-firmware refusal")
    return identity


def guard():
    require(trusted(RADIO / SCRIPT, COMBO_SCRIPT) and radio_job(stopped=True) and
            not any(os.path.lexists(RADIO / p) for p in (EARLY_PENDING, EARLY_USB_PENDING)) and
            camera_job() and route_present(), "Require stopped combo job, idle startup and independent en1")
    return stopped_attempt(report())


class Upgrade(NamedTuple):
    old: dict
    new: dict
    suffix: str


SETTLED = Upgrade(SECOND_EARLY, SETTLED_PINS, "-v2")
REGISTRY = Upgrade(SETTLED_PINS, REGISTRY_PINS, "-v3")
RESAMPLE = Upgrade(REGISTRY_PINS, RESAMPLE_PINS, "-v4")
LOGIN = Upgrade(REGISTRY_PINS, LOGIN_PINS, "-v4")
SNAPSHOT = Upgrade(LOGIN_PINS, SNAPSHOT_PINS, "-v5")
DIRECT = Upgrade(SNAPSHOT_PINS, DIRECT_PINS, "-v6")


def login_guard():
    """Change inactive binding-12 files only from the verified independent Port boot."""
    import bluetooth_health
    import stage_combo
    import surface_bluetooth
    require(bluetooth_health.profiler_ready(), "Need a healthy Apple Bluetooth service")
    require(subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=8).strip() == b"24G720"
            and trusted(RADIO / SCRIPT, COMBO_SCRIPT), "Wrong system build or radio dispatch")
    loaded = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     text=True, stderr=subprocess.DEVNULL, timeout=20)
    require(not surface_bluetooth.plugin_loaded(loaded), "Need Port without BlueToolFixup")
    session, link, pair = stage_combo.combo_desktop(port=True)
    markers = []
    for name in (EARLY_PENDING, EARLY_USB_PENDING):
        info = (RADIO / name).lstat()
        require(stat.S_ISDIR(info.st_mode) and info.st_uid == 0 and stat.S_IMODE(info.st_mode) == 0o700,
                "Unexpected startup guard")
        markers.append((name, info.st_dev, info.st_ino))
    return session, link, pair, tuple(markers)


def configuration_stop(tail):
    # Only the original pre-login stop, immediately after the claim. A
    # diagnostic string by itself must never authorize an installation.
    lines = tail.split(b"\n")
    if len(lines) < 3 or lines[-1]:
        return False
    claim = CLAIM.fullmatch(lines[-3])
    stop = re.fullmatch(rb"Orchard normal: stopped: configuration\. No retry\., console=system, "
                        rb"uptime=([0-9]{1,9})s", lines[-2])
    return bool(claim and claim[1] == b"system" and stop and 0 <= int(stop[1]) - int(claim[2]) <= 180)


def configuration_guard():
    import bluetooth_health
    data = report()
    require(startup_profile(data) == "normal" and data.get("ac_power") is True
            and data.get("marvell_controller_attached") is True and data.get("marvell_interface_published") is False
            and data.get("marvell_bluetooth_usb") is False and not data.get("compute_trial")
            and bluetooth_health.profiler_ready(), "Require healthy plain boot with idle attached station")
    require(trusted(RADIO / SCRIPT, COMBO_SCRIPT) and radio_job(stopped=True) and camera_job() and route_present(),
            "Need stopped combo job, camera policy and independent en1")
    markers = []
    for name in (EARLY_PENDING, EARLY_USB_PENDING):
        if name == EARLY_USB_PENDING and not os.path.lexists(RADIO / name):
            continue
        info = (RADIO / name).lstat()
        require(stat.S_ISDIR(info.st_mode) and info.st_uid == 0 and stat.S_IMODE(info.st_mode) == 0o700,
                "Unexpected startup guard")
        markers.append((name, info.st_dev, info.st_ino))
    tail, identity = claim_tail(data["boot_session"])
    require(configuration_stop(tail), "No recorded pre-firmware configuration stop")
    return identity, tuple(markers)


def usb_deadline(tail):
    # This is evidence of the specific stopped launch, never permission to
    # issue a second command. Require the terminal pair with no intervening
    # firmware request, plus the root-owned per-boot claim checked separately.
    lines = tail.split(b"\n")
    if len(lines) < 3 or lines[-1]:
        return False
    claim = re.fullmatch(rb"Orchard USB: claim, console=system, uptime=([0-9]{1,9})s", lines[-3])
    stop = re.fullmatch(rb"Orchard USB: stopped: deadline\. No retry\., console=user, uptime=([0-9]{1,9})s",
                        lines[-2])
    return bool(claim and stop and 29 <= int(stop[1]) - int(claim[1]) <= 180)


def deadline_guard():
    import bluetooth_health
    import stage_clean
    from typing_status import CLASS, status
    from orchard_postboot import registry
    data = report()
    require(startup_profile(data) == "native" and data.get("ac_power") is True and
            data.get("marvell_controller_attached") is True and data.get("marvell_interface_published") is False
            and data.get("marvell_bluetooth_usb") is False and not data.get("fusion_trial")
            and not data.get("compute_trial") and bluetooth_health.profiler_ready(),
            "Require healthy Clean desktop with the idle attached station")
    loaded = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     text=True, stderr=subprocess.DEVNULL, timeout=20)
    rows = registry("-c", CLASS, 1)
    require(not stage_clean.plugin_loaded(loaded) and status(rows)[0] == 0 and
            rows[0]["QuietTimeAfterTyping"] == 400, "Need Clean without Bluetooth plugin")
    pending = (RADIO/EARLY_USB_PENDING).lstat()
    require(stat.S_ISDIR(pending.st_mode) and pending.st_uid == 0 and stat.S_IMODE(pending.st_mode) == 0o700
            and not os.path.lexists(RADIO/EARLY_PENDING) and trusted(RADIO/SCRIPT, COMBO_SCRIPT)
            and radio_job(stopped=True) and route_present() and camera_job(),
            "Need the stopped USB job, untouched early guard and independent en1")
    tail, identity = claim_tail(data["boot_session"])
    require(usb_deadline(tail), "Not the recorded USB pre-firmware deadline")
    return identity, pending.st_dev, pending.st_ino


def repaired_inputs():
    """For offline HCI staging only. Never substitute for radio_job on a live request."""
    identity, _, _ = deadline_guard()
    installed(REGISTRY)
    require(all((RADIO/name).stat().st_ctime_ns > identity[-1] for name in REGISTRY.new),
            "Startup helpers must have been replaced after the recorded stop")
    print("Clean USB job stopped before firmware; verified replacement files for next boot only.")
    return True


def candidates(paths, revision=SETTLED):
    require(len(paths) == 4, "Supply normal-boot twice, then native-boot twice")
    sources = {}
    for i, (name, pin) in enumerate(revision.new.items()):
        first, second = [p.absolute() for p in paths[2*i:2*i+2]]
        for p in (first, second):
            require(p.parent.parent == ROOT / "build" and p.name == name and p.is_file() and
                    p.resolve(strict=True) == p and p.stat().st_nlink == 1 and digest(p) == pin,
                    "Unexpected or unreviewed helper build")
            signed(p)
        require(not first.samefile(second), "Supply two independent builds of each helper")
        sources[name] = first
    return sources


def originals(*, save, revision=SETTLED):
    for name, old in revision.old.items():
        target, backup = RADIO / name, RADIO / (name + revision.suffix)
        require(trusted(target, old), "Unexpected original startup helper")
        signed(target)
        if not os.path.lexists(backup):
            if not save:
                continue
            replace(target, backup.name, old, None)
        require(trusted(backup, old), "Unrecognized startup backup")
        signed(backup)


def restore(revision=SETTLED):
    # Precheck both before touching either. Allow a partially applied transaction.
    require(trusted(RADIO / SCRIPT, COMBO_SCRIPT), "Unexpected dispatch")
    changed = []
    for name, old in revision.old.items():
        target, backup = RADIO / name, RADIO / (name + revision.suffix)
        if trusted(target, old):
            continue
        require(trusted(target, revision.new[name]) and trusted(backup, old), "Unknown helper or backup")
        signed(backup)
        changed.append((name, backup, old))
    for name, backup, old in reversed(changed):
        replace(backup, name, old, revision.new[name])
        signed(RADIO / name)
    originals(save=False, revision=revision)


def installed(revision=SETTLED):
    for name, pin in revision.new.items():
        require(trusted(RADIO / name, pin) and trusted(RADIO / (name+revision.suffix), revision.old[name]),
                "Unverified installed startup pair")
        signed(RADIO / name)
        signed(RADIO / (name+revision.suffix))


def install(sources, recheck, revision=SETTLED):
    originals(save=True, revision=revision)
    recheck()
    try:
        for name, pin in revision.new.items():
            replace(sources[name], name, pin, revision.old[name])
            signed(RADIO / name)
        installed(revision)
        recheck()
    except BaseException:
        restore(revision)
        raise


def run(action, builds, *, registry=False, resample=False, login=False):
    require(sum((registry, resample, login)) <= 1, "Select one startup revision")
    if login:
        revision, current = LOGIN, login_guard
    elif resample:
        revision, current = RESAMPLE, configuration_guard
    elif registry:
        revision, current = REGISTRY, deadline_guard
    else:
        revision, current = SETTLED, guard
    require(os.getuid() == os.geteuid() != 0 and os.stat("/dev/console").st_uid == os.getuid(),
            "Use the signed-in desktop account")
    require(not RADIO_JOB.is_symlink() and RADIO_JOB.stat().st_uid == 0, "Unexpected radio job")
    with RADIO_JOB.open("rb") as job:
        fcntl.flock(job, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if action == "verify" and not builds:
            installed(revision)
            print("Both signed next-boot helpers and backups verified. Not a live radio check.")
            return
        if action == "rollback" and not builds:
            restore(revision)
            print("Previous startup pair verified. No activation.")
            return
        require(action in ("review", "enable"), "Unexpected arguments")
        sources = candidates(builds, revision)
        initial = current()
        originals(save=False, revision=revision)
        paths = detected_paths()
        identity = mounted_identity(paths)
        verify_inputs(*paths)
        check_usb(paths[0], recommend=False)
        if login:
            import stage_mesh
            stage_mesh.check_port(paths[0]/"SB2"/"port", stage_mesh.inventory(stage_mesh.PORT.profile))
        kit = paths[0] / "SB2"
        recovery = verify_kit(kit)

        def recheck():
            require(current() == initial and mounted_identity(paths) == identity and verify_kit(kit) == recovery,
                    "Boot attempt or recovery changed")
            if login:
                # Neither binding-12 driver is live on Port. Do not pretend
                # a running-controller --check-attached applies to these files.
                require(candidates(builds, revision) == sources, "Login helpers changed")
                return
            probe = sources["native-boot" if registry else "normal-boot"]
            require(digest(probe) == revision.new[probe.name], "Read-only checker changed")
            subprocess.run([probe, "--check-attached"], check=True, timeout=25)

        recheck()
        if action == "enable":
            install(sources, recheck, revision)
            print("Both next-boot helpers and backups verified. No activation or restart.")
        else:
            print("Startup gap, paired builds and recovery verified. No installation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("review", "enable", "verify", "rollback"))
    parser.add_argument("builds", nargs="*", type=Path)
    version = parser.add_mutually_exclusive_group()
    version.add_argument("--registry", action="store_true", help="One-pass helpers after a recorded Clean timeout")
    version.add_argument("--resample", action="store_true", help="Bounded sampling after a plain configuration stop")
    version.add_argument("--login", action="store_true", help="Update inactive daily helpers from a healthy Port boot")
    args = parser.parse_args()
    try:
        run(args.action, args.builds, registry=args.registry, resample=args.resample, login=args.login)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
