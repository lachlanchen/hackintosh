"""Upgrade just the existing pinned daily radio dispatch, without reloading it."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import subprocess
import tempfile

from check_bluetooth import parse
from check_startup import COMBO_SCRIPT, NORMAL_SCRIPT, RADIO, ROOT, radio_files, radio_job
from native_startup import SCRIPT, replace, trusted
from surface_bluetooth import selection


def scripts():
    root = ROOT / "radio"
    old = b"".join((root / ("start-" + key + ".sh")).read_bytes()
                   for key in ("normal", "native", "trial"))
    new = (root / "start-bluetooth.sh").read_bytes() + old
    result = {NORMAL_SCRIPT: old, COMBO_SCRIPT: new}
    for pin, data in result.items():
        if sha256(data).hexdigest() != pin:
            raise ValueError("Unexpected shared startup source")
        subprocess.run(["/bin/sh", "-n"], input=data, check=True, timeout=5)
    return result


def confirmed():
    from camera_runtime import registry, run
    from check_airdrop import powered_controller
    from orchard_postboot import report
    current = report()
    if (current.get("macos_build") != "24G720" or current.get("ac_power") is not True or
            current.get("marvell_interface_published") is not True or
            current.get("marvell_bluetooth_usb") is not True or
            selection(registry("-c", "AppleUSBHostPort", 2)) != "original"):
        raise ValueError("Need this Surface, AC and the original working Marvell device")
    service = parse(run("/bin/launchctl", "print", "system/com.apple.bluetoothd").decode())
    if not service.running or not powered_controller():
        raise ValueError("No powered USB controller")
    return current["boot_session"], service.pid


def run(action):
    if os.geteuid() == 0 or not os.getuid() or action not in ("check", "enable", "rollback"):
        raise ValueError("Run as the desktop user")
    data = scripts()
    target = RADIO / SCRIPT
    if action == "check":
        if not trusted(target, COMBO_SCRIPT) or not radio_files():
            raise ValueError("Shared Bluetooth startup files are not verified")
        print("Shared Bluetooth startup files installed and verified.")
        if not radio_job():
            raise ValueError("Radio job did not verify as successful this boot. Do not repeat startup.")
        print("Radio job verified. USB enumeration and controller power need separate checks.")
        return
    rollback = action == "rollback"
    old, new = (COMBO_SCRIPT, NORMAL_SCRIPT) if rollback else (NORMAL_SCRIPT, COMBO_SCRIPT)
    if trusted(target, new) and radio_job():
        print("Already installed; no change.")
        return
    if not trusted(target, old) or (not rollback and not radio_job()):
        raise ValueError("Unexpected radio job or dispatch; not replacing it")
    # Rollback must remain possible even if the controller cannot start.
    before = None if rollback else confirmed()
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        source, prior = Path(tmp) / "new", Path(tmp) / "prior"
        source.write_bytes(data[new])
        prior.write_bytes(data[old])
        try:
            replace(source, SCRIPT, new, old)
            if not trusted(target, new) or (not rollback and (not radio_job() or before != confirmed())):
                raise ValueError("Readback or current controller changed")
        except BaseException:
            if not rollback and trusted(target, new):
                replace(prior, SCRIPT, old, new)
            raise
    print("Previous dispatch restored." if rollback else "Shared Bluetooth startup installed for next boot.")
    print("No EFI edit, NVRAM write, service reload, firmware upload or restart by this installer.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("check", "enable", "rollback"))
    try:
        run(parser.parse_args().action)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
