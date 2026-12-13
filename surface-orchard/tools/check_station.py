"""Check an existing Marvell connection. HTTPS only by explicit request."""
from ipaddress import IPv4Address
from pathlib import Path
import re
import subprocess
import tempfile

from check_airdrop import linked_port, observe, port_identity
from orchard_postboot import registry


def station(*, linked=False):
    lookup = linked_port if linked else port_identity
    return lookup(registry("-c", "MarvellW8897Controller", 2))


def default_port():
    try:
        output = subprocess.check_output(["/sbin/route", "-n", "get", "default"],
                                         stderr=subprocess.DEVNULL, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    ports = re.findall(rb"^[ \t]*interface:[ \t]+([^\s]+)[ \t]*$", output, re.MULTILINE)
    return ports[0] if len(ports) == 1 and re.fullmatch(rb"[a-z]+[0-9]+", ports[0]) else None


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


def connection(*, https=False):
    original = station(linked=True)
    if not original:
        print("No active Marvell native Wi-Fi link. No join or traffic test.")
        return 77
    route = default_port() if https else None
    if https and not route:
        print("No unique IPv4 default interface. No HTTPS request.")
        return 77
    if observe(station_only=True, expected_link=original):
        return 77
    address = ipv4(original[0])
    if not address or station(linked=True) != original:
        print("No stable native link with usable IPv4. No HTTPS request.")
        return 77
    if not https:
        print("Usable Marvell IPv4 address present. No traffic test.")
        return 0
    return _transfer(original, address, route)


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
    return _transfer(original, address)


def _transfer(original, address, route=None):
    name = original[0]

    def current():
        return (station(linked=route is not None) == original and ipv4(name) == address and
                (route is None or default_port() == route))

    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "station-https"
        subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("station_https.c"), "-lcurl", "-o", probe],
                       timeout=60, check=True)
        if not current():
            print("Controller, link, address or default interface changed. No HTTPS request.")
            return 77
        result = subprocess.run([probe, name], input=f"{address}\n".encode("ascii"), timeout=18)
        if result.returncode or not current():
            print("Could not verify Marvell IPv4 HTTPS traffic on a stable interface.")
            return 77
    print("Apple HTTPS test: HTTP 200 via the Marvell port with matching local IPv4.")
    if route is None:
        print("This verifies IP traffic only, not CoreWLAN, AirDrop or DNS routing.")
    else:
        print("Default interface unchanged at checks. No AirDrop or DNS routing test.")
    return 0
