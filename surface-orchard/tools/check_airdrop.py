"""Check local Wi-Fi and AirDrop prerequisites without scans, peers or transfers."""
import fcntl
import json
import os
from pathlib import Path
import re
import socket
import struct
import subprocess
import sys
import tempfile

from bluetooth_health import system_profile
from orchard_postboot import COMPUTE_REVISIONS, STATION_REVISIONS, marvell_interface, registry, report
from fusion_state import (BIND_PROFILES, DESKTOP_MARKERS, HANDOFF_PROFILES, ROLE_RESULT,
                          automatic_profile, profile_name, role_note, station_matches, wifi_status)

PEER_CLASSES = ("IO80211Interface", "IO80211VirtualInterface", "IO80211AWDLInterface")


def peer_name(value):
    """Same canonical prefix and signed unit range as PeerPortReport."""
    return (isinstance(value, str) and bool(re.fullmatch(r"awdl(?:0|[1-9][0-9]{0,9})", value))
            and int(value[4:]) <= 0x7fffffff)


def interface(nodes):
    if not isinstance(nodes, list) or len(nodes) != 1 or not isinstance(nodes[0],dict):
        return None
    node = nodes[0]
    if (node.get("IOObjectClass") != "MarvellW8897Controller" or
            node.get("CFBundleIdentifier") != "brainworks.driver.MarvellW8897" or
            node.get("IOPCIPrimaryMatch") != "0x2b3811ab" or
            not isinstance(node.get("IORegistryEntryChildren"),list)):
        return None
    children = node["IORegistryEntryChildren"]
    classes = ("IOEthernetInterface", "IO80211Interface", "OrchardPort")
    ports = [n.get("BSD Name") for n in children if isinstance(n,dict)
             and n.get("IOObjectClass") in classes
             and not (n.get("IOObjectClass") in PEER_CLASSES and peer_name(n.get("BSD Name")))]
    native = [n for n in children if isinstance(n,dict) and n.get("IOObjectClass") == "OrchardPort"]
    stations = [n for n in children if isinstance(n,dict) and n.get("IOObjectClass") == "OrchardInfra"]
    if native or stations or "OrchardNativeController" in node or "OrchardNativePort" in node:
        if (node.get("OrchardNativeController") is not True or node.get("OrchardNativePort") is not True or
                "OrchardNoticeError" in node or "OrchardStationStopped" in node or
                len(native) != 1 or len(stations) != 1 or native[0].get("OrchardStationReady") is not True or
                stations[0].get("IOInterfaceName") != native[0].get("BSD Name")):
            return None
    if len(ports)==1 and isinstance(ports[0],str) and re.fullmatch(r"en[0-9]+",ports[0]):
        return ports[0]
    return None


def port_identity(nodes):
    """An en number can be recycled between two reads of SystemConfiguration."""
    name = interface(nodes)
    if not name:
        return None
    children = nodes[0]["IORegistryEntryChildren"]
    ports = [c for c in children if isinstance(c, dict) and c.get("BSD Name") == name]
    if len(ports) != 1:
        return None
    objects = [nodes[0], ports[0]]
    if ports[0]["IOObjectClass"] == "OrchardPort":
        objects.extend(c for c in children if isinstance(c,dict) and c.get("IOObjectClass") == "OrchardInfra")
    ids = tuple(obj.get("IORegistryEntryID") for obj in objects)
    if not all(type(i) is int and 0 < i < 1 << 64 for i in ids) or len(set(ids)) != len(ids):
        return None
    return name, ids, ports[0]["IOObjectClass"]


def linked_port(nodes):
    identity = port_identity(nodes)
    if not identity or identity[2] != "OrchardPort":
        return None
    # IONetworkMedium: valid (IFM_AVALID) and active (IFM_ACTIVE).
    status = nodes[0].get("IOLinkStatus")
    return identity if type(status) is int and 0 <= status <= 0xffffffff and status & 3 == 3 else None


# Darwin LP64 ifmediareq is packed at four bytes, including its final pointer.
# Ask only for the summary; never provide an address for the media list.
MEDIA_REQ = struct.Struct("=16sIIIIiQ")
GET_MEDIA = 0xc02c6938  # SIOCGIFMEDIA
WIFI_TYPE = 0x80
ROLE_REQ = struct.Struct("=16sI12x")
GET_ROLE = 0xc02069ad  # SIOCGIFFUNCTIONALTYPE
INFRA_ROLE, AWDL_ROLE = 3, 4


def bsd_role(name):
    """Darwin's functional type is independent of the active medium."""
    if (sys.platform != "darwin" or struct.calcsize("P") != 8 or
            not isinstance(name, str) or
            not (re.fullmatch(r"en[0-9]{1,13}", name) or peer_name(name))):
        return None
    request = ROLE_REQ.pack(name.encode("ascii"), 0)
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            answer = fcntl.ioctl(sock.fileno(), GET_ROLE, request)
        port, role = ROLE_REQ.unpack(answer)
    except (OSError, struct.error, TypeError):
        return None
    return role if port == request[:16] else None


def bsd_role_note(role):
    return {None: "unavailable", 0: "unknown", 2: "wired",
            INFRA_ROLE: "Wi-Fi station", AWDL_ROLE: "Wi-Fi AWDL"}.get(role, "other")


def bsd_medium(name):
    if (sys.platform != "darwin" or struct.calcsize("P") != 8 or
            not isinstance(name, str) or not re.fullmatch(r"en[0-9]{1,13}", name)):
        return None
    request = MEDIA_REQ.pack(name.encode("ascii"), 0, 0, 0, 0, 0, 0)
    try:
        with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
            answer = fcntl.ioctl(sock.fileno(), GET_MEDIA, request)
        port, selected, _, status, active, count, address = MEDIA_REQ.unpack(answer)
    except (OSError, struct.error, TypeError):
        return None
    if port != request[:16] or count <= 0 or address:
        return None
    return selected & 0xe0, active & 0xe0, status & 3


def medium_note(sample):
    if sample is None:
        return "BSD medium unavailable. Peer Wi-Fi classification not confirmed."
    selected, active, status = sample
    names = {0x20: "Ethernet", WIFI_TYPE: "IEEE 802.11"}
    live = names.get(active, "other") if status == 3 else "no active link"
    line = f"BSD medium: selected {names.get(selected, 'other')}, active {live}."
    if selected != WIFI_TYPE:
        return line + " The wireless trial expects IEEE 802.11 even before join."
    return line + " This alone does not establish a peer."


