"""Attended Wi-Fi power and color handoff after station publication."""
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time
from typing import NamedTuple

from check_airdrop import join_totals, linked_port, port_identity, power_totals, scan_totals, valid_counts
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
    if row.get("one"):
        hint=card.get("OrchardPeerFirmwareBit15")
        require(type(hint) is int and hint in (0,1,2) and hint==row.get("peer_hint"),
                "Changed peer capability report during handoff")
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
    # On Dock the firmware role readbacks and live link identify the current
    # association. Earlier rejected attempts remain in the lifetime counters.
    recovered = (row.get("dock") is True and row.get("bridge") is True and counts
                 and counts[8:] in (("associated", 0), ("latency", 0))
                 and 0 < counts[7] <= counts[6] <= counts[5] < 0xffffffff
                 and 0 < counts[2] <= counts[1] < 0xffffffff and max(counts[:8]) < 0xffffffff)
    require(counts and counts[2] == counts[3] and not counts[4] and
            (recovered or 0 < counts[6] == counts[7] < 0xffffffff),
            "No completed, clean Wi-Fi join. Cameras still held")
    # NativeFlow records a successful WCL latency GET over the last join
    # step. Keep the counter so a reset cannot look like the same join.
    if row.get("bridge") is True and counts[8:] == ("latency", 0):
        require(0 < counts[0] < 0xffffffff and 0 < counts[1] == counts[2] < 0xffffffff
                and (recovered or counts[5] == counts[6]), "Unconfirmed Wi-Fi join after latency read")
        return name, ids, counts
    require(counts[8:] == ("associated", 0), "No successful Wi-Fi association")
    return name, ids, counts


class StationProgress(NamedTuple):
    identity: tuple
    power: tuple
    joins: tuple
    scans: tuple


def disconnected_station(row, nodes, *, waiting=False):
    """A published Dock station is sufficient for video; no AP or IP route is required."""
    require(row.get("dock") is True and row.get("bridge") is True and row.get("proof") is True
            and row.get("camera") == "sealed", "Wrong station for independent color access")
    identity = target(row, nodes)
    card = nodes[0]
    require(len(identity[0]) <= 5 and type(card.get("IOLinkStatus")) is int and card["IOLinkStatus"] == 1
            and type(card.get("MarvellFirmwareBands")) is int and card["MarvellFirmwareBands"] > 0,
            "No confirmed disconnected station")
    power = power_totals(card, revision="binding-18")
    require(power and power[7] > 0 and not any(power[8:]) and power[5] == power[6]+power[7]
            and max(power) < 0xffffffff, "Unsettled radio power")
    joins = ()
    if "OrchardJoinTotals" in card:
        joins = join_totals(card, revision="binding-18")
        require(joins and not joins[4] and joins[2] == joins[3] and max(joins[:8]) < 0xffffffff,
                "Invalid station transition")
        if waiting and joins[8:] == ("pending", 0) and joins[6] > joins[7]:
            # A pending join is not proof of progress. Drop the scan baseline
            # and wait for association or two new disconnected samples.
            return None
        require(joins[8:] in (("latency", 0), ("readback", 0), ("linkUpdate", 0), ("linkUpdate", 1)),
                "Unconfirmed station transition")
    # NativeFlow publishes this property only after the first ScanDone.
    # The absent sample is an observation baseline, never a release receipt.
    if waiting and "OrchardScanTotals" not in card:
        return StationProgress(identity, power, joins, (0,)*8)
    scans = scan_totals(card)
    require(scans and scans[0] == scans[7] and max(scans) < 0xffffffff,
            "No complete station scan record")
    return StationProgress(identity, power, joins, scans)


def same_station(old, new, *, progress=False):
    if not isinstance(old, StationProgress) or not isinstance(new, StationProgress) or old[:2] != new[:2]:
        return False
    if old.joins != new.joins:
        # getWCL_LOW_LATENCY_INFO also creates the first join record on
        # some boots. It only increments latency and replaces step/result.
        prior = old.joins or (0,)*8
        now = new.joins
        if not (now and now[8:] == ("latency", 0) and prior[0] < now[0] < 0xffffffff
                and prior[1:8] == now[1:8]):
            return False
    a, b = old.scans, new.scans
    return (a[1] == b[1] and valid_counts(tuple(y-x for x,y in zip(a,b)))
            and (b[0] > a[0] or (not progress and a == b)))


def same_video_link(row, previous, current):
    """Compare two individually verified video_link samples, in time order."""
    if isinstance(previous, StationProgress) or isinstance(current, StationProgress):
        return row.get("dock") is True and same_station(previous, current)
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
    prior = None
    while time.monotonic() < deadline:
        require(not cancelled(), "Stopped while waiting for Wi-Fi")
        nodes = controller()
        require(target(row, nodes) == identity, "Station changed while waiting for Wi-Fi")
        if linked_port(nodes):
            return video_link(row, nodes)
        # Scan completion runs on the serialized station queue after the
        # scanning phase returns to idle. Observe macOS's own scans only.
        if row.get("dock") is True and ("OrchardScanTotals" in nodes[0] or prior is not None or
                ("OrchardPowerTotals" in nodes[0] and nodes[0].get("IOLinkStatus")==1)):
            current = disconnected_station(row, nodes, waiting=True)
            if prior is not None and current is not None:
                require(same_station(prior, current), "Station changed during idle check")
                if same_station(prior, current, progress=True):
                    return current
            prior = current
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
