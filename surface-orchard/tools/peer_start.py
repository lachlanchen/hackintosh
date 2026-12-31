"""One attended desktop peer request. Merely observing a port never proves delivery."""
from contextlib import contextmanager
import fcntl
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import time

import check_airdrop as air
from check_continuity import peer_desktop
import graphics_health
import fusion_state as state
import independent_devices as auto
import independent_infrared as ir
import stage_lease_all as lease
from fusion_state import require
from trial_fusion import ADMIN, HELPERS
from verify_recovery import digest

HELPER = "7b7a0809f562a5cc321acac99bdeae25171b8665c2b9785fc7f2f8a9c210b505"
VISIT_HELPER = "69d05f6545dfaa6d47a099089f0b60c3ed59e7278a51556b9312c3c463d3077e"
STEADY_HELPER = "d153281d625de8088d29e6f607fb48262c45f39837692a8488acbe1ff0cf221d"
RELAY_HELPER = "a4a58ce855ecdf4f458d3d58abf2d9f14e6002c4d255a56ef333705396558fd9"
FINDER = Path("/System/Library/CoreServices/Finder.app/Contents/Applications/AirDrop.app")
BIND_PROFILES = state.BIND_PROFILES
# A recognized ABI is not permission to run the command. Keep the Join
# observer, station, cameras and independent GTX status client available.
START_PROFILES = ("relay.cfg", "mesh.cfg", "start.cfg", "wake.cfg", "flow.cfg", "reply.cfg", "burst.cfg", "send.cfg", "near.cfg", "wave.cfg", "carry.cfg", "signal.cfg", "retry.cfg", "pulse.cfg", "receipt.cfg")


def require_start(profile):
    require(profile in START_PROFILES and profile in BIND_PROFILES,
            "Peer startup disabled on this profile after desktop stalls. No request sent.")


def paired_client(profile, name):
    if profile == "receipt.cfg":
        from stage_reply import helper
        return helper(name, receipt=True)
    if profile == "pulse.cfg":
        from stage_reply import helper
        return helper(name, pulse=True)
    if profile == "retry.cfg":
        from stage_reply import helper
        return helper(name, retry=True)
    if profile == "signal.cfg":
        from stage_reply import helper
        return helper(name, signal=True)
    if profile == "carry.cfg":
        from stage_reply import helper
        return helper(name, carry=True)
    if profile == "wave.cfg":
        from stage_reply import helper
        return helper(name, wave=True)
    if profile == "near.cfg":
        from stage_reply import helper
        return helper(name, near=True)
    if profile == "send.cfg":
        from stage_reply import helper
        return helper(name, send=True)
    if profile == "burst.cfg":
        from stage_reply import helper
        return helper(name, burst=True)
    if profile == "reply.cfg":
        from stage_reply import helper
    elif profile == "flow.cfg":
        from stage_flow import helper
    elif profile == "join.cfg":
        from stage_join import helper
    elif profile == "wake.cfg":
        from stage_wake import helper
    elif profile == "start.cfg":
        from stage_start import helper
    else:
        require(profile == "mesh.cfg", "Unknown paired client")
        from stage_mesh import helper
    return helper(name)


def reader(root, profile="run.cfg"):
    require(profile in auto.DESKTOP, "Unknown peer station")
    if profile in state.PAIRED_PROFILES:
        return paired_client(profile, "request-peer")
    prefix, pin = {"run.cfg": ("late", HELPER), "visit.cfg": ("visit", VISIT_HELPER),
                   "steady.cfg": ("steady", STEADY_HELPER), "relay.cfg": ("relay", RELAY_HELPER)}[profile]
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
    require(profile in auto.DESKTOP, "Requires a verified desktop station")
    status = ir.snapshot()
    require(status and status[0] == live["boot_session"] and
            (status[2] in (state.IDLE, ir.DONE) or
             (status[2] == ir.CANCELLED and profile in ("steady.cfg", *BIND_PROFILES) and
              type(live.get("auto_camera")) is int and live["auto_camera"] == status[1])),
            "Camera client, unresolved IR request or different boot")
    drivers = ir.camera.run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    require(auto.loaded_once(drivers, state.WIFI, "1.0.0", auto.DESKTOP[profile]), "Wrong loaded station")
    nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
    station, link = air.peer_boot(live, nodes), air.linked_port(nodes)
    require(station and station[3:] == (2, True, True) and link and not air.peer_identity(nodes)
            and not any(key in nodes[0] for key in ("OrchardPeerCreateHistory", "OrchardPeerStartHistory",
                                                    "OrchardPeerSetupHistory", "OrchardPeerPolicyHistory",
                                                    "OrchardPeerBindHistory", "OrchardPeerHandoff")),
            "Need the same joined station, with no earlier peer request")
    return station, link, status, profile


