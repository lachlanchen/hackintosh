"""File-only updates from Flow through Pulse. No launch, controller action, or authorization for live tests."""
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
BURST_JOBS = ((power, power.HELPER.with_name("boot-power-v6")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v5")))
SEND_JOBS = ((power, power.HELPER.with_name("boot-power-v7")),
             (bt, bt.HELPER.with_name("boot-bluetooth-v6")))
NEAR_JOBS = ((power, power.HELPER.with_name("boot-power-v8")),
             (bt, bt.HELPER.with_name("boot-bluetooth-v7")))
WAVE_JOBS = ((power, power.HELPER.with_name("boot-power-v9")),
             (bt, bt.HELPER.with_name("boot-bluetooth-v8")))
CARRY_JOBS = ((power, power.HELPER.with_name("boot-power-v10")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v9")))
SIGNAL_JOBS = ((power, power.HELPER.with_name("boot-power-v11")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v10")))
RETRY_JOBS = ((power, power.HELPER.with_name("boot-power-v12")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v11")))
RECEIPT_JOBS = ((power, power.HELPER.with_name("boot-power-v14")),
                (bt, bt.HELPER.with_name("boot-bluetooth-v13")))
PULSE_JOBS = ((power, power.HELPER.with_name("boot-power-v13")),
              (bt, bt.HELPER.with_name("boot-bluetooth-v12")))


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


def transitions():
    return (
        ([(job, file, job.PIN, job.FLOW_PIN) for job, file in JOBS],
         defaults.JOIN_MENU, defaults.FLOW_MENU),
        ([(job, file, job.FLOW_PIN, job.REPLY_PIN) for job, file in REPLY_JOBS],
         defaults.FLOW_MENU, defaults.REPLY_MENU),
        ([(job, file, job.REPLY_PIN, job.BURST_PIN) for job, file in BURST_JOBS],
         defaults.REPLY_MENU, defaults.BURST_MENU),
        ([(job, file, job.BURST_PIN, job.SEND_PIN) for job, file in SEND_JOBS],
         defaults.BURST_MENU, defaults.SEND_MENU),
        ([(job, file, job.SEND_PIN, job.NEAR_PIN) for job, file in NEAR_JOBS],
         defaults.SEND_MENU, defaults.NEAR_MENU),
        ([(job, file, job.NEAR_PIN, job.WAVE_PIN) for job, file in WAVE_JOBS],
         defaults.NEAR_MENU, defaults.WAVE_MENU),
        ([(job, file, job.WAVE_PIN, job.CARRY_PIN) for job, file in CARRY_JOBS],
         defaults.WAVE_MENU, defaults.CARRY_MENU),
        ([(job, file, job.CARRY_PIN, job.SIGNAL_PIN) for job, file in SIGNAL_JOBS],
         defaults.CARRY_MENU, defaults.SIGNAL_MENU),
        ([(job, file, job.SIGNAL_PIN, job.RETRY_PIN) for job, file in RETRY_JOBS],
         defaults.SIGNAL_MENU, defaults.RETRY_MENU),
        ([(job, file, job.RETRY_PIN, job.PULSE_PIN) for job, file in PULSE_JOBS],
         defaults.RETRY_MENU, defaults.PULSE_MENU),
        ([(job, file, job.PULSE_PIN, job.RECEIPT_PIN) for job, file in RECEIPT_JOBS],
         defaults.PULSE_MENU, defaults.RECEIPT_MENU),
    )


def transition(reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    require(sum((reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)) <= 1, "Select one upgrade pair")
    return transitions()[10 if receipt else 9 if pulse else 8 if retry else 7 if signal else 6 if carry else 5 if wave else 4 if near else 3 if send else 2 if burst else 1 if reply else 0]


def backup_menu(path, pin):
    return path.with_name("OrchardWiFi.previous-" + pin[:16])


def ready(*, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    wake.ready()
    archives()
    active, old = menu_state()
    chain = transitions()
    menus = [target for _, _, target in chain]
    required = transition(reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)[2]
    require(active in menus[menus.index(required):], "Unexpected menu revision")
    # Verify each earlier menu and both signed job backups, not only the
    # most recent pair. Never mix a power helper with a different BT pair.
    for rows, previous, target in chain:
        stored = backup_menu(old, previous)
        require(sha256(menu.verify(stored)).hexdigest() == previous, "Missing prior menu backup")
        for job, backup, before, after in rows:
            power.verify(backup, before, 0o755)
            station.signed(backup)
            if target == active:
                wake.installed(job, after)
        if target == active:
            return
    raise ValueError("No confirmed startup set")


def reply_ready():
    ready(reply=True)


def restore(*, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    rows, before, after = transition(reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)
    active, old = menu_state()
    if reply or burst or send or near or wave or carry or signal or retry or pulse or receipt:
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


def replace(sources, candidate, guard, *, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    rows, before, _ = transition(reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)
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
        ready(reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        guard()
    except BaseException:
        restore(reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        raise


def update(builds, *, write, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    if receipt:
        stage, base, check = reply_stage, mesh.PULSE, mesh.check_pulse
    elif pulse:
        stage, base, check = reply_stage, mesh.RETRY, mesh.check_retry
    elif retry:
        stage, base, check = reply_stage, mesh.SIGNAL, mesh.check_signal
    elif signal:
        stage, base, check = reply_stage, mesh.CARRY, mesh.check_carry
    elif carry:
        stage, base, check = reply_stage, mesh.WAVE, mesh.check_wave
    elif wave:
        stage, base, check = reply_stage, mesh.NEAR, mesh.check_near
    elif near:
        stage, base, check = reply_stage, mesh.SEND, mesh.check_send
    elif send:
        stage, base, check = reply_stage, mesh.BURST, mesh.check_burst
    elif burst:
        stage, base, check = reply_stage, mesh.REPLY, mesh.check_reply
    elif reply:
        stage, base, check = reply_stage, mesh.FLOW, mesh.check_flow
    else:
        stage, base, check = flow, mesh.JOIN, mesh.check_join
    options = {"receipt": True} if receipt else {"pulse": True} if pulse else {"retry": True} if retry else {"signal": True} if signal else {"carry": True} if carry else {"wave": True} if wave else {"near": True} if near else {"send": True} if send else {"burst": True} if burst else {}
    rows, previous_menu, current_menu = transition(reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)
    stage.main("private", **options)
    prior.ready()
    require(len(builds) == len(rows) and menu_state()[0] == previous_menu,
            "Need two new builds and the preceding installed desktop")
    sources = {}
    for (job, backup, previous, current), path in zip(rows, builds):
        sources[job] = wake.candidate(job, path, pin=current)
        if os.path.lexists(backup):
            power.verify(backup, previous, 0o755)
            station.signed(backup)
    candidate = stage.helper("OrchardWiFi", **options)
    require(sha256(menu.verify(candidate)).hexdigest() == current_menu, "Unexpected menu build")
    before = live()
    pair = mesh.stage_clean.paired()
    mesh.stage_clean.verify_inputs(*pair[0])
    mesh.lease.checked_entry(pair[0][0], base, mesh.inventory(base.profile), check)

    def guard():
        require(stage.helper("OrchardWiFi", **options) == candidate and live() == before and
                mesh.stage_clean.paired() == pair, "Devices, desktop or recovery changed")

    if write:
        replace(sources, candidate, guard, reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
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


def run(action, builds, *, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    transition(reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)
    require(not (reply or burst or send or near or wave or carry or signal or retry or pulse or receipt) or action in ("review", "upgrade", "verify", "restore"), "Not a profile action")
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
            require(reply or burst or send or near or wave or carry or signal or retry or pulse or receipt or not any(digest(station.RADIO/name) == pin for name, pin in station.DIRECT.new.items()),
                    "Undo direct station helpers before rolling back Flow")
            tools_intact()
            quiet_jobs()
            restore(reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        elif action == "verify":
            ready(reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
        else:
            update(builds, write=action == "upgrade", reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
    print(f"{'Receipt' if receipt else 'Pulse' if pulse else 'Retry' if retry else 'Signal' if signal else 'Carry' if carry else 'Wave' if wave else 'Near' if near else 'Send' if send else 'Burst' if burst else 'Reply' if reply else 'Flow'} {action} complete. No service restart, firmware action or boot selection.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=ACTIONS)
    parser.add_argument("builds", nargs="*", type=Path)
    release = parser.add_mutually_exclusive_group()
    release.add_argument("--wave", action="store_true", help="select Near to Wave as the update pair")
    release.add_argument("--carry", action="store_true", help="select Wave to Carry as the update pair")
    release.add_argument("--receipt", action="store_true", help="select Pulse to Receipt as the update pair")
    release.add_argument("--pulse", action="store_true", help="select Retry to Pulse as the update pair")
    release.add_argument("--retry", action="store_true", help="select Signal to Retry as the update pair")
    release.add_argument("--signal", action="store_true", help="select Carry to Signal as the update pair")
    release.add_argument("--near", action="store_true", help="select Send to Near as the update pair")
    release.add_argument("--send", action="store_true", help="select Burst to Send as the update pair")
    release.add_argument("--burst", action="store_true", help="select Reply to Burst as the update pair")
    release.add_argument("--reply", action="store_true", help="select Flow to Reply as the update pair")
    args = parser.parse_args()
    run(args.action, args.builds, reply=args.reply, burst=args.burst, send=args.send, near=args.near, wave=args.wave, carry=args.carry, signal=args.signal, retry=args.retry, pulse=args.pulse, receipt=args.receipt)
