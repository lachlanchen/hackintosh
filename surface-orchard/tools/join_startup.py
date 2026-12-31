"""Install the exact Join clients for next boot without touching running services."""
import argparse
import fcntl
from hashlib import sha256
import os
from pathlib import Path

import check_airdrop as air
import check_restart
import fusion_state as state
from fusion_state import require
import independent_infrared as ir
import stage_join as join
import wake_startup as wake
from verify_recovery import digest

power, bt, station = wake.power, wake.bluetooth, wake.station
mesh = join.mesh
defaults, menu = mesh.defaults, mesh.update_menu
JOBS = ((power, power.THIRD, power.HELPER.with_name("boot-power-v3")),
        (bt, bt.SECOND, bt.HELPER.with_name("boot-bluetooth-v2")))


def live():
    # The previous one-shot requests can have retired. Check the healthy
    # daily components, never demand that a peer or a GTX be started.
    data = defaults.report()
    status = ir.snapshot()
    require(state.automatic_profile(data) == "wake.cfg" and data.get("ac_power") is True and
            check_restart.route_present() and status and data.get("boot_session") == status[0] and
            data.get("auto_camera") == status[1] and status[2] in (state.IDLE, ir.CANCELLED, ir.DONE),
            "Use a healthy Wake desktop on AC with independent network and no open camera")
    devices = ir.camera.registry("-c", "MarvellW8897Controller", 6)
    port = air.linked_port(devices)
    require(port and state.station_matches(data, devices), "Unconfirmed Wake Wi-Fi link")
    return status, port, bt.confirmed()


def menu_state():
    path, data = menu.existing()
    return sha256(data).hexdigest(), path.with_name("OrchardWiFi.previous-" + defaults.WAKE_MENU[:16])


def ready():
    if menu_state()[0] in (defaults.FLOW_MENU, defaults.REPLY_MENU, defaults.BURST_MENU, defaults.SEND_MENU, defaults.NEAR_MENU, defaults.WAVE_MENU, defaults.CARRY_MENU, defaults.SIGNAL_MENU, defaults.RETRY_MENU, defaults.PULSE_MENU, defaults.RECEIPT_MENU):
        import flow_startup
        return flow_startup.ready()
    wake.ready()
    for job, old, backup in JOBS:
        wake.installed(job, job.PIN)
        power.verify(backup, old, 0o755)
        station.signed(backup)
    active, prior = menu_state()
    require(active == defaults.JOIN_MENU and sha256(menu.verify(prior)).hexdigest() == defaults.WAKE_MENU,
            "Need the reviewed Join menu and Wake backup")


def restore():
    # Precheck the entire set before rolling back even one component.
    active, prior = menu_state()
    if active != defaults.WAKE_MENU:
        require(active == defaults.JOIN_MENU and sha256(menu.verify(prior)).hexdigest() == defaults.WAKE_MENU,
                "Unexpected menu or missing Wake backup")
    changes = []
    for job, old, backup in JOBS:
        if digest(job.HELPER) == old:
            wake.installed(job, old)
            continue
        wake.installed(job, job.PIN)
        power.verify(backup, old, 0o755)
        station.signed(backup)
        changes.append(job)
    if active != defaults.WAKE_MENU:
        menu.install(prior, restart=False)
    for job in reversed(changes):
        job.run("restore")
    require(menu_state()[0] == defaults.WAKE_MENU, "Menu rollback incomplete")
    wake.ready()


def replace(sources, candidate, guard):
    guard()
    try:
        for job, _, _ in JOBS:
            job.run("upgrade", sources[job])
        require(menu_state()[0] == defaults.WAKE_MENU, "Concurrent menu change")
        menu.install(candidate, restart=False)
        ready()
        guard()
    except BaseException:
        restore()
        raise


def update(action, builds):
    join.main("private")
    wake.ready()
    require(len(builds) == len(JOBS) and menu_state()[0] == defaults.WAKE_MENU,
            "Need two new builds and the current Wake menu")
    sources = {}
    for (job, old, backup), path in zip(JOBS, builds):
        wake.installed(job, old)
        if os.path.lexists(backup):
            power.verify(backup, old, 0o755)
            station.signed(backup)
        sources[job] = wake.candidate(job, path)
    current = live()
    pair = mesh.stage_clean.paired()
    mounts = pair[0]
    mesh.stage_clean.verify_inputs(*mounts)
    mesh.lease.checked_entry(mounts[0], mesh.WAKE, mesh.inventory(mesh.WAKE.profile), mesh.check_wake)
    candidate = join.helper("OrchardWiFi")

    def guard():
        require(join.helper("OrchardWiFi") == candidate and live() == current and
                mesh.stage_clean.paired() == pair, "Devices, desktop or recovery changed")

    if action == "upgrade":
        replace(sources, candidate, guard)
    else:
        guard()


def run(action, builds):
    require(os.getuid() == os.geteuid() != 0 and os.stat("/dev/console").st_uid == os.getuid() and
            action in ("review", "upgrade", "verify", "restore") and
            bool(builds) == (action in ("review", "upgrade")), "Use the signed-in desktop account")
    require(not station.RADIO_JOB.is_symlink() and station.RADIO_JOB.stat().st_uid == 0, "Unexpected radio job")
    with station.RADIO_JOB.open("rb") as job:
        fcntl.flock(job, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if action == "restore":
            restore()
        elif action == "verify":
            ready()
        else:
            update(action, builds)
    print(f"Join {action} complete. No service restart, power request or boot selection.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("review", "upgrade", "verify", "restore"))
    parser.add_argument("builds", nargs="*", type=Path)
    args = parser.parse_args()
    run(args.action, args.builds)