def verified_media(usb, *, profile="run.cfg", live=False, hci_staging=False):
    from check_defaults import check_usb
    from stage_wireless import desktop
    require(not hci_staging or (not live and profile == "mesh.cfg"), "Offline HCI staging only")
    trial, verify = desktop(profile)
    if hci_staging:
        lease.platform(hci_staging=True)
    else:
        lease.platform()
    mounts = lease.old.detected_paths()
    require(mounts[0] == usb, "Unexpected Kingston mount")
    pair = lease.base.mounted_identity(mounts)
    lease.verify_inputs(*mounts)
    # Explicit preboot audits still read the archive. Do not rescan thousands
    # of unrelated FAT files between station snapshots on a live desktop.
    check_usb(usb, recommend=False, live=profile if live else None)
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


def postflight(original, *, finder_bt=None, display=None):
    """A local port may predate Apple's request or disappear before setup."""
    station, link, _, profile = original
    live = air.report()
    if not live or profile not in auto.DESKTOP or state.automatic_profile(live) != profile:
        print("Desktop profile changed. No peer result. Do not retry.")
        return 77
    previous = None
    opened = None
    last = time.monotonic()
    deadline = last + 10
    remaining = 21

    def current_pair(nodes):
        if (air.linked_port(nodes) != link or air.peer_boot(live, nodes) != station or
                not air.binding_complete(live, nodes[0])):
            return None
        return air.peer_identity(nodes)

    while remaining:
        remaining -= 1
        if display is not None:
            display()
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
        if (air.binding_complete(live, node) and pair and pair[1] == "OrchardPeerPort"
                and (claim is not None or offer)):
            evidence = (pair, claim, air.bsd_role(link[0]), air.bsd_role(pair[0]), air.bsd_medium(link[0]))
        now = time.monotonic()
        if not last <= now < deadline:
            break
        last = now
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
                require(current_pair(latest) == pair and
                        air.creation_history(latest[0]) == air.creation_history(node) and
                        air.discovery_closed(node, latest[0], required=claim is not None),
                        "Station, peer or filter changed. Do not retry.")
                before_open = time.monotonic()
                require(last <= before_open < deadline, "Offer timing changed. Do not retry.")
                if display is not None:
                    display()
                    require(time.monotonic() < deadline, "Offer expired during the display check.")
                subprocess.run(["/usr/bin/open", str(FINDER)], check=True, timeout=5)
                # Finder can consume the last part of the offer window.
                # Give the Apple claim one independent observation window;
                # keep the original station and never open Finder twice.
                last = time.monotonic()
                require(before_open <= last <= before_open + 5, "Finder launch timing changed. Do not retry.")
                deadline = last + 10
                remaining = 21
                opened = pair
                previous = None
                print("Requested Finder AirDrop. No recipient selected. Checking the Apple claim.", flush=True)
                continue
            if claim is not None and opened and (air.bluetooth_identity() != finder_bt or
                                                  not last <= time.monotonic() < deadline):
                print("Bluetooth controller or observation window changed after Finder. Do not retry.")
                return 77
            if claim is not None and air.explain_creation(previous[0], node):
                print("Apple requested the paired port. Local Wi-Fi and AWDL roles observed twice.")
                print("Filter release confirmed. This does not verify timing, a peer link or file delivery.")
                return 0
        if not remaining:
            break
        previous = node, evidence
        time.sleep(0.5)
    if previous:
        air.explain_creation(previous[0], node)
    print("Apple claim, matching Wi-Fi roles or filter release not confirmed. Do not repeat the startup request.")
    return 77


