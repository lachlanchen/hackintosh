"""Local Handoff and AirDrop observations. No scan, device names or pasteboard API."""
from collections import Counter
from datetime import datetime, timedelta
import json
import math
import os
from pathlib import Path
import plistlib
import re
import subprocess
from uuid import UUID

import bluetooth_health
import check_airdrop as peer
import check_bluetooth as bt
from apple_preference import boolean
from surface_bluetooth import KNOWN, LABELS, legacy_label, port_identity, selection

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
STARTUP_EVENTS = {
    "USB transport": "hci transport is set to usb",
    "firmware timeout": "bluetool timed out running boot script!",
    "boot script completed": "bluetool finished running boot script",
    "init script completed": "bluetool finished running init script",
    "vendor version request failed": "vsc read verbose config version info failed",
    "HCI initialization restart (108)": 'reason=108, context="hci initialization failed"',
    "Marvell external match rejected": "idvendor = 0x1286, idproduct = 0x204c -- not broadcom",
    "USB lookup timeout": "still cannot find usb bluetooth controller after 15 seconds",
}
EVENTS = TOKENS | STARTUP_EVENTS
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
        for key, phrase in EVENTS.items():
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
    terms = " OR ".join(f'eventMessage CONTAINS[c] {json.dumps(needle)}' for needle in EVENTS.values())
    predicate = f'processID == {pid} AND subsystem == "com.apple.bluetooth" AND ({terms})'
    raw = read("/usr/bin/log", "show", "--start", str(start), "--end", str(end.replace(microsecond=0)),
               "--style", "ndjson",
               "--info", "--debug", "--predicate", predicate, timeout=25)
    return counts(raw, pid) if raw else None


MISSING_AWDL = "Cannot create AWDL interface because the device is missing the capability"
AWDL_FAILED = "Failed to create interface AWDL on "
ACTIVITY_AGENT = "/System/Library/PrivateFrameworks/UserActivity.framework/Agents/useractivityd"
OFFER_FORMAT = ("ADVERTISING:%{public}@ %{public}@ type=%{private}@%{private}@ "
                "at %{public}@ opts=%{public}@")