def peer_identity(nodes):
    """A name cannot distinguish a restarted peer from the original service."""
    original = port_identity(nodes)
    if not original or original[2] != "OrchardPort":
        return None
    pending = [(item, True) for item in nodes[0]["IORegistryEntryChildren"]]
    pair = {}
    peer = None
    while pending:
        item, direct = pending.pop()
        if not isinstance(item, dict):
            return None
        children = item.get("IORegistryEntryChildren", [])
        if not isinstance(children, list):
            return None
        pending.extend((child, False) for child in children)
        kind = item.get("IOObjectClass")
        orchard = kind in ("OrchardPeerPort", "OrchardPeerInterface")
        names = [item[k] for k in ("BSD Name", "IOBSDName") if k in item]
        visible = item.get("IOInterfaceName")
        if not orchard and not any(isinstance(n, str) and n.startswith("awdl") for n in names):
            continue
        # The Orchard implementation registers two different children. The
        # BSD name belongs to the Ethernet port, not its Skywalk companion.
        if kind == "OrchardPeerInterface":
            names.append(visible)
        if not names or not peer_name(names[0]) or any(n != names[0] for n in names):
            return None
        name = names[0]
        number = item.get("IORegistryEntryID")
        if (type(number) is not int or not 0 < number < 1 << 64 or number in original[1] or
                ("IOInterfaceName" in item and visible != name)):
            return None
        if orchard:
            if not direct or kind in pair or peer:
                return None
            if kind == "OrchardPeerPort" and item.get("HiddenInterface") is not True:
                return None
            if kind == "OrchardPeerInterface" and (
                    item.get("IOInterfaceNamePrefix") != "awdl" or
                    type(item.get("IOInterfaceUnit")) is not int or item["IOInterfaceUnit"] != int(name[4:])):
                return None
            pair[kind] = name, number
        elif pair or peer or kind not in PEER_CLASSES:
            return None
        else:
            peer = name, kind, number
    if pair:
        if len(pair) != 2:
            return None
        name, port = pair["OrchardPeerPort"]
        other, sky = pair["OrchardPeerInterface"]
        return (name, "OrchardPeerPort", port, sky) if name == other and port != sky else None
    return peer


def bluetooth_identity():
    controllers = registry("-c", "IOBluetoothHCIController", 1)
    if (not isinstance(controllers, list) or len(controllers) != 1 or not isinstance(controllers[0], dict)
            or controllers[0].get("BluetoothTransportConnected") is not True
            or controllers[0].get("Built-In") is not True):
        return None
    number = controllers[0].get("IORegistryEntryID")
    return number if type(number) is int and 0 < number < 1 << 64 else None


def powered_controller(*, diagnostic=False):
    controller_id = bluetooth_identity()
    if controller_id is None:
        return None
    # Never echo the profiler response: it may also contain paired device names.
    try:
        raw = system_profile("SPBluetoothDataType", timeout=15)
        entries = json.loads(raw)["SPBluetoothDataType"]
        if not isinstance(entries, list) or len(entries) != 1:
            return None
        controller = entries[0]["controller_properties"]
        if controller_id != bluetooth_identity():
            return None
        transport, state = controller["controller_transport"], controller["controller_state"]
        if diagnostic:
            # A connected USB HCI in IOKit can coexist with a powered-off PCIe fallback.
            name = transport if transport in ("USB", "PCIe", "UART") else "unconfirmed"
            power = {"attrib_on": "on", "attrib_off": "off"}.get(state, "unconfirmed")
            print(f"macOS Bluetooth selection: {name}, power: {power}.")
        if state == "attrib_on" and transport == "USB":
            return controller_id
    except (KeyError, TypeError, OSError, ValueError, subprocess.SubprocessError):
        pass
    return None


def bluetooth_ready():
    return powered_controller() is not None


def valid_counts(values):
    finished, failed, continued, rows, parsed, matched, posted, done = values
    return (min(values) >= 0 and max(failed, continued, done) <= finished and
            finished-done <= failed and posted <= matched <= parsed <= rows <= finished*200)


def scan_totals(node):
    """Snapshot of the station queue only. Reused tables can include older rows."""
    raw = node.get("OrchardScanTotals")
    if not isinstance(raw, bytes) or len(raw) != 36:
        return None
    version, *values = struct.unpack("<9I", raw)
    if version != 1 or not values[0] or not valid_counts(values):
        return None
    return tuple(values)


JOIN_STEPS = ("none", "latency", "address", "readback", "identity", "decode", "stale", "lookup",
              "duplicate", "channel", "filter", "policy", "missing", "submit", "pending", "associated",
              "rejected", "extended", "linkUpdate", "qos")


PERSONAL_STEPS = JOIN_STEPS + ("candidate", "specification", "advertisement", "authentication",
                               "material", "overrideIE")
SESSION_FAILURES = ("none", "scan", "clear IE", "authentication mode", "cipher mode",
                    "key setup", "embedded supplicant", "RSN", "BSS lookup", "BSS start",
                    "timeout", "missing", "ambiguous", "changed", "lookup changed", "unexpected peer")
SESSION_LABELS = ("TX calls", "queued", "completed", "failed", "RX calls", "delivered",
                  "RX work", "RX data", "TX work", "associations", "port releases",
                  "disconnects", "confirmed selections", "join failures")


ASSOCIATION_REASONS = ("unclassified", "firmware association error", "unhandled authentication response",
                       "authentication refused", "association response timeout", "authentication response timeout",
                       "firmware authentication error", "association rejected")


POWER_LABELS = ("Off requests", "On requests", "scan waits", "disconnect or busy waits",
                "reversed", "submitted", "confirmed Off", "confirmed On", "refused",
                "expired", "failed")