def read_progress(data, *, relay=False):
    """Validate a complete or interrupted attempt, never treating a gap as success."""
    prefix = [b"prompt", b"confirmed", b"submitting", b"accepted"]
    steps = (b"prepared", b"attached", b"published", b"registered", b"addressed", b"bound", b"paired")
    require(0 < len(data) <= 256 and data.endswith(b"\n"), "Missing or incomplete peer record")
    rows = data[:-1].split(b"\n")
    status = rows[-1]
    if rows == prefix[:3] + [b"declined"] or rows == prefix[:len(rows)]:
        return status.decode("ascii")
    require(rows[:4] == prefix, "Unknown peer record")
    rest = rows[4:]
    if status == b"unconfirmed":
        rest.pop()
        require(b"paired" not in rest, "Conflicting peer history")
    require(rest == [s for s in steps if s in rest], "Changed or repeated peer history")
    # The Relay helper writes 'bound' even when its first poll is already
    # paired. Older records may lack it, but cannot certify a live request.
    if relay and status == b"paired":
        require(rest[-2:] == [b"bound", b"paired"], "Missing Relay binding record. Do not retry.")
    return status.decode("ascii")


def private_folder(parent):
    info = parent.lstat()
    require(stat.S_ISDIR(info.st_mode) and parent.resolve(strict=True) == parent and
            info.st_uid == os.getuid() != 0 and not info.st_mode & 0o077, "Need a private local directory")
    return info


@contextmanager
def preflight(parent):
    """Record completed checks, separately from the privileged client's submission record."""
    info = private_folder(parent)
    directory = Path(tempfile.mkdtemp(prefix="station-", dir=parent))
    folder = private_folder(directory)
    require(info.st_dev == folder.st_dev, "Unexpected preflight volume")
    path = directory / "preflight"
    print(f"Local peer checks: private/{directory.name}/preflight", flush=True)
    with os.fdopen(os.open(path, os.O_EXCL | os.O_CREAT | os.O_WRONLY | os.O_NOFOLLOW, 0o600), "wb") as out:
        fd = out.fileno()
        stages = iter(("observer", "recovery", "channel", "services", "graphics-thermal", "rechecked", "client"))
        offset = 0

        def mark(name):
            nonlocal offset
            require(name == next(stages, None) and name is not None, "Unexpected peer preflight step")
            item = os.fstat(fd)
            require(stat.S_ISREG(item.st_mode) and item.st_dev == folder.st_dev and item.st_nlink == 1 and
                    item.st_uid == os.getuid() and stat.S_IMODE(item.st_mode) == 0o600 and
                    item.st_size == offset and os.path.samestat(item, path.lstat()) and
                    os.path.samestat(folder, private_folder(directory)), "Changed peer preflight record")
            data = (name + "\n").encode("ascii")
            require(os.write(fd, data) == len(data), "Short peer preflight write")
            os.fsync(fd)
            offset += len(data)
            return folder

        yield directory, mark


