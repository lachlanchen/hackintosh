"""One attended desktop peer request. Merely observing a port never proves delivery."""
import fcntl
import os
from pathlib import Path
import subprocess
import time

import check_airdrop as air
from check_continuity import peer_desktop
import fusion_state as state
import independent_devices as auto
import independent_infrared as ir
import stage_lease_all as lease
from fusion_state import require
from trial_fusion import ADMIN, HELPERS
from verify_recovery import digest

HELPER = "7b7a0809f562a5cc321acac99bdeae25171b8665c2b9785fc7f2f8a9c210b505"
VISIT_HELPER = "69d05f6545dfaa6d47a099089f0b60c3ed59e7278a51556b9312c3c463d3077e"
FINDER = Path("/System/Library/CoreServices/Finder.app/Contents/Applications/AirDrop.app")


def reader(root, profile="run.cfg"):
    require(profile in auto.DESKTOP, "Unknown peer station")
    prefix, pin = ("visit", VISIT_HELPER) if profile == "visit.cfg" else ("late", HELPER)
    for path in sorted((root / "build").glob(f"station-{prefix}.????????/request-peer")):
        info = path.lstat()
        if (path.is_file() and path.resolve(strict=True) == path and info.st_uid == os.getuid()
                and info.st_nlink == 1 and not info.st_mode & 0o022 and os.access(path, os.X_OK)
                and digest(path) == pin):
            return path
    raise ValueError("No reviewed request-peer helper. No station request.")


def current():
    # The GPU login receipt requires a live 02:00.0. It cannot identify a
    # station on its own, and an early login may precede association.
    live = air.report()
    profile = state.automatic_profile(live or {})
    require(profile in auto.DESKTOP, "Requires a Run or Visit desktop")
    status = ir.snapshot()
    require(status and status[0] == live["boot_session"] and status[2] in (state.IDLE, ir.DONE),
            "Camera client, expired IR request or different boot")
    drivers = ir.camera.run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    require(auto.loaded_once(drivers, state.WIFI, "1.0.0", auto.DESKTOP[profile]), "Wrong loaded station")
    nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
    station, link = air.peer_boot(live, nodes), air.linked_port(nodes)
    require(station and station[3:] == (2, True, True) and link and not air.peer_identity(nodes)
            and not any(key in nodes[0] for key in ("OrchardPeerCreateHistory", "OrchardPeerStartHistory",
                                                    "OrchardPeerSetupHistory", "OrchardPeerPolicyHistory")),
            "Need the same joined station, with no earlier peer request")
    return station, link, status, profile


def verified_media(usb, *, recommend=True, profile="run.cfg"):
    from check_defaults import check_usb
    from stage_wireless import desktop
    trial, verify = desktop(profile)
    lease.platform()
    mounts = lease.old.detected_paths()
    require(mounts[0] == usb, "Unexpected Kingston mount")
    pair = lease.base.mounted_identity(mounts)
    lease.verify_inputs(*mounts)
    check_usb(usb, recommend=recommend)
    lease.checked_entry(usb, trial, lease.inventory(trial.profile), verify)
    require(lease.base.mounted_identity(mounts) == pair, "Recovery media changed")
    return mounts, pair


def check_launcher():
    """Check the built-in UI without launching Finder or selecting a peer."""
    require(FINDER.resolve(strict=True) == FINDER and FINDER.is_dir(), "Unexpected AirDrop launcher")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict",
                    '-R=anchor apple and identifier "com.apple.finder.Open-AirDrop"', FINDER],
                   check=True, timeout=12)


def finder_preflight():
    check_launcher()
    bt = air.powered_controller()
    require(bt is not None, "AirDrop needs the powered Surface Bluetooth controller")
    return bt