def power_totals(node, *, revision):
    """Station queue snapshot. Do not turn a submission into a radio indication."""
    raw = node.get("OrchardPowerTotals")
    if revision not in ("binding-13","binding-18") or not isinstance(raw, bytes) or len(raw) != 48:
        return None
    version, *counts = struct.unpack("<12I", raw)
    off, on, scans, drains, reversed_, started, down, up, refused, expired, failed = counts
    requests = on + off
    queued = scans + drains
    if (version != 1 or not requests or queued > off or reversed_ + expired > queued or
            down + reversed_ + expired > off or up + reversed_ > on or
            down + up > started or started + refused + reversed_ + expired > requests or
            down + up + refused + reversed_ + expired + failed > requests):
        return None
    return tuple(counts)


def association_totals(node, *, revision):
    raw = node.get("OrchardAssociationFailures")
    if revision not in ("binding-12","binding-13","binding-18") or not isinstance(raw,bytes) or len(raw)!=40:
        return None
    version,last,*values=struct.unpack("<10I",raw)
    kind,code=divmod(last,65536)
    if (version!=1 or kind>=len(ASSOCIATION_REASONS) or code>255 or bool(kind)!=bool(code) or
            (kind and not values[kind]) or (kind==4 and code!=1) or (kind==5 and code!=2)):
        return None
    return tuple(values),ASSOCIATION_REASONS[kind],code


def session_totals(node, *, revision):
    """A sample taken by the manual status call. Counters can advance independently."""
    raw = node.get("OrchardSessionTotals")
    if revision not in ("binding-11","binding-12","binding-13","binding-18") or not isinstance(raw,bytes) or len(raw)!=64:
        return None
    version,*values,failure = struct.unpack("<16I",raw)
    if version!=1 or failure>=len(SESSION_FAILURES) or (values[-1] and not failure):
        return None
    return (*values,SESSION_FAILURES[failure])


def join_totals(node, *, revision="binding-8"):
    """Keep decision codes bound to the loaded revision, not just the byte length."""
    raw = node.get("OrchardJoinTotals")
    if not isinstance(raw, bytes) or len(raw) != 44:
        return None
    version, latency, addresses, writes, verified, faults, candidates, submitted, connected, step, rc = (
        struct.unpack("<11I", raw))
    steps = {("binding-8",1):JOIN_STEPS, ("binding-9",2):PERSONAL_STEPS,
             ("binding-10",2):PERSONAL_STEPS, ("binding-11",2):PERSONAL_STEPS,
             ("binding-12",2):PERSONAL_STEPS+("cooldown",),
             ("binding-13",2):PERSONAL_STEPS+("cooldown",),
             ("binding-18",2):PERSONAL_STEPS+("cooldown",)}.get((revision,version))
    if (not steps or not 0 < step < len(steps) or faults > 1 or
            not verified+faults <= writes <= addresses or not connected <= submitted <= candidates):
        return None
    return (latency, addresses, writes, verified, faults, candidates, submitted, connected, steps[step], rc)


def join_hint(counts):
    """Explain a recorded selection without inferring the current association or a bad password."""
    faults, selected, submitted, connected, step, rc = counts[4:]
    if faults or not selected:
        return None
    if step == "rejected" and rc and submitted > connected:
        return "A submitted join did not complete. This does not identify a password error."
    if step == "pending" and not rc and submitted > connected:
        return "Join handed to MLAN. No completion recorded for that request yet."
    if not rc or selected <= submitted:
        return None
    reason = {
        "decode": "unsupported Apple join record",
        "stale": "scan incomplete or expired",
        "lookup": "scan table unavailable",
        "duplicate": "ambiguous scan result",
        "channel": "channel not allowed",
        "filter": "outside the current scan",
        "missing": "selection no longer in scan results",
        "policy": "candidate or security policy mismatch",
        "candidate": "selected network does not match the scan result",
        "specification": "channel specification mismatch",
        "advertisement": "unsupported security advertisement",
        "authentication": "requested authentication mode not supported",
        "material": "unsupported key format",
        "overrideIE": "unsupported security override",
        "cooldown": "waiting after repeated association failures on this access point",
    }.get(step)
    if not reason:
        return None
    scope = "Last selection" if submitted else "No joins submitted to MLAN. Last selection"
    return f"{scope} refused locally: {reason}. The router did not check this selection."


def scan_interval(before, after):
    last = scan_totals(after)
    first = scan_totals(before) if "OrchardScanTotals" in before else (0,)*8
    if not first or not last:
        return None
    # A restart, counter wrap or missing sample is inconclusive. Even two
    # plausible totals can give an impossible delta during a transition.
    counts = tuple(b-a for a,b in zip(first,last))
    return counts if valid_counts(counts) else None


def scan_hint(mode, result, delta):
    if result == 79:
        return "CoreWLAN returned records but no names to this client. Check the Apple menu separately."
    if result == 80:
        return "No visible record matched the requested name."
    if result == 81:
        return "No matching named record on a 2.4 or 5 GHz channel."
    if result not in (0,78):
        return "No usable CoreWLAN report. Do not infer an empty network list."
    if mode == "--cached":
        return "Cache only; no scan requested." if result == 0 else "Cache empty; no scan requested."
    if mode == "--watch":
        return ("Passive check: named results in the final cache, possibly from an earlier scan."
                if result == 0 else "Passive check: final cache empty. Notification counts alone do not establish a scan.")
    if not delta or not delta[0]:
        return "No new driver batch confirmed. CoreWLAN may return cached results."
    finished, failed, _, rows, parsed, matched, posted, done = delta
    if done != finished or posted != matched:
        return "Not all scan notifications were posted. Check driver notification status."
    if failed:
        return "One or more station batches failed. The interval is incomplete."
    if not rows:
        return "The station reported no table rows in this interval."
    if not parsed:
        return "Table rows were present but none passed the station record parser."
    if not matched:
        return "No parsed records passed channel and scan filters in this interval."
    if result == 78:
        return "The station posted results, but CoreWLAN returned zero records. Check Apple scan completion."
    return "Both driver posts and named CoreWLAN results observed. Association is a separate test."


def show_totals(values, title):
    labels = ("batches", "failed", "continued", "table rows", "parsed", "matched",
              "result posts", "completion posts")
    print(title + ":", ", ".join(f"{k}={n}" for k,n in zip(labels, values)))


