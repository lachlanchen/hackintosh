"""Compare plain boots across maintenance. No launch agent, activation, retry or boot authorization."""
from hashlib import sha256
import os
import plistlib
import re
import stat
import subprocess
from uuid import UUID

import bluetooth_health
import camera_runtime as camera
import check_defaults as defaults
import check_native_startup as native
import check_startup as startup
import check_station
import touch_status
import typing_status
from check_bluetooth import controller, hci_connected
from orchard_postboot import report
from review_normal_video import private_folder

ERRORS = (OSError, ValueError, KeyError, TypeError, plistlib.InvalidFileException, subprocess.SubprocessError)


def baseline(path, boot, prepare):
    # A comparison marker only, never a repair receipt. Do not replace an
    # older baseline, follow a link or print the machine's session UUID.
    stamp = sha256(boot.bytes).hexdigest().encode("ascii") + b"\n"
    if prepare:
        try:
            fd = os.open(path, os.O_WRONLY | os.O_NOFOLLOW | os.O_CREAT | os.O_EXCL, 0o600)
        except FileExistsError:
            pass
        else:
            with os.fdopen(fd, "wb") as dest:
                dest.write(stamp)
                dest.flush()
                os.fsync(dest.fileno())
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW), "rb") as src:
        info = os.fstat(src.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_nlink != 1 or
                stat.S_IMODE(info.st_mode) != 0o600 or info.st_size != len(stamp)):
            raise ValueError("Invalid maintenance marker")
        recorded = src.read(len(stamp) + 1)
        if not re.fullmatch(rb"[0-9a-f]{64}\n", recorded) or not os.path.samestat(info, path.lstat()):
            raise ValueError("Invalid maintenance marker")
    return recorded == stamp


def wifi():
    port = check_station.station(linked=True)
    if not port:
        return False
    generation = check_station.join_generation(port)
    address = check_station.ipv4(port[0])
    return bool(generation and address and check_station.ipv4(port[0]) == address and
                check_station.join_generation(port) == generation)


def video(data):
    camera.verify_stream_release(camera.PASSIVE_RELEASES)
    build = camera.release_build(camera.EXT)
    return camera.camera_state(data, build, build) == camera.DUAL_VIDEO and defaults.camera_job()


def station_files():
    if not startup.radio_files() or not native.trusted(startup.RADIO / native.SCRIPT, startup.COMBO_SCRIPT):
        return False
    for usb, name in ((False, "normal-boot"), (True, "native-boot")):
        pins = startup.early_files(usb=usb)
        version = ("direct ownership" if pins.get(name) == startup.DIRECT_PINS[name] else
                   "registry snapshot" if pins.get(name) == startup.SNAPSHOT_PINS[name] else
                   "deferred login" if pins.get(name) == startup.LOGIN_PINS[name] else
                   "registry resampling" if pins.get(name) == startup.RESAMPLE_PINS[name] else
                   "one-pass registry" if pins.get(name) == startup.REGISTRY_PINS[name] else
                   "settled" if pins.get(name) == startup.SETTLED_PINS[name] else
                   "early" if pins else "login")
        print(f"Installed {name}: {version}.")
    return True


def integrity(boot):
    signature = bluetooth_health.signature()
    crashes, failures, mismatches = bluetooth_health.crash_count(boot)
    other = bluetooth_health.other_pageins(boot)
    print(f"Apple bluetoothd: {signature}. This boot, recent SIGBUS: {crashes}; "
          f"APFS page-in failures: {failures}; data mismatches: {mismatches}.")
    print(f"Other recent APFS bus errors on this boot: {other}.")
    return signature == "valid" and not any((crashes, failures, mismatches, other))


