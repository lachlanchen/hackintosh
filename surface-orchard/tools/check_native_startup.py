"""Separate a marked boot, startup attempt and working first join. No driver requests."""
from pathlib import Path
import os
import re
import stat
import subprocess
from uuid import UUID

from bluetooth_health import profiler_ready
from check_airdrop import bluetooth_ready, linked_port
from check_bluetooth import hci_connected
from check_restart import route_present
from check_startup import agent, camera_job, radio_job
from check_station import connection, default_port, ipv4, join_generation
from native_startup import COMBO_SCRIPT, NATIVE_SCRIPT, NORMAL_SCRIPT, RADIO, SCRIPT, trusted
from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED, registry, report
from stage_native import NORMAL_START, START
from trial_devices import station_phase


def token(session):
    name = "/private/var/run/orchard-station-" + str(UUID(session)).upper()
    try:
        f = Path(name).lstat()
    except FileNotFoundError:
        return False
    return (stat.S_ISREG(f.st_mode) and f.st_uid == 0 and f.st_nlink == 1 and
            stat.S_IMODE(f.st_mode) == 0o600 and f.st_size == 0)


def selected(data, radios, *, normal=False):
    required, forbidden = (NORMAL_START, START) if normal else (START, NORMAL_START)
    camera = data.get("front_camera_trial") or {}
    return (len(radios) == 1 and radios[0].get(required) == b"\x0c" and forbidden not in radios[0] and
            data.get("macos_build") == "24G720" and "lab_trial" in data and data["lab_trial"] is None and
            data.get("marvell_build") == "native-binding-trial" and data.get("native_revision") == "binding-12" and
            data.get("legacy_camera_kext_loaded") is False and camera.get("scene_build") == DUAL_VIDEO and
            camera.get("front_scene") == SCENE_ATTACHED and camera.get("front_field") == "full" and
            "infrared_id" not in camera and data.get("intel_accelerator_attached") is True)


def startup_profile(data):
    """A hint for the generic report. The selected audit repeats the check."""
    roots = registry("-k", "orchard,native-wifi-trial", 3)
    if selected(data, roots, normal=True):
        return "normal"
    if selected(data, roots):
        return "native"
    return None


def profile_label(profile, *, plugin=None):
    if profile == "normal":
        return "plain (normal station)"
    if profile != "native":
        return "unconfirmed"
    import typing_status
    try:
        rows = registry("-c", typing_status.CLASS, 1)
        if typing_status.status(rows)[0] == 0 and rows[0]["QuietTimeAfterTyping"] == 400:
            if plugin is False:
                return "clean.cfg (USB station, typing guard, no Bluetooth plugin)"
            if plugin is True:
                return "work.cfg (USB station, typing guard and Bluetooth plugin)"
            return "work.cfg or clean.cfg (USB station and typing guard)"
    except (OSError, ValueError, subprocess.SubprocessError):
        pass
    return "USB station (Work or native.cfg; guard not confirmed)"


def login_timeout(tail, *, normal):
    """Recognize the complete no-claim timeout, never authorize a restart from log text."""
    prefix = b"Orchard normal: " if normal else b"Orchard USB: "
    events = (b"prior early attempt incomplete; waiting for login", b"waiting before claim: console",
              b"stopped: deadline. No retry.")
    lines = tail.split(b"\n")
    if len(lines) < 4 or lines[-1]:
        return None
    times = []
    for line, event in zip(lines[-4:-1], events):
        match = re.fullmatch(re.escape(prefix + event) + rb", console=system, uptime=([0-9]{1,9})s", line)
        if not match:
            return None
        times.append(int(match[1]))
    start, waiting, end = times
    if start <= waiting <= end and 179 <= end-start <= 185:
        return start, end
    return None


