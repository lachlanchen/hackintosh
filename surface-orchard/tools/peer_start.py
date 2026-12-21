"""One attended desktop peer request. Merely observing a port never proves delivery."""
import fcntl
import os
import subprocess

import check_airdrop as air
import fusion_state as state
import independent_devices as auto
import independent_infrared as ir
import stage_lease_all as lease
from fusion_state import require
from trial_fusion import ADMIN, HELPERS
from verify_recovery import digest

HELPER = "f6d16302faa4907b385a8e46b2401291ab30daf24475056c51c0885ea539a287"


def reader(root):
    for path in sorted((root / "build").glob("station-late.????????/request-peer")):
        info = path.lstat()
        if (path.is_file() and path.resolve(strict=True) == path and info.st_uid == os.getuid()
                and info.st_nlink == 1 and not info.st_mode & 0o022 and os.access(path, os.X_OK)
                and digest(path) == HELPER):
            return path
    raise ValueError("No reviewed request-peer helper. No station request.")


def current():
    # The GPU login receipt requires a live 02:00.0. It cannot identify a
    # station on its own, and an early login may precede association.
    live = air.report()
    require(live and state.automatic_profile(live) == "run.cfg", "Requires the Run profile")
    status = ir.snapshot()
    require(status and status[0] == live["boot_session"] and status[2] in (state.IDLE, ir.DONE),
            "Camera client, expired IR request or different boot")
    drivers = ir.camera.run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    require(auto.loaded_once(drivers, state.WIFI, "1.0.0", auto.RUN_UUID), "Wrong loaded station")
    nodes = ir.camera.registry("-c", "MarvellW8897Controller", 6)
    station, link = air.peer_boot(live, nodes), air.linked_port(nodes)
    require(station and station[3:] == (2, True, True) and link and not air.peer_identity(nodes)
            and not any(key in nodes[0] for key in ("OrchardPeerCreateHistory", "OrchardPeerStartHistory",
                                                    "OrchardPeerSetupHistory", "OrchardPeerPolicyHistory")),
            "Need the same joined station, with no earlier peer request")
    return station, link, status


def verified_media(usb):
    from check_defaults import check_usb
    from stage_wireless import RUN, check_run
    lease.platform()
    mounts = lease.old.detected_paths()
    require(mounts[0] == usb, "Unexpected Kingston mount")
    pair = lease.base.mounted_identity(mounts)
    lease.verify_inputs(*mounts)
    check_usb(usb)
    lease.checked_entry(usb, RUN, lease.inventory(RUN.profile), check_run)
    require(lease.base.mounted_identity(mounts) == pair, "Recovery media changed")
    return mounts, pair


def run(usb=None, *, start=False):
    if not start:
        helper = reader(lease.base.ROOT)
        return subprocess.run([helper], timeout=12).returncode
    require(usb is not None, "Specify the verified Kingston with --usb")
    ir.attend()
    with (HELPERS / "request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        original = current()
        helper = reader(lease.base.ROOT)
        require(subprocess.run([helper], timeout=12).returncode == 0,
                "Need the joined Run station, AC, Intel panel and separate en1 default route")
        mounts, pair = verified_media(usb)
        ir.attend()
        require(current() == original and lease.base.mounted_identity(mounts) == pair and
                reader(lease.base.ROOT) == helper, "Station, helper or recovery drive changed")
        require(subprocess.run([ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
                "Use sudo -v in the local Terminal first")
        return subprocess.run([*ADMIN, helper, "--start-once"], timeout=80).returncode
