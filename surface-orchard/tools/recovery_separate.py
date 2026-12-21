"""One foreground repair for the Surface's overlapping Ubuntu mounts. No EFI writes."""
import hashlib
import os
from pathlib import Path
import plistlib
import re
import stat
import subprocess
import sys
import time
from uuid import UUID

from fusion_state import require
from prepare_aperture_linux import usb_fingerprint
import recovery_mounts as media
from review_normal_video import checked_workspace

READY = ("writable", "read-only")
HIDDEN = "hidden or mismatched mount"
DISK = "/usr/sbin/diskutil"
LAUNCH = "/bin/launchctl"
MDS = "system/com.apple.metadata.mds"
SERVICES = (MDS + ".index", MDS)


def identify(rows, pair):
    # Persistent identity is independent of disk numbering. The short-lived
    # IORegistry IDs additionally detect a remove/reinsert during the action.
    entries = []
    for item in pair:
        name = item["DeviceNode"][5:]
        ids = {r.get("IORegistryEntryID") for r in rows if isinstance(r, dict)
               and r.get("BSD Name") == name}
        require(len(ids) == 1 and all(type(i) is int and i > 0 for i in ids), "Ambiguous media service")
        entries.append((name, ids.pop()))
    tree = plistlib.loads(subprocess.check_output(
        ["/usr/sbin/ioreg", "-alrn", "DataTraveler 3.0"], timeout=12))
    marker = usb_fingerprint(tree, entries[0][0]).encode("ascii")
    for item in pair:
        marker += UUID(item["VolumeUUID"]).bytes
    return hashlib.sha256(marker).digest(), tuple(entries)


def pin(path, marker, *, remember):
    if remember and not os.path.lexists(path):
        with os.fdopen(os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600), "wb") as f:
            f.write(marker)
            f.flush()
            os.fsync(f.fileno())
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
        st = os.fstat(f.fileno())
        require(stat.S_ISREG(st.st_mode) and st.st_nlink == 1 and st.st_uid == os.getuid()
                and stat.S_IMODE(st.st_mode) == 0o600 and st.st_size == 32 and f.read(33) == marker,
                "Private recovery record does not match. No change.")


def plan(pair):
    states = tuple(map(media.status, pair))
    if states == READY:
        return None
    paths = tuple(Path(item.get("MountPoint") or "/") for item in pair)
    require(all(p.parent == Path("/Volumes") and not p.is_symlink() and p.is_mount()
                and re.fullmatch(r"ubuntu(?: [0-9]+)?", p.name.casefold()) for p in paths),
            "Expected the two original Ubuntu mount paths")
    if states == ("writable", "writable") and not paths[0].samefile(paths[1]):
        return 1
    require(paths[0].name.casefold() == paths[1].name.casefold() == "ubuntu"
            and paths[0].samefile(paths[1]) and states in (("writable", HIDDEN),
                                                           (HIDDEN, "writable"), (HIDDEN, "read-only")),
            "Not a supported Ubuntu mount collision. No change.")
    return 0 if states[1] == HIDDEN else 1


def admin(*args):
    return subprocess.run(["/usr/bin/sudo", "-n", *args], stdin=subprocess.DEVNULL, capture_output=True,
                          text=True, timeout=35, env={"PATH": "/usr/bin:/bin:/usr/sbin:/sbin", "LC_ALL": "C"})


def spotlight_pid(name):
    data = admin(LAUNCH, "print", name)
    expected = "mds" if name == MDS else "mds_stores"
    pid = re.search(r"(?m)^\s*pid = (\d+)$", data.stdout)
    if (data.returncode == 0 and pid and "state = running" in data.stdout and
            re.search(r"(?m)^\s*program = /System/Library/Frameworks/.*/Metadata\.framework/"
                      r"(?:Versions/A/)?Support/" + expected + "$", data.stdout)):
        return int(pid[1])
    return None


