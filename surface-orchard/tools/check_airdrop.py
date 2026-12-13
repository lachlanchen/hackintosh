"""Check local AirDrop prerequisites. Do not request a peer list or a transfer."""
import json
from pathlib import Path
import re
import subprocess
import tempfile

from orchard_postboot import registry

PEER_CLASSES = ("IO80211Interface", "IO80211VirtualInterface", "IO80211AWDLInterface")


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
             and not (n.get("IOObjectClass") in PEER_CLASSES and n.get("BSD Name") == "awdl0")]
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


def peer_on_radio(nodes):
    """Require one actual peer network service inside the validated controller tree."""
    if not interface(nodes):
        return False
    pending = list(nodes[0]["IORegistryEntryChildren"])
    matches = 0
    while pending:
        item = pending.pop()
        if not isinstance(item, dict):
            return False
        children = item.get("IORegistryEntryChildren", [])
        if not isinstance(children, list):
            return False
        pending.extend(children)
        names = [item[k] for k in ("BSD Name", "IOBSDName") if k in item]
        if "awdl0" in names:
            if any(n != "awdl0" for n in names) or item.get("IOObjectClass") not in PEER_CLASSES:
                return False
            matches += 1
    return matches == 1


def bluetooth_ready():
    controllers = registry("-c", "IOBluetoothHCIController", 1)
    if (not isinstance(controllers, list) or len(controllers) != 1 or not isinstance(controllers[0], dict)
            or controllers[0].get("BluetoothTransportConnected") is not True
            or controllers[0].get("Built-In") is not True):
        return False
    # Never echo the profiler response: it may also contain paired device names.
    try:
        raw = subprocess.check_output(["/usr/sbin/system_profiler", "SPBluetoothDataType", "-json"],
                                      timeout=15, stderr=subprocess.DEVNULL)
        entries = json.loads(raw)["SPBluetoothDataType"]
        if not isinstance(entries, list) or len(entries) != 1:
            return False
        controller = entries[0]["controller_properties"]
        return controller["controller_state"] == "attrib_on" and controller["controller_transport"] == "USB"
    except (KeyError, TypeError, OSError, ValueError, subprocess.SubprocessError):
        return False


def observe():
    nodes = registry("-c","MarvellW8897Controller",6)
    name = interface(nodes)
    if not name:
        print("No unique Surface Marvell network port. No interface guessed.")
        return 77
    print("Surface Marvell port:", name, flush=True)
    peer = peer_on_radio(nodes)
    bt = bluetooth_ready()
    print("Built-in Bluetooth transport connected and powered:", "yes" if bt else "not confirmed")
    print("awdl0 under the Marvell controller:", "yes" if peer else "not confirmed", flush=True)
    with tempfile.TemporaryDirectory() as temp:
        probe=Path(temp)/"apple-wifi-preflight"
        subprocess.run(["/usr/bin/xcrun","clang","-fobjc-arc","-Wall","-Wextra","-Werror",
                        Path(__file__).with_name("apple_wifi_preflight.m"),
                        "-framework","AppKit","-framework","CoreWLAN","-framework","SystemConfiguration",
                        "-o",probe],check=True,timeout=60)
        result = subprocess.run([probe,name],timeout=20).returncode
        if result:
            return result
        return 0 if peer and bt else 77