def corewlan_scan(mode):
    """Ask the Apple client only. Never start firmware, change power or join."""
    if os.geteuid() == 0 or mode not in ("--cached", "--watch", "--scan", "--target"):
        raise ValueError("Use a desktop user and a supported CoreWLAN operation")
    data = report()
    nodes = registry("-c", "MarvellW8897Controller", 6)
    original = port_identity(nodes)
    if not original or not station_status(data, nodes):
        return 77
    with tempfile.TemporaryDirectory() as temp:
        probe = Path(temp)/"apple-wifi-scan"
        subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("apple_wifi_scan.m"),
                        "-framework", "Foundation", "-framework", "CoreWLAN", "-o", probe],
                       check=True, timeout=60)
        before = registry("-c", "MarvellW8897Controller", 6)
        if port_identity(before) != original:
            print("Station changed before the CoreWLAN request.")
            return 77
        result = subprocess.run([probe, original[0], mode], timeout=90).returncode
        after = registry("-c", "MarvellW8897Controller", 6)
        if port_identity(after) != original:
            print("Station changed during the CoreWLAN request.")
            return 77
        delta = scan_interval(before[0],after[0])
        if delta:
            show_totals(delta, "Interval including background scans")
        print(scan_hint(mode,result,delta))
        return 77 if result in (78,79,80,81) else result


def camera_fault_link(data, nodes):
    """Only describe the kernel link. A failed camera cannot authorize any probe."""
    if (data.get("macos_build") != "24G720" or data.get("fusion_trial") != "unconfirmed" or
            data.get("fusion_gpio_fault") not in ("front", "rear") or
            data.get("marvell_interface_published") is not True):
        return False
    port = linked_port(nodes)
    if (port and port[2] == "OrchardPort" and nodes[0].get("IOPCIUseDeviceMapper") is True and
            nodes[0].get("OrchardStationMapper") == "device-v1"):
        print(f"{port[0]}: Wi-Fi driver reports an active link. Internet access not tested.")
    print(data["fusion_gpio_fault"].capitalize()+" camera GPIO check failed. Device tests paused.")
    return True


def station_status(data, nodes):
    """Report the furthest successful registration stage, not a guessed boot disk."""
    fusion = "fusion_trial" in data
    if fusion:
        if camera_fault_link(data, nodes):
            return False
        print(wifi_status(data))
        if not station_matches(data,nodes):
            return False
        if data.get("fusion_roles"):
            print(role_note(data["fusion_role_result"],data.get("fusion_initial_roles")))
        data = dict(data,marvell_build="native-binding-trial",native_gate="matching",native_revision="binding-18")
    elif data.get("native_revision")=="binding-18":
        return False
    build = data["marvell_build"]
    print("Marvell driver:", build)
    if build == "native-width-blocked":
        print("Loaded binding-5 cannot bind the driver version reliably. No further radio requests.")
        return False
    if build == "native-attach-blocked":
        print("Retired radio. Do not attach or start firmware on this boot.")
        return False
    if build != "native-binding-trial":
        if build == "normal-count-only":
            from check_startup import LEGACY_RADIO
            print(LEGACY_RADIO)
        elif build == "scan-list-trial":
            print("Orchard Ethernet-style driver. Apple Wi-Fi is not provided by this build.")
        return False
    print("Native gate:", data.get("native_gate"))
    if fusion or data.get("native_revision") in STATION_REVISIONS.values():
        print("Running revision:", data["native_revision"])
    if data.get("native_gate") != "matching" or len(nodes) != 1 or not isinstance(nodes[0], dict):
        print("Native controller not confirmed. No request made.")
        return False
    node = nodes[0]
    if "OrchardPowerTotals" in node:
        power = power_totals(node, revision=data.get("native_revision"))
        if power is None:
            print("Unexpected power record. No further checks.")
            return False
        print("Power history (not current state):", ", ".join(
            f"{label}={value}" for label, value in zip(POWER_LABELS, power)))
    if "OrchardSessionTotals" in node:
        sample = session_totals(node,revision=data.get("native_revision"))
        if sample is None:
            print("Unexpected session record. No further checks.")
            return False
        print("Last explicit status sample (cumulative, not link status):",
              ", ".join(f"{k}={n}" for k,n in zip(SESSION_LABELS,sample)))
        print("Last recorded join failure stage:", sample[-1])
    if "OrchardAssociationFailures" in node:
        failures=association_totals(node,revision=data.get("native_revision"))
        if failures is None:
            print("Unexpected association record. No further checks.")
            return False
        values,reason,code=failures
        if any(values):
            print("Association failure sample:",", ".join(
                f"{k}={n}" for k,n in zip(ASSOCIATION_REASONS,values) if n))
            print(f"Last failure: {reason}, status {code}. Not a password diagnosis.")
    if ((fusion or data.get("native_revision") in ("binding-8","binding-9","binding-10","binding-11","binding-12","binding-13"))
            and "OrchardJoinTotals" in node):
        counts = join_totals(node,revision=data["native_revision"])
        if counts is None:
            print("Unexpected join record. No further checks.")
            return False
        labels = ("latency reads", "address requests", "writes", "readbacks", "faults",
                  "selections", "submitted", "driver connections")
        print("Join totals:", ", ".join(f"{k}={n}" for k,n in zip(labels,counts[:8])))
        print(f"Last station step: {counts[8]} (0x{counts[9]:08x}). Traffic not established by these counters.")
        if counts[4]:
            print("Address update unconfirmed. The station is stopped. Do not retry.")
            return False
        hint = join_hint(counts)
        if hint:
            print(hint)
    if node.get("OrchardNativeController") is not True:
        print("Controller startup incomplete.")
    elif "OrchardStationStopped" in node or "OrchardNoticeError" in node:
        print("Station stopped or availability notification failed. Do not retry.")
    elif "MarvellFirmwareBands" not in node:
        print("Controller attached; firmware bands not reported.")
    elif node.get("OrchardNativePort") is not True:
        print("Firmware bands reported; native port not published.")
    elif not marvell_interface(nodes):
        print("Port published; station and BSD binding not confirmed.")
    else:
        print("Firmware and matching station/port binding reported.")
        totals = scan_totals(node)
        if totals:
            show_totals(totals, "Since station start (not distinct networks)")
        return True
    return False


def mapped_station(nodes):
    return any("OrchardStationMapper" in node or ROLE_RESULT in node for node in nodes)


