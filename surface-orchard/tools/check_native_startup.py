"""Separate a selected USB station profile, startup attempt and Wi-Fi link. Read-only."""
from pathlib import Path
import stat
from uuid import UUID

from check_airdrop import bluetooth_ready
from check_startup import camera_job, radio_job
from check_station import connection
from native_startup import NATIVE_SCRIPT, RADIO, SCRIPT, trusted
from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED, registry, report
from stage_native import START
from trial_devices import station_phase


def token(session):
    name = "/private/var/run/orchard-station-" + str(UUID(session)).upper()
    try:
        f = Path(name).lstat()
    except FileNotFoundError:
        return False
    return (stat.S_ISREG(f.st_mode) and f.st_uid == 0 and f.st_nlink == 1 and
            stat.S_IMODE(f.st_mode) == 0o600 and f.st_size == 0)


def selected(data, radios):
    camera = data.get("front_camera_trial") or {}
    return (len(radios) == 1 and radios[0].get(START) == b"\x0c" and
            data.get("macos_build") == "24G720" and "lab_trial" in data and data["lab_trial"] is None and
            data.get("marvell_build") == "native-binding-trial" and data.get("native_revision") == "binding-12" and
            data.get("legacy_camera_kext_loaded") is False and camera.get("scene_build") == DUAL_VIDEO and
            camera.get("front_scene") == SCENE_ATTACHED and camera.get("front_field") == "full" and
            "infrared_id" not in camera and data.get("intel_accelerator_attached") is True)


def check():
    data = report()
    roots = registry("-k", "orchard,native-wifi-trial", 3)
    if not selected(data, roots):
        print("Not the marked native station and dual video build. No activation or retry.")
        return 77
    controllers = registry("-c", "MarvellW8897Controller", 2)
    phase = station_phase(data, roots, controllers)
    print("Station:", phase or "registration incomplete or inconsistent")
    checks = {
        "Native startup dispatch and successful job exit": trusted(RADIO/SCRIPT, NATIVE_SCRIPT) and radio_job(),
        "This boot's one-shot attempt recorded": token(data["boot_session"]),
        "Firmware bands and matching Apple station": phase == "station and port registered; traffic not tested",
        "Built-in Bluetooth USB and power": data.get("marvell_bluetooth_usb") and bluetooth_ready(),
        "Original camera startup policy": camera_job(),
        "Orchard menu and touch jobs": data.get("orchard_menu_running") and data.get("touch_agent_running"),
    }
    for name, ok in checks.items():
        print(("  OK: " if ok else "  CHECK: ") + name)
    if not all(checks.values()):
        print("Do not repeat attach or firmware startup. Check power, recovery USB and the independent adapter.")
        return 77
    print("Startup observed. No proof of how a network was selected, traffic, audio, preview or AirDrop.")
    return connection()