def check(*, prepare=False, checkpoint=None):
    try:
        folder = private_folder()
        if checkpoint is not None and not re.fullmatch(r"[a-z][a-z0-9-]{0,30}", checkpoint):
            raise ValueError("Invalid checkpoint name")
        data = report()
        boot = UUID(str(data["boot_session"]))
        if (not boot.int or data.get("macos_build") != "24G720" or native.startup_profile(data) != "normal"
                or data.get("compute_trial") or data.get("fusion_trial")):
            print("Expected this Surface's plain 24G720 boot. No trial or device request.")
            return 77
        name = "before-first-aid.sha256" if checkpoint is None else f"plain-check-{checkpoint}.sha256"
        stamp = folder / name
        same = baseline(stamp, boot, prepare)
    except ERRORS:
        print("Plain-boot comparison unavailable. Check the private baseline and startup status.")
        return 77
    if same != prepare:
        print("Still on the recorded boot. No post-restart result." if same else
              "A previous maintenance baseline exists. It was not replaced.")
        return 77
    if prepare:
        print("Plain boot fingerprint recorded. No restart requested.")
    else:
        print("Different plain boot. A changed boot does not prove a system repair.")

    return observe(data, boot, prepare=prepare)


def observe(data, boot, *, prepare):
    """Read the shared station services after the caller confirms the boot and its baseline."""
    def probe(label, operation):
        try:
            ok = bool(operation())
        except ERRORS:
            ok = False
        print(("OK: " if ok else "CHECK: ") + label)
        return ok

    healthy = probe("Apple Bluetooth system file and recent reports", lambda: integrity(boot))
    checks = [
        probe("Installed Wi-Fi and Bluetooth startup files", station_files),
        probe("Radio job completed successfully this boot", defaults.dispatch),
        probe("One station startup claimed this boot", lambda: native.token(str(boot))),
        probe("Native station published", lambda: data.get("marvell_interface_published") is True),
        probe("Apple Wi-Fi menu power observation this boot", lambda: (
            defaults.menu() and native.power_observed(str(boot)) and data.get("orchard_menu_running") is True)),
        probe("Native Marvell link and IPv4, no internet request", wifi),
        probe("Front and rear video driver idle, matched active extension", lambda: video(data)),
        probe("Touchscreen login owner", lambda: touch_status.check() == 0),
        probe("Enhanced Type Cover guard marker", lambda: typing_status.check() == 0),
        probe("Marvell Bluetooth USB enumeration", lambda: data.get("marvell_bluetooth_usb") is True),
    ]
    if data.get("marvell_bluetooth_usb") is True:
        checks.append(probe("Apple Bluetooth HCI transport connected (not power or pairing)", hci_connected))
    if data.get("marvell_interface_published") is True:
        try:
            from station_update import claim_tail, publication_timing
            times = publication_timing(claim_tail(str(boot))[0])
            if times:
                print("Radio uptime: claim %ds, firmware request %ds, Wi-Fi published %ds." % times)
        except ERRORS:
            pass  # A missing timing record cannot negate a live port.
    if (data.get("marvell_controller_attached") is True and data.get("marvell_interface_published") is False
            and data.get("marvell_bluetooth_usb") is False):
        print("Controller attached without either radio function. Do not repeat firmware startup.")
        try:
            from station_update import claim_tail, startup_reason
            reason = startup_reason(claim_tail(str(boot))[0])
            if reason:
                print("Station stopped before firmware:", reason)
        except ERRORS:
            pass  # Optional evidence: never infer a reason from a previous boot.
    if not prepare and healthy and data.get("marvell_bluetooth_usb") is True:
        checks.append(probe("Bluetooth controller power", lambda: controller() == 0))
        healthy = probe("Apple Bluetooth system file and reports after power check", lambda: integrity(boot))
    else:
        print("Bluetooth power query skipped.")
    if not healthy:
        print("Pause experiments. Review the installed system before retrying Bluetooth or Continuity.")
    print("No pairing, camera capture, input test, GPU request or authorization for a trial.")
    return 0 if healthy and all(checks) else 77