def peer_boot(data, nodes):
    """Read-only identity of the private device build, never a grant."""
    automatic = data.get("fusion_trial") == "auto"
    if (data.get("macos_build")!="24G720" or not data.get("boot_session") or
            data.get("fusion_peer") is not True or
            (data.get("marvell_build") != "native-independent" if automatic else profile_name(data)!="one.cfg") or
            not station_matches(data,nodes) or data.get("fusion_role_result")!=1):
        return None
    bit=nodes[0].get("OrchardPeerFirmwareBit15")
    if type(bit) is not int or bit not in (0,1,2):
        return None
    home36 = automatic and all(data.get(key) is True for key in ("auto_home36", "auto_map", "auto_policy"))
    return (data["boot_session"], data["fusion_station"], data["fusion_initial_roles"], bit, automatic, home36)


def dual_channel(before, current, *, observer=False):
    """Two matching historical reads, never an indication to change channels."""
    bits = [item.get("OrchardPeerFirmwareBit15") for item in (before, current)]
    history = [item.get("OrchardPeerPolicyHistory") for item in (before, current)]
    unknown = "Marvell dual-channel capability or policy record not confirmed."
    if (any(type(bit) is not int or bit not in (1, 2) for bit in bits) or bits[0] != bits[1]):
        return unknown
    if not any("OrchardPeerPolicyHistory" in item for item in (before, current)):
        if bits[0] == 1:
            return "Marvell firmware did not advertise dual-channel support."
        return "Marvell firmware advertises dual-channel support. Active policy unknown."
    if (observer is not True or bits[0] != 2 or history[0] != history[1] or
            any(type(val) is not int or val not in (4, 5, 6) for val in history)):
        return unknown
    last = {4: "not confirmed", 5: "off", 6: "on"}[history[0]]
    return f"Last Marvell dual-channel policy read: {last}. No peer timing or transfer proof."


def _repeatable_uint(before, current, key, low, high):
    x, y = before.get(key), current.get(key)
    return x if type(x) is int and type(y) is int and low <= x <= high and x == y else None


def station_timing(before, current, *, observer=False):
    """Only the paired observer's historical result, never an AWDL RX timestamp."""
    if observer is not True:
        return None
    unknown = "No confirmed station clock pair."
    report = _repeatable_uint(before, current, "OrchardPeerStationTiming", 0, (1 << 64) - 1)
    if (_repeatable_uint(before, current, "OrchardPeerFirmwareBit15", 2, 2) is None or
            _repeatable_uint(before, current, "OrchardPeerPolicyHistory", 5, 6) is None or
            report is None):
        return unknown
    reason = {2 << 56: "failed", 3 << 56: "too slow", 4 << 56: "inconsistent"}.get(report)
    if reason:
        return f"Last station clock pair: {reason}."
    delta, second, first = (report >> 40) & 65535, (report >> 20) & 0xfffff, report & 0xfffff
    # StationClock.h bounds the whole pair to 65 ms with 1 us quantization.
    if (report >> 56 != 5 or not 0 < first <= 1000000 or not 0 < second <= 1000000 or
            not delta or (delta - 1) * 999 > 65000000):
        return unknown
    return (f"Last station clock pair: {first} and {second} ns round trips, "
            f"{delta} us station delta. Not a peer receive timestamp or transfer.")


def channel_observations(before, current, *, observer=False):
    """Only completed, repeatable observations from the map build. Never a grant."""
    if observer is not True:
        return ()

    def matching(key, low, high):
        return _repeatable_uint(before, current, key, low, high)

    if matching("OrchardPeerFirmwareBit15", 2, 2) is None:
        return ("Channel observations unconfirmed.",)
    bits = matching("OrchardPeerMapHistory", 1, 31)
    names = ("stopped", "split", "split with peer on 6, 44 or 149 at 20 MHz",
             "unknown layout", "stale or changing")
    if bits is None:
        events = "No confirmed firmware channel map history."
    else:
        events = "Firmware channel map history only: " + ", ".join(
            name for i, name in enumerate(names) if bits & (1 << i)) + "."
    bins = matching("OrchardPeerReceiptHistory", 0, (1 << 64) - 1)
    if (matching("OrchardPeerPolicyHistory", 5, 6) is None or bins is None or bins >> 56 != 3):
        return events, "No confirmed complete station receipt sample."
    counts = [(bins >> (8 * i)) & 255 for i in range(7)]
    if not 0 < sum(counts) <= 128:
        return events, "No usable station receipt sample."
    names = ("plain", "base pair", "partial", "invalid", "32-bit", "64-bit", "other")
    return events, ("Station RX descriptors: " + ", ".join(
        f"{name}={n}" for name, n in zip(names, counts)) + ". No clock, airtime or transfer proof.")


def creation_history(node):
    """Return a valid cumulative bitset, including a recorded zero."""
    history = node.get("OrchardPeerCreateHistory")
    if type(history) is not int or not 0 <= history < 512:
        return None
    # Only the typed Apple request can record a disposition.
    if history & ~3 and not history & 2:
        return None
    return history


def claimed_history(node):
    # The port pair exists before the Apple request. A returned name
    # alone does not show the daemon received it or that traffic worked.
    history = creation_history(node)
    return history if history is not None and history & 0x103 == 0x103 else None


def binding_complete(data, node):
    """A Skywalk name alone is not a completed desktop bind."""
    handoff = any(data.get(DESKTOP_MARKERS[name]) is True for name in HANDOFF_PROFILES)
    if ("OrchardPeerHandoff" in node or handoff) and (
            type(node.get("OrchardPeerHandoff")) is not int or node["OrchardPeerHandoff"] != 1):
        return False
    key = "OrchardPeerBindHistory"
    if "auto_late" not in data and not any(DESKTOP_MARKERS[name] in data for name in BIND_PROFILES):
        return key not in node  # Pre-desktop builds do not publish these steps.
    profile = automatic_profile(data)
    if (data.get("fusion_trial") != "auto" or type(node.get("OrchardPeerStartHistory")) is not int or
            node["OrchardPeerStartHistory"] != 11):
        return False
    if profile in BIND_PROFILES:
        return type(node.get(key)) is int and node[key] == 3
    return profile in ("run.cfg", "visit.cfg", "steady.cfg") and key not in node


