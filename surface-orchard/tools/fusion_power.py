"""Attended Wi-Fi power and color handoff after station publication."""
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time

from check_airdrop import join_totals, linked_port, port_identity
from fusion_state import RELEASED, require, roles_match


def eligible(row, steps):
    return (row.get("audit") is True and row.get("roles") is True and
            row.get("gpu") in ("retired", "released") and row.get("camera") == "sealed" and
            row.get("radio") == RELEASED and row.get("attached") is True and
            row.get("station_video") is True and type(row.get("controller")) is int and
            type(row.get("role_result")) is int and row["role_result"] in (1, 2) and
            steps == ("measure-clock", "clock-status", "resume-color"))


def target(row, nodes):
    # Interface numbers can be reused after a driver restart. Bind the
    # intended controller, network port and station service through the call.
    original = port_identity(nodes)
    require(original and original[2] == "OrchardPort", "No unique native station")
    name, ids, _ = original
    card = nodes[0]
    require(len(ids) == 3 and ids[0] == row["controller"] and
            re.fullmatch("en(?:0|[1-9][0-9]{0,3})", name) and name != "en1" and
            card.get("IOPCIUseDeviceMapper") is True and card.get("OrchardStationMapper") == "device-v1" and
            roles_match(True, row["role_result"], card, dock=row.get("dock",False),
                        initial=row.get("initial_roles")), "Unconfirmed audit station or independent adapter")
    return name, ids


def video_link(row, nodes):
    """Unlike a clock survey, color streaming is not specific to the first join."""
    require(row.get("proof") is True and row.get("camera") == "sealed",
            "Only a sealed Dock, Bridge, Step or Proof camera can use the video link check")
    name, ids = target(row, nodes)
    card = nodes[0]
    require(len(name) <= 5 and linked_port(nodes) == (name, ids, "OrchardPort"),
            "Join Apple Wi-Fi before releasing the cameras")
    counts = join_totals(card, revision="binding-18")
    require(counts and counts[2] == counts[3] and not counts[4] and
            0 < counts[6] == counts[7] < 0xffffffff,
            "No completed, clean Wi-Fi join. Cameras still held")
    # NativeFlow records a successful WCL latency GET over the last join
    # step. Keep the counter so a reset cannot look like the same join.
    if row.get("bridge") is True and counts[8:] == ("latency", 0):
        require(0 < counts[0] < 0xffffffff and 0 < counts[1] == counts[2] < 0xffffffff
                and counts[5] == counts[6], "Unconfirmed Wi-Fi join after latency read")
        return name, ids, counts
    require(counts[8:] == ("associated", 0), "No successful Wi-Fi association")
    return name, ids, counts


def same_video_link(row, previous, current):
    """Compare two individually verified video_link samples, in time order."""
    if previous == current:
        return True
    if row.get("bridge") is not True or previous[:2] != current[:2]:
        return False
    old, new = previous[2], current[2]
    # One or more WCL latency GETs may replace 'associated', never the
    # reverse. All address, selection, submission and join counts must match.
    return (old[8:] in (("associated", 0), ("latency", 0)) and new[8:] == ("latency", 0)
            and old[0] < new[0] and old[1:8] == new[1:8])


def wait_for_join(row, identity, controller, cancelled):
    """Watch the published station only. Do not scan, join or retry a request."""
    require(row.get("bridge") is True, "Only Dock or Bridge can watch for an automatic join")
    deadline = time.monotonic() + 35
    while time.monotonic() < deadline:
        require(not cancelled(), "Stopped while waiting for Wi-Fi")
        nodes = controller()
        require(target(row, nodes) == identity, "Station changed while waiting for Wi-Fi")
        if linked_port(nodes):
            return video_link(row, nodes)
        time.sleep(1)
    return None


def wait_for_index(row, identity, controller):
    """IORegistry may name the port before BSD registration completes."""
    deadline = time.monotonic() + 8
    while time.monotonic() < deadline:
        require(target(row, controller()) == identity, "Station changed during BSD registration")
        try:
            index = socket.if_nametoindex(identity[0])
        except OSError:
            time.sleep(0.25)
            continue
        require(0 < index < 1 << 32, "Invalid BSD interface index")
        return index
    raise ValueError("Wi-Fi port not registered with BSD. No power request")


def enable(before, marker, refresh, controller):
    require(eligible(*before) and os.getuid() == os.geteuid() != 0,
            "Power requires the published audit station, sealed cameras and the login user")
    parent = marker.parent.stat()
    require(parent.st_uid == os.getuid() and not parent.st_mode & 0o022 and
            not os.path.lexists(marker), "Power check unavailable or already used this boot")
    identity = target(before[0], controller())
    with tempfile.TemporaryDirectory(prefix="orchard-power.") as tmp:
        helper = Path(tmp)/"station-power"
        subprocess.run(["/usr/bin/xcrun", "clang", "-Wall", "-Wextra", "-Werror", "-fobjc-arc",
                        Path(__file__).with_suffix(".m"), "-framework", "CoreWLAN", "-framework",
                        "Foundation", "-framework", "IOKit", "-o", helper], timeout=60, check=True)
        name, ids = identity
        args = [name, *map(str, ids)]
        index = None
        if before[0].get("proof") is True:
            index = wait_for_index(before[0], identity, controller)
            args.append(str(index))
            require(refresh() == before and target(before[0], controller()) == identity,
                    "Changed station before CoreWLAN registration")
            ready = subprocess.run([helper, "--ready", *args], timeout=12)
            require(ready.returncode == 0, "Apple Wi-Fi service not ready. No power request")
        require(refresh() == before and target(before[0], controller()) == identity,
                "Trial or native station changed. No power request")
        require(index is None or socket.if_nametoindex(name) == index,
                "Wi-Fi interface replaced after registration. No power request")
        # A crash or ambiguous return must not queue a second power request.
        marker.mkdir(mode=0o700, exist_ok=False)
        result = subprocess.run([helper, *args], timeout=15)
        require(result.returncode == 0, "Apple Wi-Fi power not confirmed. Do not repeat")
        require(refresh() == before and target(before[0], controller()) == identity,
                "Trial or station changed during power check. Stop")
    print("Apple Wi-Fi power confirmed. Check association and traffic separately.")
    return 0
