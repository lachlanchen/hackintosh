"""Local Handoff and AirDrop observations. No scan, device names or pasteboard API."""
from collections import Counter
from datetime import datetime, timedelta
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
from uuid import UUID

import check_airdrop as peer
import check_bluetooth as bt
from apple_preference import boolean
from surface_bluetooth import selection

PREF = Path("/Library/Preferences/com.apple.MobileBluetooth.debug.plist")
AGENTS = ("com.apple.sharingd", "com.apple.rapportd", "com.apple.coreservices.useractivityd")
LISTENERS = (("com.apple.sharing.handoff.advertising", "com.apple.sharing.handoff.scanning",
              "com.apple.sharing.airdrop.service"), (), ("com.apple.coreservices.lsuseractivitymanager.xpc",))
# Do not count "error" as failure: even a null error is logged under that label.
TOKENS = {
    "single instance": "using a single advertising instance",
    "multi init attempts": "le_initmultipleadvertising",
    "stack not started": "stack is not started",
    "successful starts": "started advertising successfully",
    "successful stops": "stopped advertising successfully",
    "failed starts": "failed to start advertising",
}
SUCCESS = re.compile(r"(started|stopped) advertising successfully[ ,:.]*(?:with )?status\s*=\s*0")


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
        if (not isinstance(row, dict) or type(row.get("processID")) is not int or row["processID"] != pid or
                row.get("processImagePath") != "/usr/sbin/bluetoothd" or
                row.get("subsystem") != "com.apple.bluetooth" or
                not isinstance(row.get("eventMessage"), str)):
            continue
        message = row["eventMessage"].lower()
        # On 24G720 even a stop with nonzero status can say "successfully".
        for key, phrase in TOKENS.items():
            if phrase in message and (not key.startswith("successful ") or SUCCESS.fullmatch(message)):
                result[key] += 1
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