def peer_progress(node):
    history=creation_history(node)
    if not history:
        return "No confirmed peer creation history."
    names=("capability offered","Apple request received","station not ready","other role",
           "registration not current","window expired","address mismatch","creation refused","name returned")
    return "Peer creation history only: "+", ".join(name for i,name in enumerate(names) if history&(1<<i))+"."


# Key order follows OrchardPredict* and OrchardAction* in the One driver.
# The pump publishes a sample, not the underlying RX/clock records.
DISCOVERY_PHASES = (
    None, "worker busy", "listening", "awaiting independent RX clock observations",
    "measurement collected", "reading station clock pair", "waiting for local window",
    "window requested", "observation retired", "handing off receipt", "opening filter",
    "closing filter", "worker queued", "receipt latched", "reading leading station clock",
    "reading trailing station clock",
)
FILTER_STEPS = ("baseline", "installation", "readback", "recovery", "removal", "verification")


def _discovery(node):
    sample=node.get("OrchardPeerDiscovery")
    if type(sample) is not int or sample>>24 not in (0x10,0x11) or claimed_history(node) is None:
        return None
    flags,action,step,phase=sample&31,(sample>>8)&255,(sample>>16)&15,(sample>>20)&15
    reasons=sample&0xe0
    if (reasons and (sample>>24!=0x11 or not flags&4)) or (reasons&128 and not flags&8):
        return None
    transfer=1<=action<=4
    if not phase or action>7 or step>=len(FILTER_STEPS) or (step and not transfer):
        return None
    status={1:"request queued",3:"action filter opened",7:"management frame received",
            15:"Apple discovery header received",31:"timed Apple candidate received"}.get(flags)
    # These fields are sampled with separate loads. A transition is not
    # evidence that the next worker has received all of its inputs.
    if (not status or (action==5 and not flags&2) or
            (phase in (2,14) and not flags&2) or
            (phase in (3,4,5,6,7,9,13,15) and flags!=31)):
        return None
    return status, action, step, phase, transfer, reasons


def peer_discovery(node):
    """No address or payload. A filter receipt never proves an AirDrop."""
    if node.get("OrchardPeerDiscovery") is None:
        return "No on-channel discovery report."
    fields = _discovery(node)
    if not fields:
        return "Unconfirmed on-channel discovery report."
    status, action, step, phase, transfer, reasons = fields
    close={6:"filter removed",7:"filter state uncertain"}.get(action,"removal not confirmed")
    worker=DISCOVERY_PHASES[phase]
    if transfer:
        state=("sent","response","complete","failed")[action-1]
        worker+=f"; filter {FILTER_STEPS[step]} {state}"
    notes=""
    if reasons:
        labels=((32,"missing or unsupported radio header"),(64,"integrity not confirmed"),
                (128,"unusable RX timestamp"))
        notes=" Rejections across this window: "+", ".join(note for bit,note in labels if reasons&bit)+"."
    return f"On-channel discovery: {status}; {worker}; {close}.{notes} No timing or transfer proof."


def discovery_closed(before, current, *, required=False):
    """On Run a claim needs positive filter cleanup. Older stations can lack the property."""
    key = "OrchardPeerDiscovery"
    if key not in before and key not in current:
        return not required
    if (_repeatable_uint(before, current, key, 0, 0xffffffff) is None or
            claimed_history(before) != claimed_history(current)):
        return False
    fields = _discovery(current)
    # Released is published separately from the worker's next phase.
    # Ignore torn or intermediate words, even when a name has been returned.
    return bool(fields and fields[1] == 6 and fields[3] in (4, 5, 6, 7, 8, 9))


def follow_history(before, current):
    key = "OrchardPeerFollow"
    if key not in before and key not in current:
        return None
    word = _repeatable_uint(before, current, key, 0x51000001, 0x5100003f)
    claim = claimed_history(before)
    stages = {1: "observed direct master", 3: "local phase measured",
              5: "Apple chose the peer; no matching local phase",
              7: "Apple chose the measured peer", 15: "six timing controls applied",
              31: "local clock checks completed", 63: "one data window published"}
    if not word or claim is None or claim != claimed_history(current) or word & 63 not in stages:
        return "No stable peer election history."
    return f"Peer timing history: {stages[word & 63]}. Not proof of a transfer."


def home_receipts(before, current):
    """Observation order at the receiver, not the order in the air."""
    key = "OrchardPeerHomeReceipts"
    if key not in before and key not in current:
        return None
    word = _repeatable_uint(before, current, key, 0x31000000, 0x4fffffff)
    stage = _repeatable_uint(before, current, "OrchardPeerDiscovery", 0x11000000, 0x11ffffff)
    unknown = "No stable station receipt classes during discovery."
    if (word is None or stage is None or word & 0x808000 or not stage & 2 or (word ^ stage) & 255
            or not _discovery(current) or claimed_history(before) != claimed_history(current)):
        return unknown
    note = ""
    if word >> 28 == 4:
        quality = (word >> 24) & 15
        if bool(quality) != bool(stage & 128):
            return unknown
        if quality:
            problems = ("no reported accuracy", "unsupported format", "invalid counter interval",
                        "air position conversion refused")
            note = " Rejected action times: " + ", ".join(
                issue for i, issue in enumerate(problems) if quality & (1 << i)) + "."
    elif word >> 24 != 0x31:
        return unknown
    first, last = (word >> 8) & 127, (word >> 16) & 127
    labels = ("plain", "base pair", "partial", "invalid", "32-bit", "64-bit", "other")

    def names(bits):
        return ", ".join(name for i, name in enumerate(labels) if bits & (1 << i)) or "none recorded"

    if not stage & 16:
        return unknown if last else f"Station RX classes during discovery: {names(first)}. No timed candidate.{note}"
    overlap = names(first & last & 0x30)
    return (f"Station RX classes before timed candidate: {names(first)}; after: {names(last)}. "
            f"Timestamp widths on both sides: {overlap}. Not a calibrated clock or a transfer.{note}")


