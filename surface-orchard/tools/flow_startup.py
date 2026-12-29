"""File-only updates for Flow and Reply. No launch, controller action, or authorization for live tests."""
import argparse
import fcntl
from hashlib import sha256
import os
from pathlib import Path
import subprocess
from uuid import UUID

import bluetooth_health
import camera_runtime
import check_airdrop
import check_bluetooth
from fusion_state import require
import join_startup as prior
import stage_flow as flow
import stage_reply as reply_stage
from verify_recovery import digest

power, bt, station, wake = prior.power, prior.bt, prior.station, prior.wake
mesh, menu, defaults = flow.mesh, prior.menu, prior.defaults
JOBS = ((power, power.HELPER.with_name("boot-power-v4")),
        (bt, bt.HELPER.with_name("boot-bluetooth-v3")))
REPLY_JOBS = ((power, power.HELPER.with_name("boot-power-v5")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v4")))


def tools_intact():
    # Verify the file tools separately. Do not query, restart, sign or
    # treat the legacy plain-boot Bluetooth daemon as a trusted client.
    for path in ("/usr/bin/codesign", "/usr/bin/install", "/bin/mv", "/bin/rm", "/sbin/mount",
                 "/sbin/umount", "/usr/sbin/BlueTool", "/usr/libexec/airportd",
                 "/usr/libexec/sharingd", "/usr/libexec/gamecontrollerd"):
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", "--all-architectures",
                        "-R=anchor apple", path], check=True, timeout=15, stdin=subprocess.DEVNULL)


def quiet_jobs():
    disabled = subprocess.check_output(["/bin/launchctl", "print-disabled", "system"], timeout=8).decode()
    for job, _ in JOBS:
        require(job.LABEL not in disabled and
                subprocess.run(["/usr/bin/pgrep", "-x", job.HELPER.name], capture_output=True,
                               timeout=5).returncode == 1, "A startup job is active or overridden")


def plain(data):
    session = data["boot_session"]
    boot = UUID(str(session))
    require(boot.int and not data.get("compute_trial") and not data.get("fusion_trial") and
            station.startup_profile(data) == "normal" and data.get("marvell_interface_published") is True
            and data.get("marvell_controller_attached") is True and data.get("marvell_bluetooth_usb") is True,
            "Need a published plain station")
    tail, claim = station.claim_tail(session)
    require(station.publication_timing(tail) and station.radio_job() and
            station.trusted(station.RADIO/station.SCRIPT, station.COMBO_SCRIPT), "No complete plain startup")
    loaded = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     stderr=subprocess.DEVNULL, timeout=15, text=True)
    require(mesh.bt.plugin_loaded(loaded) and loaded.count(" " + mesh.bt.COMPOSITE + " (1.2) ") == 1
            and not os.path.lexists("/private/etc/bluetool"), "Unexpected legacy USB stack")
    require(not any(bluetooth_health.crash_count(boot)) and not bluetooth_health.other_pageins(boot),
            "Bus error or APFS failure on this boot")
    service = check_bluetooth.parse(subprocess.check_output(
        ["/bin/launchctl", "print", "system/com.apple.bluetoothd"], timeout=8).decode())
    require(service.running and service.pid > 1 and check_bluetooth.hci_connected(),
            "Need the existing USB transport and a running service")
    signature = bluetooth_health.signature()
    require(signature in ("valid", "invalid"), "No Apple Bluetooth signature result")
    if signature == "invalid":
        print("Plain Bluetooth signature invalid. Offline files only. Do not run hardware trials.")
    build = camera_runtime.release_build(camera_runtime.EXT)
    camera_runtime.camera_state(data, build, build)
    return claim, service, signature


def live():
    """A consistency fence for updating dormant files, never a hardware-test permit."""
    tools_intact()
    quiet_jobs()
    data = defaults.report()
    require(data.get("macos_build") == "24G720" and data.get("ac_power") is True and station.route_present(),
            "Need 24G720, AC and the separate primary route")
    port = check_airdrop.linked_port(camera_runtime.registry("-c", "MarvellW8897Controller", 6))
    require(port, "No active Marvell link")
    return plain(data), port


