"""File-only repair for the recorded stopped plain boot. Never restart launchd services."""
import argparse
import fcntl
from hashlib import sha256
import os
from pathlib import Path
import re
import stat
import subprocess
from uuid import UUID

import boot_bluetooth as bluetooth
import boot_power as power
from fusion_state import require
import stage_mesh as mesh
import station_update as station
from verify_recovery import digest

JOBS = ((power, power.SECOND, power.HELPER.with_name("boot-power-v2")),
        (bluetooth, bluetooth.FIRST, bluetooth.HELPER.with_name("boot-bluetooth-v1")))
WAKE_PINS = {power: power.THIRD, bluetooth: bluetooth.SECOND}
FLOW_PINS = {power: power.FLOW_PIN, bluetooth: bluetooth.FLOW_PIN}
REPLY_PINS = {power: power.REPLY_PIN, bluetooth: bluetooth.REPLY_PIN}
BURST_PINS = {power: power.BURST_PIN, bluetooth: bluetooth.BURST_PIN}
SEND_PINS = {power: power.SEND_PIN, bluetooth: bluetooth.SEND_PIN}
NEAR_PINS = {power: power.NEAR_PIN, bluetooth: bluetooth.NEAR_PIN}
WAVE_PINS = {power: power.WAVE_PIN, bluetooth: bluetooth.WAVE_PIN}
CARRY_PINS = {power: power.CARRY_PIN, bluetooth: bluetooth.CARRY_PIN}
SIGNAL_PINS = {power: power.SIGNAL_PIN, bluetooth: bluetooth.SIGNAL_PIN}
RETRY_PINS = {power: power.RETRY_PIN, bluetooth: bluetooth.RETRY_PIN}
RECEIPT_PINS = {power: power.RECEIPT_PIN, bluetooth: bluetooth.RECEIPT_PIN}
PULSE_PINS = {power: power.PULSE_PIN, bluetooth: bluetooth.PULSE_PIN}
WAIT = re.compile(rb"Orchard normal: waiting before firmware: registryChanged, console=user, uptime=([0-9]{1,9})s")
STOP = re.compile(rb"Orchard normal: stopped: deadline\. No retry\., console=user, uptime=([0-9]{1,9})s")


def deadline(tail):
    # Only an uninterrupted series of user-owned pre-firmware samples. A
    # prior command, different console or later log message is not evidence.
    lines = tail.split(b"\n")
    if len(lines) < 4 or lines[-1]:
        return False
    end = STOP.fullmatch(lines[-2])
    if not end:
        return False
    last = int(end[1])
    for count, row in enumerate(reversed(lines[:-2])):
        start = station.CLAIM.fullmatch(row)
        if start:
            return (count > 0 and start[1] == b"user" and int(start[2]) <= last and
                    30 <= int(end[1]) - int(start[2]) <= 180)
        wait = WAIT.fullmatch(row)
        if not wait or int(wait[1]) > last:
            return False
        last = int(wait[1])
    return False


def stopped():
    defaults = mesh.defaults
    data = station.report()
    boot = UUID(str(data["boot_session"]))
    require(boot.int and data.get("macos_build") == "24G720" and data.get("ac_power") is True and
            station.startup_profile(data) == "normal" and data.get("marvell_controller_attached") is True and
            data.get("marvell_interface_published") is False and data.get("marvell_bluetooth_usb") is False and
            not data.get("compute_trial") and not data.get("fusion_trial"), "Need the stopped plain boot")
    tail, identity = station.claim_tail(data["boot_session"])
    require(deadline(tail) and station.radio_job(stopped=True) and station.route_present() and
            station.trusted(station.RADIO/station.SCRIPT, station.COMBO_SCRIPT),
            "Missing a stopped, pre-firmware registration window or independent network")
    loaded = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     stderr=subprocess.DEVNULL, timeout=15, text=True)
    require(mesh.bt.plugin_loaded(loaded) and loaded.count(" " + mesh.bt.COMPOSITE + " (1.2) ") == 1
            and not any(defaults.bluetooth_health.crash_count(boot)) and not os.path.lexists("/private/etc/bluetool"),
            "Unexpected USB stack, temporary setting or reported bus error")
    require(defaults.menu(start=True) and defaults.login_power() is not False and defaults.touch()
            and defaults.camera_job() and defaults.verify_stream_release(defaults.PASSIVE_RELEASES),
            "Check camera, touch and automatic Wi-Fi services")
    return identity


def installed(job, pin):
    for path in (job.HELPER, job.JOB):
        for parent in path.parents:
            info = parent.lstat()
            require(stat.S_ISDIR(info.st_mode) and not info.st_uid and not info.st_mode & 0o022,
                    "Unexpected startup folder")
    power.verify(job.JOB, sha256(job.job()).hexdigest(), 0o644)
    power.verify(job.HELPER, pin, 0o755)
    station.signed(job.HELPER)


def ready():
    active = {name: digest(station.RADIO / name) for name in station.DIRECT.new}
    if active == station.DIRECT.new:
        station.installed(station.DIRECT)
        for name, pin in station.SNAPSHOT.old.items():
            backup = station.RADIO / (name + station.SNAPSHOT.suffix)
            require(station.trusted(backup, pin), "Changed login fallback")
            station.signed(backup)
    else:
        station.installed(station.SNAPSHOT)
    # Join keeps Wake as the fallback. Refuse an incomplete pair.
    pins = {job: digest(job.HELPER) for job in WAKE_PINS}
    require(pins in (WAKE_PINS, {job: job.PIN for job in WAKE_PINS}, FLOW_PINS, REPLY_PINS, BURST_PINS, SEND_PINS, NEAR_PINS, WAVE_PINS, CARRY_PINS, SIGNAL_PINS, RETRY_PINS, PULSE_PINS, RECEIPT_PINS), "Mixed startup helpers")
    for job, old, backup in JOBS:
        installed(job, pins[job])
        power.verify(backup, old, 0o755)
        station.signed(backup)
    require(mesh.defaults.menu(wake=True) and mesh.defaults.login_power() is not False and
            mesh.defaults.camera_job() and mesh.defaults.touch() and
            mesh.defaults.verify_stream_release(mesh.defaults.PASSIVE_RELEASES),
            "Incomplete Wake files or an explicit Wi-Fi opt-out")