def setup_progress(before, current):
    """Local preferences are historical. Idle setup can precede association."""
    key = "OrchardPeerSetupHistory"
    if key not in before and key not in current:
        return None
    seen = creation_history(before)
    bits = _repeatable_uint(before, current, key, 1, 0x7fff)
    required = ((0x3fe, 1), (4, 3), (128, 11), (512, 9), (1024, 255))
    if (seen is None or seen & 3 != 3 or seen != creation_history(current) or bits is None or
            any(bits & mask and bits & prior != prior for mask, prior in required)):
        return "No stable local peer settings history."
    stages = ("cluster", "election ID", "metric", "preferred channel", "signal thresholds",
              "rate", "presence", "local root", "timing", "channel proposal", "local defaults complete",
              "enable requested, waiting for timing", "disable accepted", "unsupported value", "readback")
    summary = ", ".join(name for i, name in enumerate(stages) if bits & (1 << i))
    return f"Idle peer setup history: {summary}. No synchronization or transfer proof."


def start_progress(before, current):
    """The last completed attachment step survives teardown. It is not link state."""
    key = "OrchardPeerStartHistory"
    if key not in before and key not in current:
        return None
    steps = ("owner admitted", "peer configured", "provider attached", "registration initialized",
             "registration allocated", "Skywalk started", "controller and role verified",
             "BSD port configured", "network attached", "port published", "paired port observed")
    stage = _repeatable_uint(before, current, key, 1, len(steps))
    if stage is None:
        return "No stable peer startup history."
    bind = "OrchardPeerBindHistory"
    if bind in before or bind in current:
        substeps = ("BSD registered", "peer address verified", "Apple interface bound")
        sub = _repeatable_uint(before, current, bind, 1, len(substeps))
        if sub is None or stage < 10 or (stage == 11 and sub != 3):
            return "No stable BSD binding history."
        return f"Last peer startup step: {steps[stage-1]} ({stage}/{len(steps)}); {substeps[sub-1]}. Not link proof."
    return f"Last peer startup step: {steps[stage-1]} ({stage}/{len(steps)}). Not link proof."


def explain_handoff(before, current):
    """A one-shot grant is not a port, a paired peer or an Apple claim."""
    key = "OrchardPeerHandoff"
    if key not in before and key not in current:
        return None   # Earlier drivers only reported steps after admission.
    outcomes = ("station worker queued the peer owner", "device or power transition",
                "station no longer authorized and published", "missing or changed join",
                "clock changed or request expired", "home association or reservation refused",
                "peer owner refused startup", "station address not verified at publication",
                "no publication timestamp", "no verified first home at publication",
                "station token or probe owner unavailable", "probe occupied or cancelled",
                "startup identity unavailable", "port generation changed",
                "missing or duplicate association response", "link lost or association changed",
                "unsupported primary channel", "connected event, channel or token not confirmed",
                "connection changed during publication")
    stage = _repeatable_uint(before, current, key, 1, len(outcomes))
    if stage is None:
        print("No stable station handoff result. Do not repeat this request.")
        return False
    print(f"Station handoff: {outcomes[stage-1]}. Not a peer link. Do not repeat this request.")
    return stage == 1


def explain_creation(before, current):
    if explain_handoff(before, current) is False:
        return False
    startup = start_progress(before, current)
    if startup:
        print(startup)
    history = creation_history(before)
    if history is None or history != creation_history(current):
        print("No stable peer creation history.")
        return False
    if not history:
        print("No peer capability offer recorded. Bluetooth discovery can still work without a peer link.")
        return False
    print(peer_progress(current))
    settings = setup_progress(before, current)
    if settings:
        print(settings)
    if history == 1:
        print("Capability offered, but no Apple creation request recorded.")
    elif not history & 256:
        print("Apple request recorded, but no interface name returned.")
    elif not history & 1:
        print("No verified capability offer for the returned name.")
    if claimed_history(current) is None:
        return False
    key = "OrchardPeerDiscovery"
    if ((key in before or key in current) and
            _repeatable_uint(before, current, key, 0, 0xffffffff) is None):
        print("On-channel discovery changed or was not confirmed.")
    else:
        print(peer_discovery(current))
        classes = home_receipts(before, current)
        if classes:
            print(classes)
        timing = follow_history(before, current)
        if timing:
            print(timing)
    return True


def explain_survey(nodes, original):
    # A matching second address is never a virtual port or permission.
    before = report()
    if camera_fault_link(before, nodes):
        print("No AirDrop test. An active station alone is not peer Wi-Fi.")
        return
    if (before.get("macos_build") != "24G720" or not before.get("boot_session") or
            not station_matches(before, nodes)):
        print("Mapped station startup not confirmed. No AirDrop check.")
        return
    current = registry("-c", "MarvellW8897Controller", 6)
    after = report()
    if (port_identity(current) != original or not station_matches(before, current) or
            not station_matches(after, current) or
            any(before.get(k) != after.get(k) for k in ("macos_build", "boot_session", "fusion_station_only"))):
        print("Mapped station or firmware role changed. No AirDrop result.")
        return
    if before.get("fusion_roles"):
        print(role_note(before["fusion_role_result"],before.get("fusion_initial_roles")))
        print("After joining Wi-Fi, ./orchard wifi-link checks the current channel without scanning.")
    else:
        print("No second firmware address survey in this build.")
    if before.get("fusion_peer") is True:
        boot=peer_boot(before,nodes)
        pair=peer_identity(current)
        claimed = False
        if boot and boot==peer_boot(after,current):
            print(dual_channel(nodes[0],current[0],
                               observer=before.get("auto_policy") is True and after.get("auto_policy") is True))
            observer = all(snap.get("auto_map") is True and snap.get("auto_policy") is True
                           for snap in (before, after))
            for line in channel_observations(nodes[0], current[0], observer=observer):
                print(line)
            timing = station_timing(nodes[0], current[0], observer=observer)
            if timing:
                print(timing)
            if (not pair and before.get("auto_late") is True and after.get("auto_late") is True
                    and all(k not in node for node in (nodes[0], current[0]) for k in
                            ("OrchardPeerStartHistory", "OrchardPeerCreateHistory", "OrchardPeerSetupHistory",
                             "OrchardPeerBindHistory", "OrchardPeerHandoff"))):
                print("No peer startup recorded. A submitted request may leave no history. Do not repeat it.")
            else:
                claimed = explain_creation(nodes[0], current[0])
        if (claimed and pair and pair[1]=="OrchardPeerPort" and
                peer_identity(nodes)==pair and linked_port(nodes)==linked_port(current)==original):
            if not binding_complete(before, nodes[0]) or not binding_complete(after, current[0]):
                print("Desktop binding incomplete or changed. No AirDrop result.")
                return None
            if not discovery_closed(nodes[0], current[0],
                                    required=before.get("auto_late") is True or after.get("auto_late") is True):
                print("Discovery filter release not confirmed. Stop; do not repeat the peer request.")
                return None
            return boot
        print("No stable paired Marvell BSD and Skywalk peer on the active station.")
        if boot:
            print("Marvell Bluetooth USB powered:", "yes" if powered_controller() else "not confirmed")
        return None
    print("This station-only driver does not implement Apple's peer Wi-Fi transport.")


