"""Optional, explicitly requested Marvell HTTPS test. No scanning or network changes."""
from ipaddress import IPv4Address
from pathlib import Path
import subprocess
import tempfile

from check_airdrop import interface
from orchard_postboot import registry


def station():
    nodes = registry("-c", "MarvellW8897Controller", 2)
    name = interface(nodes)
    if not name:
        return None
    ports = [c for c in nodes[0]["IORegistryEntryChildren"] if isinstance(c, dict) and c.get("BSD Name") == name]
    if len(ports) != 1:
        return None
    ids = tuple(obj.get("IORegistryEntryID") for obj in (nodes[0], ports[0]))
    if not all(type(i) is int and i > 0 for i in ids) or ids[0] == ids[1]:
        return None
    return name, ids, ports[0]["IOObjectClass"]


def ipv4(name):
    try:
        output = subprocess.check_output(["/usr/sbin/ipconfig", "getifaddr", name],
                                         stderr=subprocess.DEVNULL, timeout=5)
        addr = IPv4Address(output.decode("ascii").strip())
    except (OSError, ValueError, subprocess.SubprocessError):
        return None
    if addr.packed[0] in (0, 127) or addr.packed[0] >= 224 or addr.is_link_local:
        return None
    return addr


def verify():
    original = station()
    if not original:
        print("No uniquely identified Marvell port. No HTTPS request.")
        return 77
    name, _, kind = original
    print("Marvell port:", name, kind)
    address = ipv4(name)
    if not address:
        print("No usable Marvell IPv4 address. No HTTPS request.")
        return 77
    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "station-https"
        subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("station_https.c"), "-lcurl", "-o", probe],
                       timeout=60, check=True)
        if station() != original or ipv4(name) != address:
            print("Controller, interface or address changed. No HTTPS request.")
            return 77
        result = subprocess.run([probe, name], input=f"{address}\n".encode("ascii"), timeout=18)
        if result.returncode or station() != original or ipv4(name) != address:
            print("Could not verify Marvell IPv4 HTTPS traffic on a stable interface.")
            return 77
    print("Apple HTTPS test: HTTP 200 via the Marvell port with matching local IPv4.")
    print("This verifies IP traffic only, not CoreWLAN, AirDrop or DNS routing.")
    return 0
