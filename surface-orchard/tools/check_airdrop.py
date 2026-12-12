"""Check local AirDrop prerequisites. Do not request a peer list or a transfer."""
from pathlib import Path
import re
import subprocess
import tempfile

from orchard_postboot import registry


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
    ports = [n.get("BSD Name") for n in children
             if isinstance(n,dict) and n.get("IOObjectClass") in classes]
    if any(isinstance(n,dict) and n.get("IOObjectClass") == "OrchardPort" for n in children):
        if (node.get("OrchardNativeController") is not True or node.get("OrchardNativePort") is not True or
                len([n for n in children if isinstance(n,dict) and n.get("IOObjectClass") == "OrchardInfra"]) != 1):
            return None
    if len(ports)==1 and isinstance(ports[0],str) and re.fullmatch(r"en[0-9]+",ports[0]):
        return ports[0]
    return None


def observe():
    nodes = registry("-c","MarvellW8897Controller",2)
    name = interface(nodes)
    if not name:
        print("No unique Surface Marvell network port. No interface guessed.")
        return 77
    print("Surface Marvell port:", name, flush=True)
    with tempfile.TemporaryDirectory() as temp:
        probe=Path(temp)/"apple-wifi-preflight"
        subprocess.run(["/usr/bin/xcrun","clang","-fobjc-arc","-Wall","-Wextra","-Werror",
                        Path(__file__).with_name("apple_wifi_preflight.m"),
                        "-framework","AppKit","-framework","CoreWLAN","-framework","SystemConfiguration",
                        "-o",probe],check=True,timeout=60)
        return subprocess.run([probe,name],timeout=20).returncode