def offer_records(raw, boot, pid, start, end):
    """Count local 24G720 availability flags, not copies or received items."""
    seen = set()
    for line in raw.splitlines():
        try:
            row = json.loads(line)
            if (not isinstance(row, dict) or row.get("formatString") != OFFER_FORMAT or
                    row["processImagePath"] != ACTIVITY_AGENT or row["subsystem"] != "com.apple.useractivity" or
                    row["category"] != "main" or type(row["processID"]) is not int or row["processID"] != pid or
                    UUID(row["bootUUID"]) != boot):
                continue
            stamp = datetime.strptime(row["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z").timestamp()
            ticks, message = row["machTimestamp"], row["eventMessage"]
        except (ValueError, KeyError, TypeError, AttributeError, OverflowError, OSError):
            continue
        if (not start <= stamp < end or type(ticks) is not int or ticks <= 0 or
                not isinstance(message, str) or not message.startswith("ADVERTISING:") or
                message.count(" opts=") != 1):
            continue
        # Do not parse, return or log the activity description preceding the options.
        opts = message.partition(" opts=")[2]
        if len(opts) > 512 or not re.fullmatch(r"\{\s*(?:UA[A-Za-z]+ = [01];\s*)+\}", opts):
            continue
        pairs = re.findall(r"(UA[A-Za-z]+) = ([01]);", opts)
        flags = dict(pairs)
        if len(flags) == len(pairs) and flags.get("UAPasteboardAvailable") == "1":
            seen.add(ticks)
    return len(seen)


def recent_offers(session, pid):
    if not isinstance(session, str) or type(pid) is not int or not 1 < pid <= 0x7fffffff:
        return None
    args = ("/bin/ps", "-p", str(pid), "-o", "lstart=")
    try:
        boot = UUID(session)
        if not boot.int:
            return None
        launch = read(*args)
        began = datetime.strptime((launch or b"").decode("ascii").strip(), "%a %b %d %H:%M:%S %Y")
    except ValueError:
        return None
    end = datetime.now().replace(microsecond=0)
    start = max(began, end - timedelta(minutes=3))
    if end <= start:
        return None
    predicate = (f'processID == {pid} AND subsystem == "com.apple.useractivity" AND '
                 'eventMessage BEGINSWITH "ADVERTISING:" AND eventMessage CONTAINS "UAPasteboardAvailable"')
    raw = read("/usr/bin/log", "show", "--style", "ndjson", "--no-backtrace", "--predicate", predicate,
               "--start", str(start), "--end", str(end), timeout=30)
    if raw is None or read(*args) != launch:
        return None
    return offer_records(raw, boot, pid, start.timestamp(), end.timestamp())


def _peer_rows(raw, boot, start, end):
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
        if (not start <= time.timestamp() < end or type(ticks) is not int or ticks <= 0 or
                not isinstance(message, str)):
            continue
        yield source, message, ticks, time, row.get("processID"), row.get("threadID")


def _missing_pair(cause, failure):
    # The reason has no port. Require one pair on the same execution
    # thread, in order within 1 ms in both clocks on this Intel build.
    return (cause[2:] == failure[2:] and 0 < failure[0] - cause[0] <= 1_000_000 and
            timedelta(0) < failure[1] - cause[1] <= timedelta(milliseconds=1))


def tether_timeout_events(raw, boot, pid, start, end):
    """Identify one menu activation, never disclose the device string in its error."""
    info = f"Info: <airport[{pid}]> "
    request = info + "CONNECT TETHER DEVICE request received from "
    outcome = f"AutoJoin: <airport[{pid}]> Failed to connect to tether device"
    requests, failures, results = [], [], []
    for source, message, ticks, moment, proc, thread in _peer_rows(raw, boot, start, end):
        if (source != ("/usr/libexec/airportd", "com.apple.WiFiManager") or
                type(proc) is not int or proc != pid or type(thread) is not int or thread <= 0):
            continue
        event = ticks, moment, proc, thread
        if message.startswith(request):
            if not re.fullmatch(r"pid [1-9][0-9]* \(WiFiAgent\)", message[len(request):]):
                return False
            requests.append(event)
        elif message.startswith(info + "-[CWXPCSubsystem ") and "Failed to enable hotspot device" in message:
            if "RPErrorDomain Code=-71143 " not in message or "BLE client connect timeout" not in message:
                return False
            failures.append(event)
        elif message.startswith(outcome):
            if "returned error [-71143, RPErrorDomain," not in message:
                return False
            results.append(event)
    if len(requests) != 1 or len(failures) != 1 or len(results) != 1:
        return False
    return (requests[0][0] < failures[0][0] and requests[0][1] < failures[0][1] and
            _missing_pair(failures[0], results[0]))


def hotspot_timeout(start, end):
    """Only inspect the watch interval, on this boot, without requesting private logs."""
    if not 1 <= end - start <= 70:
        return False
    try:
        boot = UUID((read("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid") or b"").decode().strip())
        pid = int(read("/usr/bin/pgrep", "-x", "airportd") or b"")
    except ValueError:
        return False
    if not boot.int or not 1 < pid <= 0x7fffffff:
        return False
    fmt = "%Y-%m-%d %H:%M:%S"
    predicate = (f'processIdentifier == {pid} AND subsystem == "com.apple.WiFiManager" AND '
                 '(eventMessage CONTAINS[c] "tether device" OR eventMessage CONTAINS[c] "hotspot device")')
    raw = read("/usr/bin/log", "show", "--info", "--no-backtrace", "--style", "ndjson",
               "--start", datetime.fromtimestamp(start).strftime(fmt),
               "--end", datetime.fromtimestamp(end + 1).strftime(fmt), "--predicate", predicate, timeout=10)
    return bool(raw) and tether_timeout_events(raw, boot, pid, start, end)


def peer_start_events(raw, boot, name, start):
    """Attribute startup decisions only to the named station. No raw log output."""
    added, ignored, recognized, missing, failed = [], [], [], [], []
    for source, message, ticks, time, pid, thread in _peer_rows(raw, boot, start, start + 60):
        if (source == ("/usr/libexec/airportd", "com.apple.WiFiManager") and
                re.fullmatch(r"\[corewifi\] @\[[0-9]+\.[0-9]{6}\] \[iflist\] WiFi network interface added \("
                             + re.escape(name) + r"\), posted notification", message)):
            added.append((ticks, time))
        if source != ("/usr/libexec/wifip2pd", "com.apple.wifip2pd"):
            continue
        if message == f"Ignoring {name} because its not a WiFi interface":
            ignored.append((ticks, time))
        if any(type(n) is not int or n <= 0 for n in (pid, thread)):
            continue
        event = (ticks, time, pid, thread)
        if message == f"Found new interface {name} with role Infrastructure":
            recognized.append(event)
        elif message == MISSING_AWDL:
            missing.append(event)
        elif message.startswith(AWDL_FAILED):
            # Another interface failure makes the unqualified cause ambiguous.
            expected = AWDL_FAILED + name + " with error <Apple80211Error Operation Not Supported>"
            failed.append((event, message == expected))
    if len(added) > 1 or len(ignored) + len(recognized) > 1:
        return "Repeated interface events; order not attributed."
    if recognized:
        result = "Peer service recognized the Wi-Fi station."
        if len(failed) != 1 or not failed[0][1]:
            return result + " AWDL creation not confirmed."
        seen, failure = recognized[0], failed[0][0]
        if seen[2] != failure[2] or seen[0] >= failure[0] or seen[1] >= failure[1]:
            return result + " Timing not established."
        if len(missing) == 1:
            cause = missing[0]
            if seen[0] < cause[0] and seen[1] < cause[1] and _missing_pair(cause, failure):
                delay = (failure[1] - seen[1]).total_seconds()
                return result + f" AWDL creation failed {delay*1000:.0f} ms later: missing capability."
        return result + " AWDL creation failed: operation not supported."
    if not ignored:
        return ("Wi-Fi addition observed. Peer service decision unknown." if added else
                "No matching startup events. Peer service decision unknown.")
    if added:
        delta = (ignored[0][1] - added[0][1]).total_seconds()
        if added[0][0] < ignored[0][0] and delta > 0:
            return f"Peer service ignored the port as non-Wi-Fi {delta*1000:.0f} ms after Wi-Fi added it."
    return "Peer service ignored the port as non-Wi-Fi. Timing not established."


def _peer_session(session, name):
    if not isinstance(session, str) or not isinstance(name, str) or not re.fullmatch(r"en[0-9]{1,10}", name):
        return None
    try:
        boot = UUID(session)
        return boot if boot.int else None
    except ValueError:
        return None


def peer_desktop(session, name, start, end):
    """Post-request only. No startup recognition required and no success inferred."""
    boot = _peer_session(session, name)
    if (not boot or not all(type(n) in (float, int) and 0 < n < (1 << 32) and math.isfinite(n)
                            for n in (start, end)) or not 0 < end-start <= 30):
        return None
    predicate = ('process == "wifip2pd" AND subsystem == "com.apple.wifip2pd" AND '
                 f'(eventMessage == "{MISSING_AWDL}" OR eventMessage BEGINSWITH "{AWDL_FAILED}")')
    raw = read("/usr/bin/log", "show", "--start", str(datetime.fromtimestamp(int(start))),
               "--end", str(datetime.fromtimestamp(int(end) + 1)), "--style", "ndjson", "--info", "--debug",
               "--predicate", predicate, timeout=8)
    if not raw:
        return None
    expected = AWDL_FAILED + name + " with error <Apple80211Error Operation Not Supported>"
    missing, failed, matched = [], [], 0
    for source, message, ticks, stamp, pid, thread in _peer_rows(raw, boot, start, end):
        if source != ("/usr/libexec/wifip2pd", "com.apple.wifip2pd"):
            continue
        if any(type(n) is not int or n <= 0 for n in (pid, thread)):
            return None
        event = (ticks, stamp, pid, thread)
        if message == MISSING_AWDL:
            missing.append(event)
        elif message.startswith(AWDL_FAILED):
            failed.append(event)
            matched += message == expected
    if not matched:
        return None
    if len(failed) == len(missing) == 1 and _missing_pair(missing[0], failed[0]):
        return "Station AWDL creation failed: missing capability."
    return f"Station AWDL unsupported events: {matched}. Cause not attributed."


def peer_startup(session, name):
    # Match both the boot UUID and the complete port name. This is history,
    # not a verdict on a later Apple claim or an association.
    boot = _peer_session(session, name)
    if not boot:
        return None
    when = read("/usr/sbin/sysctl", "-n", "kern.boottime")
    stamp = re.match(rb"\{ sec = ([0-9]{1,10}), usec = ([0-9]{1,6}) \}", when or b"")
    if not stamp:
        return None
    start = int(stamp[1]) + int(stamp[2])/1_000_000
    begin = datetime.fromtimestamp(start)
    end = min(begin + timedelta(seconds=61), datetime.now())
    if end <= begin:
        return None
    predicate = ('((process == "airportd" AND subsystem == "com.apple.WiFiManager" AND '
                 'eventMessage CONTAINS "WiFi network interface added") OR '
                 '(process == "wifip2pd" AND subsystem == "com.apple.wifip2pd" AND '
                 '(eventMessage CONTAINS "because its not a WiFi interface" OR '
                 'eventMessage CONTAINS "Found new interface"))) '
                 f'AND eventMessage CONTAINS "{name}" OR '
                 '(process == "wifip2pd" AND subsystem == "com.apple.wifip2pd" AND '
                 f'(eventMessage == "{MISSING_AWDL}" OR eventMessage BEGINSWITH "{AWDL_FAILED}"))')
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
        # Apple can claim a published name before the BSD port finishes binding.
        # A Handoff-only check does not need or establish peer transport.
        if handoff_only or claim is None:
            return link, pair, None, None
        data = peer.report()
        owner = peer.peer_boot(data, nodes)
        if not owner or owner[0] != boot or not peer.binding_complete(data, nodes[0]):
            return link, pair, None, None
        return link, pair, (claim, owner, data.get("auto_late") is True), nodes[0]

    def usb():
        ports = peer.registry("-c", "AppleUSBHostPort", 3)
        profile = selection(ports)
        if profile not in KNOWN:
            return None
        if profile not in ("host", "port"):
            return (profile, None)
        # An alias can survive a failed controller selection. Require the
        # reciprocal USB view and the same device throughout observation.
        if legacy_label(ports, peer.registry("-c", "IOUSBDevice", 1)) != LABELS[profile]:
            return None
        pair = port_identity(ports)
        return (profile, pair) if pair else None

    boot, _, visible, service = bt.sample()
    healthy = bool(boot) and bluetooth_health.check(boot)
    original = station()
    port = usb()
    check_power = healthy and visible and port is not None
    powered = peer.powered_controller() if check_power else None
    first = listeners() if handoff_only else None
    processes = agents()
    settings = preferences()
    print("Handoff advertising:", settings[0], "receiving:", settings[1])
    print("Clipboard sharing preference:", settings[2])
    print("Restriction preferences: allow Handoff:", settings[3], "allow AirDrop:", settings[4])
    print("Sharing, Rapport, user activity services running:", *processes)
    print("System Bluetooth preference:", single_instance())
    offers = recent_offers(boot, first[2][0]) if events and first else None
    history = startup(service.pid) if events and check_power and service.running else None
    early = peer_startup(boot, original[0][0]) if events and original[0] and not handoff_only else None
    later, _, present, current = bt.sample()
    same_service = (check_power and boot == later and present and service == current
                    and current.running and current.pid > 1 and port == usb())
    stable = bool(same_service and powered and powered == peer.bluetooth_identity())
    if not healthy:
        print("Bluetooth power not queried: system service health check failed.")
    elif not check_power:
        print("Bluetooth power not queried: Surface controller not identified.")
    else:
        print("Stable powered Surface Bluetooth:", stable)
    if events and check_power:
        if same_service and history:
            setup = [key for key in STARTUP_EVENTS if history.get(key)]
            if setup:
                print("Bluetooth setup observations:", "; ".join(setup))
        if stable and history and any(history.get(key) for key in TOKENS):
            print("Current Bluetooth service, first minute:",
                  "; ".join(f"{key}: {history.get(key, 0)}" for key in TOKENS))
        elif not same_service or not history:
            print("No matching events confirmed. Silence is not failure.")
    link, paired, claim, node = original
    last_link, last_pair, last_claim, current_node = station()
    same = bool(boot and boot == later and link and link == last_link)
    if events and not handoff_only:
        print("Peer Wi-Fi, first boot minute:", early if same and early else "Unavailable. Decision unknown.")
    awdl = bool(same and paired and paired == last_pair and claim is not None and claim == last_claim
                and peer.discovery_closed(node, current_node, required=claim[2]))
    print("Marvell link present:", same)
    if not handoff_only:
        print("Stable AWDL pair, Apple claim and binding confirmed:", awdl)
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
        if events:
            print("Local clipboard availability records, last three minutes:",
                  offers if offers is not None and later == boot else "unknown",
                  "(not copies or receipt; missing records are inconclusive)")
        print("Local AirDrop service listener:", airdrop, "(not transport)")
        print("Local prerequisites only. Apple Account, peer reception and paste not checked.")
        return 0 if all((healthy, stable, same, all(processes), enabled, advertising, scanning, activity)) else 77
    if not awdl:
        print("AirDrop transport not confirmed. Finder discovery alone is insufficient.")
    return 0 if healthy and stable and awdl and all(processes) and enabled else 77