def postflight(original, *, finder_bt=None):
    """A local port may predate Apple's request or disappear before setup."""
    station, link, _, profile = original
    live = air.report()
    if not live or profile not in auto.DESKTOP or state.automatic_profile(live) != profile:
        print("Desktop profile changed. No peer result. Do not retry.")
        return 77
    previous = None
    opened = None
    deadline = time.monotonic() + 10

    def current_pair(nodes):
        if air.linked_port(nodes) != link or air.peer_boot(live, nodes) != station:
            return None
        return air.peer_identity(nodes)

    for turn in range(21):
        nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
        if air.linked_port(nodes) != link or air.peer_boot(live, nodes) != station:
            print("Original joined station changed. No peer result. Do not retry.")
            return 77
        node, = nodes
        pair = air.peer_identity(nodes)
        claim = air.claimed_history(node)
        evidence = None
        if opened and opened != pair:
            print("Peer changed after opening Finder. Do not retry.")
            return 77
        offer = finder_bt is not None and air.creation_history(node) == 1
        if (type(node.get("OrchardPeerStartHistory")) is int and node["OrchardPeerStartHistory"] == 11
                and pair and pair[1] == "OrchardPeerPort" and (claim is not None or offer)):
            evidence = (pair, claim, air.bsd_role(link[0]), air.bsd_role(pair[0]), air.bsd_medium(link[0]))
        if time.monotonic() >= deadline:
            break
        if (previous and evidence and previous[1] == evidence and
                air.discovery_closed(previous[0], node, required=claim is not None) and
                evidence[2:] == (air.INFRA_ROLE, air.AWDL_ROLE, (air.WIFI_TYPE, air.WIFI_TYPE, 3))):
            if finder_bt is not None and not opened:
                # Apple's first check can precede the offer. Request the real
                # Finder view once, never reset Wi-Fi or restart a daemon.
                ir.attend()
                require(ir.snapshot() == original[2] and air.bluetooth_identity() == finder_bt,
                        "Camera or Bluetooth changed. Do not retry.")
                # Camera inspection can take longer than a link transition.
                latest = ir.camera.registry("-c", "MarvellW8897Controller", 6)
                require(current_pair(latest) == pair and air.discovery_closed(node, latest[0]) and
                        time.monotonic() < deadline,
                        "Station, peer, filter or timing changed. Do not retry.")
                subprocess.run(["/usr/bin/open", str(FINDER)], check=True, timeout=5)
                opened = pair
                previous = None
                print("Requested Finder AirDrop. No recipient selected. Checking the Apple claim.", flush=True)
                continue
            if claim is not None and air.explain_creation(previous[0], node):
                print("Apple requested the paired port. Local Wi-Fi and AWDL roles observed twice.")
                print("Filter release confirmed. This does not verify timing, a peer link or file delivery.")
                return 0
        if turn == 20:
            break
        previous = node, evidence
        time.sleep(0.5)
    if previous:
        air.explain_creation(previous[0], node)
    print("Apple claim, matching Wi-Fi roles or filter release not confirmed. Do not repeat the startup request.")
    return 77


def run(usb=None, *, start=False, finder=False):
    require(not finder or start, "The Finder option needs an attended peer startup")
    if not start:
        original = current()
        helper = reader(lease.base.ROOT, original[3])
        result = subprocess.run([helper], timeout=12).returncode
        return result or air.observe(station_only=True, expected_link=original[1], require_home=True)
    require(usb is not None, "Specify the verified Kingston with --usb")
    ir.attend()
    with (HELPERS / "request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        original = current()
        helper = reader(lease.base.ROOT, original[3])
        require(subprocess.run([helper], timeout=12).returncode == 0,
                "Need the joined desktop station, AC, Intel panel and separate en1 default route")
        mounts, pair = verified_media(usb, profile=original[3])
        require(air.observe(station_only=True, expected_link=original[1], require_home=True) == 0,
                "No eligible 20 MHz channel. No peer request sent.")
        ir.attend()
        bt = finder_preflight() if finder else None
        require(current() == original and lease.base.mounted_identity(mounts) == pair and
                reader(lease.base.ROOT, original[3]) == helper, "Station, helper or recovery drive changed")
        require(subprocess.run([ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
                "Use sudo -v in the local Terminal first")
        result = subprocess.run([*ADMIN, helper, "--start-once"], timeout=80).returncode
        if result or not finder:
            return result or postflight(original)
        start = time.time()
        result = postflight(original, finder_bt=bt)
        if not result:
            return air.observe()
        end = time.time()
    # Nothing above this point should wait for log storage. Do not hold
    # the shared hardware lock while formatting historical observations.
    station, link = original[:2]
    nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
    if air.linked_port(nodes) == link and air.peer_boot(air.report() or {}, nodes) == station:
        note = peer_desktop(station[0], link[0], start, end)
        print("Peer service after request:", note or "Unavailable or no matching failure. Decision unknown.")
    return result
