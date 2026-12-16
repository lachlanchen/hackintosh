"""Check an existing Marvell connection. HTTPS only by explicit request."""
from ipaddress import IPv4Address
from pathlib import Path
import re
import subprocess
import tempfile
import time

from check_airdrop import join_totals, linked_port, observe, port_identity
from orchard_postboot import gate_state, registry, report
from fusion_state import station_matches, RELEASED, WIFI

SAMPLE_TIMES = (0, 10, 30, 60, 90, 120)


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


def join_generation(expected):
    """Registry IDs alone survive a disconnect and reconnect to the same AP."""
    gates = registry("-c", "OrchardNativeGate", 1)
    if len(gates)!=1 or not isinstance(gates[0],dict):
        return None
    revision = gates[0].get("OrchardNativeRevision")
    identity = gates[0].get("IORegistryEntryID")
    if type(identity) is not int or identity<=0:
        return None
    if revision=="binding-18":
        gate = gates[0]
        if (gate.get("IOObjectClass")!="OrchardNativeGate" or gate.get("CFBundleIdentifier")!=WIFI or
                gate.get("OrchardNativeState")!="matching" or "OrchardClassMismatch" in gate or
                gate.get("OrchardRadioMapState")!=RELEASED or gate.get("IOPCIUseDeviceMapper") is not True):
            return None
    elif gate_state(gates,revision)!="matching":
        return None
    nodes = registry("-c","MarvellW8897Controller",2)
    if not expected or linked_port(nodes)!=expected or (revision=="binding-18" and not station_matches(report(),nodes)):
        return None
    counts = join_totals(nodes[0],revision=revision)
    if not counts or counts[4] or not counts[7] or counts[2]!=counts[3]:
        return None
    return identity, revision, counts[2], counts[6], counts[7]


def connection(*, https=False, sustain=False, expected=None, direct=False):
    if (expected is not None and not sustain) or (direct and expected is None):
        return 77
    if sustain and not https:
        print("Use --sustain with --https to request six bound transfers.")
        return 77
    original = station(linked=True)
    if not original:
        print("No active Marvell native Wi-Fi link. No join or traffic test.")
        return 77
    route = default_port() if https else None
    generation = None
    if sustain:
        required = original[0].encode("ascii") if direct else b"en1"
        if route != required or original[0] == "en1":
            print("The sustained test needs Marvell Wi-Fi as the default. No requests." if direct else
                  "The sustained test needs the independent en1 default. No requests.")
            return 77
        generation = join_generation(original)
        if not generation:
            print("No confirmed station join record. No HTTPS request.")
            return 77
    if https and not route:
        print("No unique IPv4 default interface. No HTTPS request.")
        return 77
    if observe(station_only=True, expected_link=original):
        return 77
    address = ipv4(original[0])
    if not address or station(linked=True) != original:
        print("No stable native link with usable IPv4. No HTTPS request.")
        return 77
    if expected is not None and (original, generation, address) != expected:
        print("Startup link, join or IPv4 address changed before testing. No HTTPS request.")
        return 77
    if not https:
        print("Usable Marvell IPv4 address present. No traffic test.")
        return 0
    return _transfer(original, address, route, generation)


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


def _transfer(original, address, route=None, generation=None):
    name = original[0]

    def current():
        return (station(linked=route is not None) == original and ipv4(name) == address and
                (route is None or default_port() == route) and
                (generation is None or join_generation(original) == generation))

    with tempfile.TemporaryDirectory() as tmp:
        probe = Path(tmp) / "station-https"
        subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name("station_https.c"), "-lcurl", "-o", probe],
                       timeout=60, check=True)
        schedule = SAMPLE_TIMES if generation else (0,)
        start = time.monotonic()
        for index,offset in enumerate(schedule,1):
            remaining = start + offset - time.monotonic()
            if remaining > 0:
                time.sleep(remaining)
            if not current():
                print("Controller, link, join, address or default interface changed. Stopped.")
                return 77
            if generation and time.monotonic() - start > offset + 20:
                print("Missed the traffic sampling window. Stopped.")
                return 77
            try:
                result = subprocess.run([probe, name], input=f"{address}\n".encode("ascii"), timeout=18)
            except subprocess.TimeoutExpired:
                print("Marvell HTTPS request timed out. Stopped.")
                return 77
            if result.returncode or not current():
                print(f"Could not verify Marvell IPv4 HTTPS on a stable interface at sample {index}.")
                return 77
            print(f"Apple HTTPS {index}/{len(schedule)}: HTTP 200 via the Marvell port with matching local IPv4.",
                  flush=True)
    if generation:
        print("Six successful samples over two minutes, same recorded join. Not a continuous measurement.")
    if route is None:
        print("This verifies IP traffic only, not CoreWLAN, AirDrop or DNS routing.")
    else:
        print("Default interface unchanged at checks. No AirDrop or DNS routing test.")
    return 0
