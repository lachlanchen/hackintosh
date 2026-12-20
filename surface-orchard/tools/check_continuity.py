"""Local Handoff and AirDrop observations. No scan, device names or pasteboard API."""
from collections import Counter
from datetime import datetime, timedelta
import json
import os
from pathlib import Path
import plistlib
import subprocess

import check_airdrop as peer
import check_bluetooth as bt
from surface_bluetooth import selection

PREF = Path("/Library/Preferences/com.apple.MobileBluetooth.debug.plist")
AGENTS = ("com.apple.sharingd", "com.apple.rapportd", "com.apple.coreservices.useractivityd")
# Do not count "error" as failure: even a null error is logged under that label.
TOKENS = {
    "single instance": "using a single advertising instance",
    "multi init attempts": "le_initmultipleadvertising",
    "stack not started": "stack is not started",
    "successful starts": "advertising success",
    "failed starts": "failed to start advertising",
}


def single_instance(path=PREF):
    try:
        value = plistlib.loads(path.read_bytes())["LE"]["SupportsMultipleAdvertising"]
        return {False: "single requested", True: "multiple requested"}[value] if type(value) is bool else "unknown"
    except (FileNotFoundError, KeyError):
        return "no override"
    except (OSError, ValueError, TypeError, plistlib.InvalidFileException):
        return "unknown"


def counts(raw, pid):
    result = Counter()
    for line in raw.splitlines():
        try:
            row = json.loads(line)
        except ValueError:
            continue
        if (not isinstance(row, dict) or row.get("processID") != pid or
                row.get("processImagePath") != "/usr/sbin/bluetoothd" or
                row.get("subsystem") != "com.apple.bluetooth" or
                not isinstance(row.get("eventMessage"), str)):
            continue
        message = row["eventMessage"].lower()
        result.update(key for key, phrase in TOKENS.items() if phrase in message)
    return result


def read(*args, timeout=4):
    try:
        return subprocess.check_output(args, timeout=timeout, stderr=subprocess.DEVNULL,
                                       env=dict(os.environ, LC_ALL="C"))
    except (OSError, subprocess.SubprocessError):
        return None


def startup(pid):
    if type(pid) is not int or not 1 < pid <= 0x7fffffff:
        return None
    # Query only this launch, not an earlier process that happened to use the
    # same PID. The Bluetooth service can have multiple launches on one boot.
    when = read("/bin/ps", "-p", str(pid), "-o", "lstart=")
    try:
        start = datetime.strptime((when or b"").decode("ascii").strip(), "%a %b %d %H:%M:%S %Y")
    except ValueError:
        return None
    end = min(start + timedelta(seconds=60), datetime.now())
    if end <= start:
        return None
    terms = " OR ".join(f'eventMessage CONTAINS[c] "{needle}"' for needle in TOKENS.values())
    predicate = f'processID == {pid} AND subsystem == "com.apple.bluetooth" AND ({terms})'
    raw = read("/usr/bin/log", "show", "--start", str(start), "--end", str(end.replace(microsecond=0)),
               "--style", "ndjson",
               "--info", "--debug", "--predicate", predicate, timeout=25)
    return counts(raw, pid) if raw else None


def agents():
    status = []
    for label in AGENTS:
        target = f"gui/{os.getuid()}/{label}"
        lines = (read("/bin/launchctl", "print", target) or b"").splitlines()
        status.append(lines.count(b"\tstate = running") == 1)
    return tuple(status)


def handoff(key):
    values = [read("/usr/bin/defaults", *options, "read", AGENTS[-1], key)
              for options in ([], ["-currentHost"])]
    known = {v.strip() for v in values if v is not None}
    if not known:
        return "no explicit value observed"
    if known == {b"0"}:
        return "disabled"
    return "enabled" if known == {b"1"} else "unknown"


def observe(*, events=False):
    if not os.getuid():
        raise ValueError("Run this read-only check as the signed-in user")
    def station():
        nodes = peer.registry("-c", "MarvellW8897Controller", 6)
        return peer.linked_port(nodes), peer.peer_identity(nodes)

    def usb():
        return selection(peer.registry("-c", "AppleUSBHostPort", 2))

    boot, _, visible, service = bt.sample()
    original = station()
    port = usb()
    powered = peer.powered_controller() if visible and port in ("original", "selected") else None
    processes = agents()
    settings = [handoff("Activity" + key + "Allowed") for key in ("Advertising", "Receiving")]
    print("Handoff advertising:", settings[0], "receiving:", settings[1])
    print("Sharing, Rapport, user activity services running:", *processes)
    print("System Bluetooth preference:", single_instance())
    history = startup(service.pid) if events and service.running else None
    later, _, present, current = bt.sample()
    stable = bool(boot and later == boot and visible and present and powered and
                  service == current and current.running and current.pid > 1 and
                  port == usb() and powered == peer.bluetooth_identity())
    print("Stable powered Surface Bluetooth:", stable)
    if events:
        if stable and history:
            print("Current Bluetooth service, first minute:",
                  "; ".join(f"{key}: {history[key]}" for key in TOKENS))
        else:
            print("No matching events confirmed. Silence is not failure.")
    link, paired = original
    same = bool(boot and boot == later and link and original == station())
    awdl = bool(same and paired and paired[1] == "OrchardPeerPort")
    print("Marvell link present:", same, "paired AWDL interface present:", awdl)
    print("No clipboard access or transfer. Test Universal Clipboard separately on both devices.")
    if not awdl:
        print("AirDrop transport not confirmed. Finder discovery alone is insufficient.")
    return 0 if stable and awdl and all(processes) and not {"disabled", "unknown"}.intersection(settings) else 77
