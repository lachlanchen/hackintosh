"""Check the panel's processing client, not just the existence of a login job."""
import os
from pathlib import Path
import plistlib
import re
import subprocess

from camera_runtime import registry
from check_startup import PREFIX, agent
from verify_recovery import digest

DRIVER = "IntelPreciseTouchStylusDriver"
CLIENT = "IntelPreciseTouchStylusUserClient"
LEGACY = "com.xavier.IPTSDaemon"
TOUCH = "d757d89a87ba5784a57525d7f2ea82ec11baa90285d747384b5fe8c84b842d6e"


def launchctl(command, target):
    return subprocess.check_output(["/bin/launchctl", command, target], text=True,
                                   stderr=subprocess.DEVNULL, timeout=8)


def legacy_policy(overrides, present):
    if "disabled services = {" not in overrides:
        return "unknown"
    entries = [line.strip() for line in overrides.splitlines() if f'"{LEGACY}"' in line]
    if entries == [f'"{LEGACY}" => disabled']:
        return "disabled"
    if not entries:
        return "enabled" if present else "absent"
    return "enabled" if entries == [f'"{LEGACY}" => enabled'] else "unknown"


def policy():
    return legacy_policy(launchctl("print-disabled", "system"),
                         os.path.lexists(f"/Library/LaunchDaemons/{LEGACY}.plist"))


def login_job():
    path = Path.home()/"Library/Application Support/SurfaceOrchard/Touch/OrchardTouch"
    return (agent("touch", "Touch", "OrchardTouch") and path.resolve(strict=True) == path and
            digest(path) == TOUCH)


def installed():
    return login_job() and policy() in ("disabled", "absent")


def owner():
    job = launchctl("print", f"gui/{os.getuid()}/{PREFIX}touch")
    pids = re.findall(r"^\tpid = ([1-9][0-9]*)$", job, re.MULTILINE)
    return int(pids[0]) if len(pids) == 1 and "\n\tstate = running\n" in job else None


def panel_error(rows, pid):
    """A client closing can reset the shared multitouch state even if another survives."""
    if not isinstance(rows, list) or len(rows) != 1 or not isinstance(rows[0], dict):
        return "no unique driver"
    driver = rows[0]
    children = driver.get("IORegistryEntryChildren")
    if (driver.get("IOObjectClass") != DRIVER or driver.get("IOUserClientClass") != CLIENT or
            driver.get("CFBundleIdentifier") != "com.xavier.BigSurfaceHIDDriver" or
            not isinstance(children, list) or not all(isinstance(n, dict) for n in children)):
        return "unexpected driver"
    devices = [n for n in children if n.get("IOObjectClass") == "SurfaceTouchScreenDevice"]
    if (len(devices) != 1 or devices[0].get("Built-In") is not True or devices[0].get("Transport") != "MEI"
            or devices[0].get("VendorID") != 0x045e or devices[0].get("ProductID") != 0x20):
        return "panel not confirmed"
    clients = [n for n in children if n.get("IOObjectClass") == CLIENT]
    if len(clients) > 1:
        return "multiple clients; do not restart either one live"
    if (not clients or type(pid) is not int or pid <= 0 or
            clients[0].get("IOUserClientCreator") != f"pid {pid}, OrchardTouch"):
        return "login agent not confirmed as owner"
    return None


def check():
    try:
        legacy = policy()
        ready = login_job()
        before = owner()
        problem = panel_error(registry("-c", DRIVER, 2), before)
        if before != owner():
            problem = "login agent changed"
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
        print("Touchscreen ownership unavailable. No input captured or services changed.")
        return 77
    print("OrchardTouch login job verified:", ready, "Legacy job on next boot:", legacy)
    print("Touchscreen:", (problem or "one OrchardTouch client") + ". No physical input tested.")
    return 0 if ready and legacy in ("disabled", "absent") and problem is None else 77