def menu_state():
    path, data = menu.existing()
    return sha256(data).hexdigest(), path.with_name("OrchardWiFi.previous-" + defaults.JOIN_MENU[:16])


def archives():
    _, old = prior.menu_state()
    require(sha256(menu.verify(old)).hexdigest() == defaults.WAKE_MENU, "Unexpected Wake menu archive")
    for _, pin, backup in prior.JOBS:
        power.verify(backup, pin, 0o755)
        station.signed(backup)


def transition(reply):
    if reply:
        rows = [(job, backup, job.FLOW_PIN, job.REPLY_PIN) for job, backup in REPLY_JOBS]
        return rows, defaults.FLOW_MENU, defaults.REPLY_MENU
    rows = [(job, backup, job.PIN, job.FLOW_PIN) for job, backup in JOBS]
    return rows, defaults.JOIN_MENU, defaults.FLOW_MENU


def backup_menu(path, pin):
    return path.with_name("OrchardWiFi.previous-" + pin[:16])


def ready(*, reply=False):
    wake.ready()
    archives()
    active, old = menu_state()
    require(active == defaults.REPLY_MENU or (not reply and active == defaults.FLOW_MENU),
            "Unexpected menu revision")
    require(sha256(menu.verify(old)).hexdigest() == defaults.JOIN_MENU, "Missing Join menu backup")
    for job, backup in JOBS:
        power.verify(backup, job.PIN, 0o755)
        station.signed(backup)
    if active == defaults.REPLY_MENU:
        require(sha256(menu.verify(backup_menu(old, defaults.FLOW_MENU))).hexdigest() == defaults.FLOW_MENU,
                "Missing Flow menu backup")
        for job, backup in REPLY_JOBS:
            wake.installed(job, job.REPLY_PIN)
            power.verify(backup, job.FLOW_PIN, 0o755)
            station.signed(backup)
    else:
        for job, _ in JOBS:
            wake.installed(job, job.FLOW_PIN)


def reply_ready():
    ready(reply=True)


def restore(*, reply=False):
    rows, before, after = transition(reply)
    active, old = menu_state()
    if reply:
        old = backup_menu(old, before)
    require(active == before or
            (active == after and sha256(menu.verify(old)).hexdigest() == before),
            "Unknown desktop menu or backup")
    changes = []
    for job, backup, previous, current in rows:
        if digest(job.HELPER) == previous:
            wake.installed(job, previous)
            continue
        wake.installed(job, current)
        power.verify(backup, previous, 0o755)
        station.signed(backup)
        changes.append((job, backup, previous, current))
    if active != before:
        menu.install(old, restart=False)
    for job, backup, previous, current in reversed(changes):
        power.swap(backup, current, previous, target=job.HELPER)
    require(menu_state()[0] == before, "Menu rollback incomplete")
    prior.ready()


def replace(sources, candidate, guard, *, reply=False):
    rows, before, _ = transition(reply)
    guard()
    for job, backup, previous, _ in rows:
        wake.installed(job, previous)
        if not os.path.lexists(backup):
            bt.publish(job.HELPER, (backup, previous, 0o755))
        power.verify(backup, previous, 0o755)
        station.signed(backup)
    try:
        for job, _, previous, current in rows:
            power.swap(sources[job], previous, current, target=job.HELPER)
            wake.installed(job, current)
        require(menu_state()[0] == before, "Concurrent menu change")
        menu.install(candidate, restart=False)
        if reply:
            reply_ready()
        else:
            ready()
        guard()
    except BaseException:
        restore(reply=reply)
        raise