def current_login_timeout(*, normal):
    from station_update import LOG
    # No claim file exists in this case. Correlate the stopped job's log
    # with this boot instead of reusing the last line of an older boot.
    try:
        boot = subprocess.check_output(["/usr/sbin/sysctl", "-n", "kern.boottime"], timeout=4)
        stamp = re.match(rb"\{ sec = (\d+),", boot)
        if not stamp:
            return None
        with os.fdopen(os.open(LOG, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as stream:
            meta = os.fstat(stream.fileno())
            if (not stat.S_ISREG(meta.st_mode) or meta.st_uid or meta.st_nlink != 1 or meta.st_mode & 0o022):
                return None
            stream.seek(max(0, meta.st_size - 1024))
            timing = login_timeout(stream.read(1025), normal=normal)
            last = LOG.lstat()
            if (timing and os.path.samestat(meta, last) and meta.st_size == last.st_size
                    and meta.st_mtime_ns == last.st_mtime_ns
                    and abs(meta.st_mtime - int(stamp[1]) - timing[1]) <= 5):
                return timing
    except (OSError, subprocess.SubprocessError):
        pass
    return None


def startup(*, normal=False):
    data = report()
    roots = registry("-k", "orchard,native-wifi-trial", 3)
    if not selected(data, roots, normal=normal):
        print("Not the requested station marker and dual video build. No activation or retry.")
        return None
    controllers = registry("-c", "MarvellW8897Controller", 2)
    phase = station_phase(data, roots, controllers)
    print("Station:", phase or "registration incomplete or inconsistent")
    registered = phase == "station and port registered; traffic not tested"
    if registered:
        print("Marvell reports an active Wi-Fi link. IPv4 and traffic not tested." if linked_port(controllers)
              else "Marvell station registered. No active Wi-Fi link observed.")
    claimed = token(data["boot_session"])
    if claimed and registered:
        from station_update import claim_tail, publication_timing
        try:
            timing = publication_timing(claim_tail(data["boot_session"])[0], usb=not normal)
        except (OSError, ValueError, subprocess.SubprocessError):
            timing = None
        if timing:
            claim, request, published = timing
            print(f"Radio uptime: claim {claim}s, firmware request {request}s, Wi-Fi published {published}s.")
            print(f"Claim to request: {request-claim}s. Request to port: {published-request}s. Not join timing.")
    dispatch = (trusted(RADIO/SCRIPT, COMBO_SCRIPT) or trusted(RADIO/SCRIPT, NORMAL_SCRIPT) or
                (not normal and trusted(RADIO/SCRIPT, NATIVE_SCRIPT)))
    usb = data.get("marvell_bluetooth_usb") is True
    transport = usb and hci_connected()
    power = transport and bluetooth_ready()
    checks = {
        "Native startup dispatch and successful job exit": dispatch and radio_job(),
        "This boot's one-shot claim recorded": claimed,
        "Firmware bands and matching Apple station": registered,
        "Marvell Bluetooth USB enumeration": usb,
        "Apple Bluetooth HCI transport connected": transport,
        "Built-in Bluetooth power verified": power,
        "Original camera startup policy": camera_job(),
        "Orchard menu and touch jobs": data.get("orchard_menu_running") and data.get("touch_agent_running"),
    }
    for name, ok in checks.items():
        print(("  OK: " if ok else "  CHECK: ") + name)
    if not all(checks.values()):
        if transport and not power and not profiler_ready():
            print("Bluetooth service health check failed. Power unknown, not necessarily off.")
        if not registered:
            if claimed:
                print("Startup was claimed. Completion is not confirmed.")
                from station_update import claim_tail, startup_reason, usb_deadline
                try:
                    log, _ = claim_tail(data["boot_session"])
                    if normal:
                        reason = startup_reason(log)
                        if reason:
                            print("Recorded startup stop:", reason)
                    elif usb_deadline(log):
                        print("USB readiness deadline after claim. No firmware request recorded.")
                except (OSError, ValueError, KeyError):
                    pass
            elif phase == "waiting; no controller":
                if dispatch and radio_job(stopped=True):
                    timing = current_login_timeout(normal=normal)
                    if timing:
                        print(f"Login wait expired at {timing[1]}s before attachment. No radio claim this boot.")
                    else:
                        print("Radio job stopped without a verified claim. Cause not confirmed.")
                    print("Signing in again will not start this one-shot job.")
                else:
                    print("No startup claim observed yet. Check AC, console ownership and camera state.")
                print("Ordinary startup does not require USB media or an independent adapter." if normal else
                      "USB startup also needs the Kingston and active en1 as the primary connection.")
        print("Do not repeat attach or firmware startup.")
        return None
    return data, controllers


def power_observed(session):
    # The menu records the boot even when Apple already had power on. Read
    # only the marker, never the saved network preference or Keychain.
    value = subprocess.run(["/usr/bin/defaults", "read", "art.lazying.surface-orchard.wifi",
                            "appleWiFiPowerBoot"], capture_output=True, timeout=5)
    return value.returncode == 0 and value.stdout.strip() == str(UUID(session)).upper().encode("ascii")


def first_join(data, controllers, *, direct=False):
    camera = data["front_camera_trial"]
    session = data["boot_session"]
    link = linked_port(controllers)
    if not link or link[0] == "en1":
        print("Need a linked Marvell station, separate from the backup port.")
        return None
    if not (default_port() == link[0].encode("ascii") if direct else route_present()):
        print("Need Marvell Wi-Fi as the IPv4 default." if direct else "Need the active en1 default.")
        return None
    if (data.get("ac_power") is not True or
            any(camera.get(k) != "idle" for k in ("driver_status", "rear_capture")) or
            registry("-c", "OrchardFrontVideoClient", 1) or not power_observed(session) or
            not agent("wifi-menu", "Menu", "OrchardWiFi") or not agent("touch", "Touch", "OrchardTouch")):
        print("Need AC, idle cameras, login jobs and a Wi-Fi power observation.")
        return None
    generation = join_generation(link)
    address = ipv4(link[0])
    if not address or not generation or generation[1] != "binding-12" or generation[3:] != (1, 1):
        print("Need IPv4 and exactly one submitted and completed join for the startup sample.")
        return None
    return session, (link, generation, address)


def check(*, sustain=False, normal=False, direct=False):
    if direct and not (normal and sustain):
        return 77
    initial = startup(normal=normal)
    if not initial:
        return 77
    print("Startup observed. No proof of how a network was selected, traffic, audio, preview or AirDrop.")
    if not sustain:
        return connection()
    before = first_join(*initial, direct=direct)
    if not before or connection(https=True, sustain=True, expected=before[1], direct=direct):
        return 77
    final = startup(normal=normal)
    if not final or first_join(*final, direct=direct) != before:
        print("Startup or first station snapshot changed. Result not confirmed.")
        return 77
    print("First recorded join and startup checks matched before and after all six samples.")
    if direct:
        print("Marvell Wi-Fi was the IPv4 default at every check.")
    print("Confirm no manual network selection at login. No boot changes made.")
    return 0