def recorded_start(directory, helper, *, folder):
    require(os.path.samestat(folder, private_folder(directory)), "Changed peer preflight directory")
    path = directory / "progress"
    print(f"Local peer record: private/{directory.name}/progress", flush=True)
    with os.fdopen(os.open(path, os.O_EXCL | os.O_CREAT | os.O_WRONLY | os.O_NOFOLLOW, 0o600), "wb") as out:
        before = os.fstat(out.fileno())
        require(stat.S_ISREG(before.st_mode) and before.st_dev == folder.st_dev and before.st_nlink == 1 and
                os.path.samestat(folder, private_folder(directory)) and os.path.samestat(before, path.lstat()) and
                before.st_uid == os.getuid() and stat.S_IMODE(before.st_mode) == 0o600 and not before.st_size,
                "Unexpected progress file")
        result = subprocess.run([*ADMIN, helper, "--start-recorded"], stdout=out, timeout=80).returncode
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
        after = os.fstat(f.fileno())
        require(os.path.samestat(before, after) and before.st_mode == after.st_mode and after.st_nlink == 1 and
                before.st_uid == after.st_uid and os.path.samestat(folder, private_folder(directory)),
                "Peer record changed. Do not retry.")
        step = read_progress(f.read(257), relay=True)
    print("Last observed peer step:", step)
    # The signed client must persist "submitting" before its first request.
    # Absence of a confirmed prompt is not a failed AWDL registration.
    if result == 77 and step in ("prompt", "confirmed"):
        raise ValueError("Peer check ended before submission. No automatic retry.")
    if result or step != "paired":
        print("No confirmed pairing. Do not repeat on this boot.")
        return 77
    return 0


def prompt_helper(helper, *, local, profile="relay.cfg"):
    require_start(profile)
    if local:
        from device_dialogs import selected

        def dialog():
            if profile == "relay.cfg":
                return selected("peer-consent")
            require(helper == paired_client(profile, "request-peer"), "Unrecognized peer client")
            return paired_client(profile, "peer-consent")
        candidate = dialog()
        # This command returns before IOService lookup. The same client
        # must still receive explicit consent during --start-recorded.
        require(subprocess.run([*ADMIN, candidate, "--check-console"], stdin=subprocess.DEVNULL,
                               timeout=5).returncode == 0 and dialog() == candidate,
                "No authorized desktop dialog. No peer request.")
        return candidate
    require(subprocess.run([ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
            "Use sudo -v in the local Terminal first")
    return helper


def handoff_result(original):
    """Only inspect the original station; never call the request helper a second time."""
    station, link = original[:2]
    live = air.report()
    samples = []
    for _ in range(2):
        nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
        if air.linked_port(nodes) != link or air.peer_boot(live or {}, nodes) != station:
            print("Station changed. No handoff diagnosis.")
            return
        samples.append(nodes[0])
    if air.explain_handoff(*samples) is None:
        print("No handoff result recorded. Do not repeat the request.")
    progress = air.start_progress(*samples)
    if progress:
        print(progress)


def run(usb=None, *, start=False, finder=False, local=False):
    require(not local or start, "The desktop confirmation requires an attended peer startup")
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
        require_start(original[3])
        helper = reader(lease.base.ROOT, original[3])
        require(subprocess.run([helper], timeout=12).returncode == 0,
                "Need the joined desktop station, AC, Intel panel and separate en1 default route")
        with preflight(lease.base.ROOT / "private") as (directory, mark):
            mark("observer")
            mounts, pair = verified_media(usb, profile=original[3], live=True)
            mark("recovery")
            require(air.observe(station_only=True, expected_link=original[1], require_home=True) == 0,
                    "No eligible 20 MHz channel. No peer request sent.")
            mark("channel")
            station = original[0]
            # A visible HCI may still be powered off after a BlueTool timeout.
            bt = finder_preflight() if finder else None
            mark("services")
            graphics_health.trial_check(station[0])
            mark("graphics-thermal")
            ir.attend()
            if finder:
                require(finder_preflight() == bt, "Bluetooth changed during preflight. No peer request sent.")
            with graphics_health.live_watch(120, session=station[0]) as watch:
                require(current() == original and lease.base.mounted_identity(mounts) == pair and
                        reader(lease.base.ROOT, original[3]) == helper, "Station, helper or recovery drive changed")
                mark("rechecked")
                request = prompt_helper(helper, local=local, profile=original[3])
                folder = mark("client")
                watch.permit()
                result = recorded_start(directory, request, folder=folder)
                watch.permit(fresh=True)
                if result and original[3] in state.HANDOFF_PROFILES:
                    handoff_result(original)
                if result or not finder:
                    return result or postflight(original, display=watch.permit)
                start = time.time()
                result = postflight(original, finder_bt=bt, display=watch.permit)
                watch.permit()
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