def candidate(job, path, *, pin=None):
    source = path.absolute()
    require(source.name == job.HELPER.name and source.resolve(strict=True) == source and
            source.is_relative_to(station.ROOT/"build") and source.stat().st_nlink == 1 and
            source.is_file() and digest(source) == (pin or job.PIN), "Unreviewed power or Bluetooth file")
    station.signed(source)
    return source


def menu_state():
    path, data = mesh.update_menu.existing()
    backup = path.with_name("OrchardWiFi.previous-" + mesh.defaults.START_MENU[:16])
    return sha256(data).hexdigest(), backup


def restore():
    # Roll back only exact known files, including an interrupted partial upgrade.
    current, prior = menu_state()
    if current != mesh.defaults.START_MENU:
        require(current == mesh.defaults.WAKE_MENU and
                sha256(mesh.update_menu.verify(prior)).hexdigest() == mesh.defaults.START_MENU,
                "Unknown menu or menu backup")
    changes = []
    for job, old, backup in JOBS:
        if digest(job.HELPER) == old:
            installed(job, old)
            continue
        installed(job, WAKE_PINS[job])
        power.verify(backup, old, 0o755)
        station.signed(backup)
        changes.append((job, old, backup))
    station.restore(station.SNAPSHOT)
    for job, old, backup in reversed(changes):
        power.swap(backup, WAKE_PINS[job], old, target=job.HELPER)
        installed(job, old)
    if current != mesh.defaults.START_MENU:
        mesh.update_menu.install(prior, restart=False)
    require(menu_state()[0] == mesh.defaults.START_MENU, "Menu rollback failed")
    station.installed(station.LOGIN)


def update(sources, services, menu, recheck):
    recheck()
    for job, old, backup in JOBS:
        installed(job, old)
        if not os.path.lexists(backup):
            bluetooth.publish(job.HELPER, (backup, old, 0o755))
        power.verify(backup, old, 0o755)
        station.signed(backup)
    try:
        station.install(sources, recheck, station.SNAPSHOT)
        for job, old, _ in JOBS:
            power.swap(services[job], old, WAKE_PINS[job], target=job.HELPER)
            installed(job, WAKE_PINS[job])
        require(menu_state()[0] == mesh.defaults.START_MENU, "Concurrent menu update")
        mesh.update_menu.install(menu, restart=False)
        ready()
        recheck()
    except BaseException:
        restore()
        raise


def prepare(action, builds):
    import stage_wake
    stage_wake.main("private")
    require(len(builds) == 6, "Supply four station builds, boot-power and boot-bluetooth")
    sources = station.candidates(builds[:4], station.SNAPSHOT)
    services = {job: candidate(job, path, pin=WAKE_PINS[job]) for (job, _, _), path in zip(JOBS, builds[4:])}
    menu = stage_wake.helper("OrchardWiFi")
    require(menu_state()[0] == mesh.defaults.START_MENU and
            sha256(mesh.update_menu.verify(menu)).hexdigest() == mesh.defaults.WAKE_MENU, "Unexpected menu")
    for job, old, backup in JOBS:
        installed(job, old)
        if os.path.lexists(backup):
            power.verify(backup, old, 0o755)
    station.installed(station.LOGIN)
    station.originals(save=False, revision=station.SNAPSHOT)
    identity = stopped()
    pair = mesh.stage_clean.paired()
    usb = pair[0][0]
    mesh.stage_clean.verify_inputs(*pair[0])
    mesh.defaults.check_usb(usb, recommend=False)
    mesh.lease.checked_entry(usb, mesh.HOST, mesh.inventory(mesh.HOST.profile), mesh.check_host)
    recovery = station.verify_kit(usb/"SB2")

    def recheck():
        require(stopped() == identity and mesh.stage_clean.paired() == pair and
                station.verify_kit(usb/"SB2") == recovery, "Startup evidence or recovery changed")
        probe = sources["normal-boot"]
        require(digest(probe) == station.SNAPSHOT.new[probe.name], "Changed station checker")
        subprocess.run([probe, "--check-attached"], check=True, timeout=25)

    if action == "enable":
        update(sources, services, menu, recheck)
        print("Next-boot files and backups verified. No job reload, firmware request or reboot.")
    else:
        recheck()
        print("Stopped startup, candidates, Host and recovery verified. No installation.")


def run(action, builds):
    require(os.getuid() == os.geteuid() != 0 and os.stat("/dev/console").st_uid == os.getuid() and
            action in ("review", "enable", "verify", "restore") and
            bool(builds) == (action in ("review", "enable")), "Use the signed-in desktop account")
    require(not station.RADIO_JOB.is_symlink() and station.RADIO_JOB.stat().st_uid == 0, "Unexpected radio job")
    with station.RADIO_JOB.open("rb") as job:
        fcntl.flock(job, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if action == "restore":
            restore()
            print("Previous helpers restored for next startup.")
        elif action == "verify":
            ready()
            print("Wake startup files verified. Not a live radio check.")
        else:
            prepare(action, builds)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("review", "enable", "verify", "restore"))
    parser.add_argument("builds", nargs="*", type=Path)
    args = parser.parse_args()
    run(args.action, args.builds)