def update(builds, *, write, reply=False):
    stage, base, check = ((reply_stage, mesh.FLOW, mesh.check_flow) if reply
                          else (flow, mesh.JOIN, mesh.check_join))
    rows, previous_menu, current_menu = transition(reply)
    stage.main("private")
    prior.ready()
    require(len(builds) == len(rows) and menu_state()[0] == previous_menu,
            "Need two new builds and the preceding installed desktop")
    sources = {}
    for (job, backup, previous, current), path in zip(rows, builds):
        sources[job] = wake.candidate(job, path, pin=current)
        if os.path.lexists(backup):
            power.verify(backup, previous, 0o755)
            station.signed(backup)
    candidate = stage.helper("OrchardWiFi")
    require(sha256(menu.verify(candidate)).hexdigest() == current_menu, "Unexpected menu build")
    before = live()
    pair = mesh.stage_clean.paired()
    mesh.stage_clean.verify_inputs(*pair[0])
    mesh.lease.checked_entry(pair[0][0], base, mesh.inventory(base.profile), check)

    def guard():
        require(stage.helper("OrchardWiFi") == candidate and live() == before and
                mesh.stage_clean.paired() == pair, "Devices, desktop or recovery changed")

    if write:
        replace(sources, candidate, guard, reply=reply)
    else:
        guard()


def direct(builds, *, write):
    sources = station.candidates(builds, station.DIRECT)
    station.installed(station.SNAPSHOT)
    station.originals(save=False, revision=station.DIRECT)
    ready()
    before = live()
    pair = mesh.stage_clean.paired()
    mesh.stage_clean.verify_inputs(*pair[0])
    mesh.lease.checked_entry(pair[0][0], mesh.FLOW, mesh.inventory(mesh.FLOW.profile), mesh.check_flow)

    def guard():
        require(live() == before and mesh.stage_clean.paired() == pair,
                "Devices, desktop or recovery changed")
        ready()

    if write:
        station.install(sources, guard, station.DIRECT)
    else:
        guard()


def undo_direct():
    tools_intact()
    quiet_jobs()
    # The usual joint file check rejects a half-installed pair. Check each
    # process separately, then let restore validate both files and backups.
    for name in station.DIRECT.new:
        require(subprocess.run(["/usr/bin/pgrep", "-x", name], capture_output=True,
                               timeout=5).returncode == 1, "A station helper is active")
    station.restore(station.DIRECT)
    station.installed(station.SNAPSHOT)


ACTIONS = ("review", "upgrade", "verify", "restore", "review-direct", "install-direct", "undo-direct")


def run(action, builds, *, reply=False):
    require(not reply or action in ("review", "upgrade", "verify", "restore"), "Not a Reply action")
    require(os.getuid() == os.geteuid() != 0 and os.stat("/dev/console").st_uid == os.getuid() and
            action in ACTIONS and bool(builds) == (action in ("review", "upgrade", "review-direct", "install-direct")),
            "Use the signed-in desktop account")
    require(not station.RADIO_JOB.is_symlink() and station.RADIO_JOB.stat().st_uid == 0, "Unexpected radio job")
    with station.RADIO_JOB.open("rb") as job:
        fcntl.flock(job, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if action == "undo-direct":
            undo_direct()
        elif action in ("review-direct", "install-direct"):
            direct(builds, write=action == "install-direct")
        elif action == "restore":
            require(reply or not any(digest(station.RADIO/name) == pin for name, pin in station.DIRECT.new.items()),
                    "Undo direct station helpers before rolling back Flow")
            tools_intact()
            quiet_jobs()
            restore(reply=reply)
        elif action == "verify":
            ready(reply=reply)
        else:
            update(builds, write=action == "upgrade", reply=reply)
    print(f"{'Reply' if reply else 'Flow'} {action} complete. No service restart, firmware action or boot selection.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=ACTIONS)
    parser.add_argument("builds", nargs="*", type=Path)
    parser.add_argument("--reply", action="store_true", help="select Flow to Reply as the update pair")
    args = parser.parse_args()
    run(args.action, args.builds, reply=args.reply)