def unchanged_peer(nodes, peer, boot, claim):
    if peer_identity(nodes)!=peer:
        return False
    if boot is None:
        return not mapped_station(nodes)
    live = report()
    return bool(peer and peer[1]=="OrchardPeerPort" and linked_port(nodes) and
                claim is not None and claimed_history(nodes[0])==claim and live and
                peer_boot(live,nodes)==boot and binding_complete(live, nodes[0]))


def observe(*, station_only=False, expected_link=None, review_service=False, require_home=False):
    if require_home and expected_link is None:
        raise ValueError("The peer channel check needs a joined station")
    if review_service and (not station_only or expected_link is not None):
        raise ValueError("Review the service separately from link or sharing checks")
    if expected_link is not None and not station_only:
        raise ValueError("A link check needs the station probe")
    if station_only:
        data = report()
    nodes = registry("-c","MarvellW8897Controller",6)
    if station_only and not station_status(data, nodes):
        return 77
    identity = linked_port if expected_link is not None else port_identity
    original = identity(nodes)
    if expected_link is not None and expected_link != original:
        print("Native link changed or inactive. No CoreWLAN check.")
        return 77
    if not original:
        if not station_only and not nodes and registry("-c","OrchardGP106Qualification",1):
            current = report()
            if "fusion_trial" in current or current.get("compute_trial") in COMPUTE_REVISIONS.values():
                print(wifi_status(current) if "fusion_trial" in current else
                      "Isolated GTX boot: no Marvell station or peer Wi-Fi. Normal macOS has the station driver.")
                print("The AirDrop menu item alone does not provide a peer connection.")
                return 77
        print("No unique Surface Marvell network port. No interface guessed.")
        return 77
    name = original[0]
    print("Surface Marvell port:", name, flush=True)
    medium = station_role = None
    if original[2] == "OrchardPort" and (not station_only or expected_link is not None):
        station_role = bsd_role(name)
        print("BSD station role:", bsd_role_note(station_role))
        medium = bsd_medium(name)
        print(medium_note(medium))
    boot = None
    if station_only:
        if data.get("auto_home36") is True:
            boot = peer_boot(data, nodes)
        if require_home and (not boot or boot[3:] != (2, True, True)):
            print("No matching desktop peer station. No channel or peer request.")
            return 77
    else:
        if mapped_station(nodes):
            boot=explain_survey(nodes, original)
            if not boot:
                return 77
        peer = peer_identity(nodes)
        peer_role = bsd_role(peer[0]) if peer else None
        if peer:
            print("BSD peer role:", bsd_role_note(peer_role))
        claim = claimed_history(nodes[0]) if boot else None
        bt = powered_controller()
        print("Built-in Bluetooth transport connected and powered:", "yes" if bt else "not confirmed")
        print("Peer under the Marvell controller:", peer[0] if peer else "not confirmed", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        probe=Path(temp)/"apple-wifi-preflight"
        subprocess.run(["/usr/bin/xcrun","clang","-fobjc-arc","-Wall","-Wextra","-Werror",
                        *(["-DORCHARD_HOME_36"] if boot and boot[-1] is True else []),
                        *(["-DORCHARD_NO_PEER_HINT"] if not boot else []),
                        Path(__file__).with_name("apple_wifi_preflight.m"),
                        "-framework","AppKit","-framework","CoreWLAN","-framework","SystemConfiguration",
                        "-o",probe],check=True,timeout=60)
        current = registry("-c","MarvellW8897Controller",6)
        if identity(current) != original:
            print("Port changed while preparing the check.")
            return 77
        if not station_only and (not unchanged_peer(current,peer,boot,claim) or
                                 (boot and not discovery_closed(nodes[0], current[0]))):
            print("Peer interface or discovery state changed while preparing the check.")
            return 77
        flag = "--review-service" if review_service else "--link" if expected_link is not None else "--station-only"
        if require_home:
            flag = "--peer-link"
        args = [probe, name]
        if station_only:
            args.append(flag)
        elif peer:
            args.extend(("--awdl", peer[0]))
        result = subprocess.run(args,timeout=20).returncode
        if result:
            return result
        current = registry("-c","MarvellW8897Controller",6)
        if identity(current) != original:
            print("Port changed during the check.")
            return 77
        if station_only:
            if "fusion_trial" in data:
                latest = report()
                if not station_matches(latest,current) or (boot and peer_boot(latest,current) != boot):
                    print("Fusion station changed during the check.")
                    return 77
            if not marvell_interface(current):
                return 77
            if expected_link is not None:
                print("Marvell active link and CoreWLAN station channel confirmed.")
            else:
                print("Native service and radio power confirmed. No join, traffic or AirDrop test.")
            return 0
        if not peer or not bt or not unchanged_peer(current,peer,boot,claim) or powered_controller() != bt:
            print("Stable Marvell peer and powered Bluetooth not confirmed.")
            return 77
        if boot and not discovery_closed(nodes[0], current[0]):
            print("Discovery filter release changed. Stop; do not repeat the peer request.")
            return 77
        if medium != (WIFI_TYPE, WIFI_TYPE, 3) or bsd_medium(name) != medium:
            print("Stable IEEE 802.11 media not confirmed on the Marvell port.")
            return 77
        if ((station_role, peer_role) != (INFRA_ROLE, AWDL_ROLE) or
                bsd_role(name) != station_role or bsd_role(peer[0]) != peer_role):
            print("Stable Wi-Fi station and AWDL roles not confirmed on the Marvell ports.")
            return 77
        print("Local prerequisites stayed present. An iPhone transfer is still required.")
        return 0