def peer_start_events(raw, boot, name, start):
    """Report only the two observed 24G720 decisions, never raw log text."""
    added, ignored = [], []
    for line in raw.splitlines():
        try:
            row = json.loads(line)
            if not isinstance(row, dict) or UUID(row["bootUUID"]) != boot:
                continue
            time = datetime.strptime(row["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z")
            ticks, message = row["machTimestamp"], row["eventMessage"]
            source = row["processImagePath"], row["subsystem"]
        except (ValueError, KeyError, TypeError, AttributeError):
            continue
        if (not start <= time.timestamp() < start+60 or type(ticks) is not int or ticks <= 0 or
                not isinstance(message, str)):
            continue
        if (source == ("/usr/libexec/airportd", "com.apple.WiFiManager") and
                re.fullmatch(r"\[corewifi\] @\[[0-9]+\.[0-9]{6}\] \[iflist\] WiFi network interface added \("
                             + re.escape(name) + r"\), posted notification", message)):
            added.append((ticks, time))
        if (source == ("/usr/libexec/wifip2pd", "com.apple.wifip2pd") and
                message == f"Ignoring {name} because its not a WiFi interface"):
            ignored.append((ticks, time))
    if len(added) > 1 or len(ignored) > 1:
        return "Repeated interface events; order not attributed."
    if not ignored:
        return ("Wi-Fi addition observed. Peer service decision unknown." if added else
                "No matching startup events. Peer service decision unknown.")
    if added:
        delta = (ignored[0][1] - added[0][1]).total_seconds()
        if added[0][0] < ignored[0][0] and delta > 0:
            return f"Peer service ignored the port as non-Wi-Fi {delta*1000:.0f} ms after Wi-Fi added it."
    return "Peer service ignored the port as non-Wi-Fi. Timing not established."


def peer_startup(session, name):
    # Match both the boot UUID and the complete port name. This is history,
    # not a verdict on a later Apple claim or an association.
    if not isinstance(session, str) or not isinstance(name, str) or not re.fullmatch(r"en[0-9]{1,10}", name):
        return None
    try:
        boot = UUID(session)
    except ValueError:
        return None
    when = read("/usr/sbin/sysctl", "-n", "kern.boottime")
    stamp = re.match(rb"\{ sec = ([0-9]{1,10}), usec = ([0-9]{1,6}) \}", when or b"")
    if not stamp or not boot.int:
        return None
    start = int(stamp[1]) + int(stamp[2])/1_000_000
    begin = datetime.fromtimestamp(start)
    end = min(begin + timedelta(seconds=61), datetime.now())
    if end <= begin:
        return None
    predicate = ('((process == "airportd" AND subsystem == "com.apple.WiFiManager" AND '
                 'eventMessage CONTAINS "WiFi network interface added") OR '
                 '(process == "wifip2pd" AND subsystem == "com.apple.wifip2pd" AND '
                 'eventMessage CONTAINS "because its not a WiFi interface")) '
                 f'AND eventMessage CONTAINS "{name}"')
    raw = read("/usr/bin/log", "show", "--start", str(begin.replace(microsecond=0)),
               "--end", str(end.replace(microsecond=0)), "--style", "ndjson", "--info", "--debug",
               "--predicate", predicate, timeout=25)
    return peer_start_events(raw, boot, name, start) if raw else None


def agents():
    status = []
    for label in AGENTS:
        target = f"gui/{os.getuid()}/{label}"
        lines = (read("/bin/launchctl", "print", target) or b"").splitlines()
        status.append(lines.count(b"\tstate = running") == 1)
    return tuple(status)


def _listeners(target, output, names):
    """Match the signed-in GUI job's endpoint blocks, not substring hits in other jobs."""
    lines = (output or b"").splitlines()
    if (not lines or lines[0] != target.encode("ascii")+b" = {" or lines[-1] != b"}" or
            lines.count(b"\tstate = running") != 1):
        return None
    prefix = b"\tpid = "
    pids = [line[len(prefix):] for line in lines if line.startswith(prefix)]
    if len(pids)!=1 or not re.fullmatch(rb"[1-9][0-9]{0,8}",pids[0]) or int(pids[0])<=1:
        return None
    if not names:
        return int(pids[0]), ()
    if lines.count(b"\tendpoints = {")!=1:
        return None
    start = lines.index(b"\tendpoints = {")+1
    if b"\t}" not in lines[start:]:
        return None
    section = lines[start:lines.index(b"\t}", start)]
    listeners = []
    for name in names:
        header = b'\t\t"'+name.encode("ascii")+b'" = {'
        if section.count(header)!=1:
            listeners.append(False)
            continue
        begin = section.index(header)+1
        i = begin
        while i<len(section) and section[i].startswith(b"\t\t\t"):
            i+=1
        block = section[begin:i]
        active = [line for line in block if line.startswith(b"\t\t\tactive = ")]
        listeners.append(i<len(section) and section[i]==b"\t\t}" and active==[b"\t\t\tactive = 1"])
    return int(pids[0]), tuple(listeners)


def listeners():
    result = []
    for label, names in zip(AGENTS, LISTENERS):
        target = f"gui/{os.getuid()}/{label}"
        job = _listeners(target, read("/bin/launchctl","print",target),names)
        if job is None:
            return None
        result.append(job)
    return tuple(result)


def handoff(key, domain=AGENTS[-1]):
    try:
        values = [boolean(domain, key, scope=s) for s in (None, "current", "any")]
    except (OSError, ValueError, AttributeError):
        return "unknown"
    known = {v for v in values if v is not None}
    if not known:
        return "no explicit value observed"
    if len(known)!=1 or values[0] is None:
        return "unknown"
    return "enabled" if values[0] else "disabled"


def preferences():
    # A local clipboard opt-out can coexist with working Handoff. Restriction
    # keys are observations, not an inventory of installed profiles.
    return (handoff("ActivityAdvertisingAllowed"), handoff("ActivityReceivingAllowed"),
            handoff("ClipboardSharingEnabled"),
            handoff("allowActivityContinuation", "com.apple.applicationaccess"),
            handoff("allowAirDrop", "com.apple.applicationaccess"))


def observe(*, events=False, handoff_only=False):
    if not os.getuid():
        raise ValueError("Run this read-only check as the signed-in user")
    def station():
        nodes = peer.registry("-c", "MarvellW8897Controller", 6)
        link, pair = peer.linked_port(nodes), peer.peer_identity(nodes)
        claim = peer.claimed_history(nodes[0]) if link and pair and pair[1] == "OrchardPeerPort" else None
        return link, pair, claim

    def usb():
        return selection(peer.registry("-c", "AppleUSBHostPort", 2))

    boot, _, visible, service = bt.sample()
    original = station()
    port = usb()
    powered = peer.powered_controller() if visible and port in ("original", "selected") else None
    first = listeners() if handoff_only else None
    processes = agents()
    settings = preferences()
    print("Handoff advertising:", settings[0], "receiving:", settings[1])
    print("Clipboard sharing preference:", settings[2])
    print("Restriction preferences: allow Handoff:", settings[3], "allow AirDrop:", settings[4])
    print("Sharing, Rapport, user activity services running:", *processes)
    print("System Bluetooth preference:", single_instance())
    history = startup(service.pid) if events and service.running else None
    early = peer_startup(boot, original[0][0]) if events and original[0] and not handoff_only else None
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
    link, paired, claim = original
    last_link, last_pair, last_claim = station()
    same = bool(boot and boot == later and link and link == last_link)
    if events and not handoff_only:
        print("Peer Wi-Fi, first boot minute:", early if same and early else "Unavailable. Decision unknown.")
    awdl = bool(same and paired and paired == last_pair and claim is not None and claim == last_claim)
    print("Marvell link present:", same, "paired AWDL interface and Apple claim recorded:", awdl)
    print("No clipboard access or transfer. Test Universal Clipboard separately on both devices.")
    relevant = slice(None,-1) if handoff_only else slice(None)
    if settings[relevant] != preferences()[relevant]:
        print("Sharing settings changed during this check.")
        return 77
    enabled = not {"disabled","unknown"}.intersection(settings[relevant])
    if handoff_only:
        latest = listeners()
        if not first or first!=latest:
            print("Handoff services changed or could not be confirmed.")
            return 77
        advertising, scanning, airdrop = first[0][1]
        activity, = first[2][1]
        print("Local Handoff listeners: advertising", advertising, "scanning", scanning, "activity", activity)
        print("Local AirDrop service listener:", airdrop, "(not transport)")
        print("Local prerequisites only. Apple Account, peer reception and paste not checked.")
        return 0 if all((stable, same, all(processes), enabled, advertising, scanning, activity)) else 77
    if not awdl:
        print("AirDrop transport not confirmed. Finder discovery alone is insufficient.")
    return 0 if stable and awdl and all(processes) and enabled else 77