def release(device, recheck):
    require(re.fullmatch(r"disk[0-9]+(?:s1)?", device), "Invalid device name")
    result = admin(DISK, "unmount", device)
    if not result.returncode:
        return
    # A busy editor, Finder or loginwindow is never a reason to retry.
    match = re.search(r"dissented by PID ([0-9]+) \(/System/Library/Frameworks/"
                      r".*/Metadata\.framework/(?:Versions/A/)?Support/mds(?:_stores)?\)",
                      result.stdout + result.stderr)
    require(match, "Normal unmount declined. Close files or unlock the Mac. No force unmount.")
    pids = tuple(map(spotlight_pid, SERVICES))
    require(all(pids) and int(match[1]) in pids, "Not a confirmed Spotlight hold")
    recheck()
    print("Spotlight holds this volume. Requesting one graceful indexing service restart.", flush=True)
    try:
        for name in SERVICES:
            require(admin(LAUNCH, "kill", "SIGTERM", name).returncode == 0, "Spotlight did not accept restart")
        time.sleep(0.25)
        require(not admin(DISK, "unmount", device).returncode, "Mount still busy. No further attempts.")
    finally:
        for name in reversed(SERVICES):
            if not spotlight_pid(name):
                admin(LAUNCH, "kickstart", name)
        for _ in range(10):
            if all(map(spotlight_pid, SERVICES)):
                break
            time.sleep(0.25)
        else:
            raise ValueError("Check Spotlight service status before continuing")


def same(expected):
    rows, pair = media.scan()
    require(identify(rows, pair) == expected, "Recovery media changed. Stopping before further operations.")
    return pair


def separate(expected, first):
    def unchanged():
        require(plan(same(expected)) == first, "Mount state changed before unmount")

    usb, root = (name for name, _ in expected[1])
    unchanged()
    try:
        release((usb, root)[first], unchanged)
        # Disk Arbitration can release both filesystems in one operation.
        # If only the stick was released, check the exposed volume anew.
        pair = same(expected)
        require(not pair[first].get("MountPoint"), "Unmount did not persist")
        if first == 0 and pair[1].get("MountPoint"):
            def exposed():
                pair = same(expected)
                require(not pair[0].get("MountPoint") and pair[1].get("MountPoint", "").casefold()
                        == "/volumes/ubuntu" and media.status(pair[1]) in READY, "Unexpected underlying mount")
            exposed()
            if media.status(pair[1]) == "writable":
                release(root, exposed)
    finally:
        # Do not assume either BSD node is still ours after a failure.
        failed = False
        for index, args in enumerate(((usb,), ("readOnly", root))):
            item = same(expected)[index]
            if not item.get("MountPoint"):
                failed |= admin(DISK, "mount", *args).returncode != 0
        require(not failed, "Normal remount incomplete. Check Disk Utility before continuing")


def run(*, remember):
    require(os.getuid() == os.geteuid() != 0 and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=8).strip() == b"24G720",
            "Use the signed-in account on the original macOS build")
    path = checked_workspace() / "recovery-pair-v1"
    rows, pair = media.scan()
    expected = identify(rows, pair)
    if remember:
        require(media.check() == 0, "No record saved: complete recovery verification first")
        same(expected)
        pin(path, expected[0], remember=True)
        print("Verified local pairing record. No mount or boot changes.")
        return 0
    pin(path, expected[0], remember=False)
    first = plan(pair)
    if first is not None:
        require(sys.stdin.isatty() and sys.stdout.isatty() and os.tcgetpgrp(0) == os.getpgrp()
                and os.stat("/dev/console").st_uid == os.getuid()
                and not any(k in os.environ for k in ("SSH_TTY", "SSH_CONNECTION", "SSH_CLIENT")),
                "Use a foreground Terminal on the Surface")
        require(not admin("-v").returncode, "Use sudo -v in the local Terminal first")
        print("Close files on both Ubuntu volumes. A Spotlight hold may briefly restart indexing.")
        print("Type SEPARATE for normal unmount and remount only: ", end="", flush=True)
        require(sys.stdin.readline() == "SEPARATE\n", "Cancelled")
        separate(expected, first)
    same(expected)
    result = media.check()
    same(expected)
    return result
