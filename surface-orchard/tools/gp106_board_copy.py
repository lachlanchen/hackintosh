"""One attended GP106 diagnostic read after recovery and USB slot verification."""
import fcntl
from hashlib import sha256
import os
import stat
import subprocess
import time

import fusion_state as state
import graphics_health
import independent_devices as auto
import independent_infrared as ir
import stage_lease_all as lease
from fusion_state import require
from gp106_capture import private_folder
from trial_fusion import ADMIN, HELPERS, gpu_pending, login_snapshot
from verify_recovery import digest

HELPER = "997c0f2f1eeb9f6dce958a4c438deddc681b5fdf95c093e5f0075521208e0596"
POWER_HELPER = "9c446c39e91879a32976b8519d1200615f23f733268b872f9660d9ec4e8ac6d9"
SETTLE_HELPER = "233fc4bfb36bbd0d4311fa76add266a33cb1c0dabf1a9410655c49aeaa7fbf83"
LIMITS_HELPER = "a78bebcbc4d181ca6224f221d1c40089d81408d22ba25acac5370c80d6650f5b"
LINES_HELPER = "5875ad98c9efb44dfec5971e2009af2098e46dee7a11ea8192fd539c0254909e"
LENGTH = 0x90000


def reader(root, *, power=False, settle=None, limits=False, lines=False):
    if power and settle is None and not (limits or lines):
        # Cached-only callers may not have a login receipt. Choose a reader
        # from the loaded policy, without submitting an IOService request.
        nodes = ir.camera.registry("-c", "OrchardGP106Qualification", 1)
        settle = len(nodes) == 1 and nodes[0].get("OrchardLayoutPolicy") == "state-v12"
        limits = len(nodes) == 1 and nodes[0].get("OrchardLayoutPolicy") == "state-v13"
        lines = len(nodes) == 1 and nodes[0].get("OrchardLayoutPolicy") == "state-v14"
    require(sum(map(bool, (settle, limits, lines))) <= int(power), "One status-only observer required")
    name, pin, mode = ("request-power", POWER_HELPER, "power-state") if power else ("request-capture", HELPER, "capture")
    if settle:
        pin, mode = SETTLE_HELPER, "power-settle"
    if limits:
        pin, mode = LIMITS_HELPER, "power-limits"
    if lines:
        pin, mode = LINES_HELPER, "power-lines"
    for path in sorted((root / "build").glob("gp106.??????/" + name)):
        info = path.lstat()
        if (stat.S_ISREG(info.st_mode) and path.resolve(strict=True) == path and
                info.st_uid == os.getuid() and info.st_nlink == 1 and not info.st_mode & 0o022 and
                os.access(path, os.X_OK) and digest(path) == pin):
            return path
    raise ValueError(f"No pinned {name} helper. Build scripts/build_gp106.sh {mode} first.")


def check_live(*, power=False):
    ir.attend()
    status = ir.snapshot()
    login = login_snapshot()
    allowed = (state.IDLE, ir.DONE, ir.CANCELLED) if power else (state.IDLE, ir.DONE)
    require(login and status and status[0] == login.get("boot_session") and status[2] in allowed
            and login.get("fusion_trial") == "auto" and login.get("auto_gtx_loaded") is True
            and login.get("auto_passive") is True and type(login.get("auto_camera")) is int
            and login["auto_camera"] == status[1],
            "Expected an independent GTX profile login with the camera idle, not an interrupted test")
    loaded = ir.camera.run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    desktop = next((name for name, uuid in auto.DESKTOP.items()
                    if auto.loaded_once(loaded, state.WIFI, "1.0.0", uuid)), None)
    gpu = auto.POWER_PROFILES.get(desktop, auto.CAPTURE_UUID)
    require((desktop in auto.POWER_PROFILES) == power and auto.loaded_once(loaded, state.GPU, "0.1.0", gpu) and
            (desktop or auto.loaded_once(loaded, state.WIFI, "1.0.0", auto.PEER_UUID)),
            "Running GTX and peer drivers do not match")
    profile = desktop or "peer.cfg"
    # The login observer records the station UUID before the station has
    # necessarily published both firmware roles. Missing role flags alone
    # must not select Peer, bypass Run media verification or cancel the GTX.
    early = (desktop and login.get("marvell_build") == "native-independent"
             and login.get("auto_station_family", desktop) == desktop
             and login.get("auto_radio") in ("unconfirmed", "waiting", "initializing")
             and not any(k.startswith("fusion_") and k != "fusion_trial" for k in login)
             and not any(k in login for k in ("auto_peer", "auto_ready", "auto_share", "auto_wireless",
                                               "auto_home36", "auto_map", "auto_policy", "auto_late",
                                               *state.DESKTOP_MARKERS.values())))
    require(early or state.automatic_profile(login) == profile, "Login and loaded station disagree")
    return login, profile


def confirm_status(helper, *, local):
    if local:
        from device_dialogs import selected
        # The no-argument, pinned observer only checks readiness. Confirm
        # before the persistent veto is created, never after a PCI request.
        dialog = selected("gtx-consent")
        require(subprocess.run([*ADMIN, helper], stdin=subprocess.DEVNULL, timeout=10).returncode == 0,
                "No authorized status observer. No GPU request.")
        require(selected("gtx-consent") == dialog and
                subprocess.run([dialog, "--confirm-status"], timeout=45).returncode == 0,
                "Not confirmed. No request.")
        return
    require(subprocess.run([ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
            "Missing local authorization. No GPU request.")
    print("One GTX status test can freeze the Mac or blank the display. Stay at the Surface,")
    print("work saved, panel visible, Camera closed, lights off, base, AC and en1 attached.")
    try:
        answer = input("Type STATUS for one observation without a ROM read or firmware execution: ")
    except EOFError:
        answer = ""
    require(answer == "STATUS", "Not confirmed. No request.")


def power_status(usb=None, *, local=False):
    """A cached report by default. Only the attended Relay command can write a request."""
    require(not local or usb is not None, "The desktop confirmation requires an attended observation")
    root = lease.base.ROOT
    if usb is None:
        helper = reader(root, power=True)
        return subprocess.run([helper, "--result"], timeout=10).returncode
    from peer_start import verified_media
    initial = check_live(power=True)
    require(initial[1] in auto.POWER_PROFILES, "Expected a status-only GTX profile")
    options = {"power": True, "settle": initial[1] == "wake.cfg"}
    if initial[1] == "join.cfg":
        options["limits"] = True
    if initial[1] in state.LINES_PROFILES:
        options["lines"] = True
    helper = reader(root, **options)
    mounts, pair = verified_media(usb, profile=initial[1], live=True)
    with (HELPERS / "request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        login, profile = initial
        require(profile in auto.POWER_PROFILES and check_live(power=True) == initial,
                "Boot, camera or station changed. No GPU request.")
        require(subprocess.run([helper], timeout=10).returncode == 0,
                "Unavailable status driver, AC, Intel panel, mapper or separate en1 default route")
        start = time.monotonic()
        if local:
            graphics_health.trial_check(login["boot_session"])
            require(reader(root, **options) == helper, "Observer changed. No GPU request.")
        confirm_status(helper, local=local)
        require(time.monotonic()-start < 60, "Confirmation expired. No request.")
        graphics_health.trial_check(login["boot_session"])
        require(check_live(power=True) == initial and lease.base.mounted_identity(mounts) == pair and
                reader(root, **options) == helper and time.monotonic()-start < 75,
                "Confirmation, helper or live state changed. No request.")
        with graphics_health.live_watch(85, session=login["boot_session"]) as watch:
            require(time.monotonic()-start < 75, "Confirmation expired while arming the display observer.")
            with gpu_pending(login, label="GTX power status"):
                watch.permit()
                require(subprocess.run([*ADMIN, helper, "--observe-power"], timeout=30).returncode == 0 and
                        subprocess.run([helper, "--result"], timeout=10).returncode == 0,
                        "No confirmed GP106 status and release. Do not retry on this boot.")
                watch.permit(fresh=True)
                # Keep both the pending marker and the shared lock through delayed resets.
                watch.settle_gtx()
    return 0


def validate_copy(body, node):
    require(isinstance(node, dict) and len(body) == LENGTH and body[:2] == b"\x55\xaa" and
            node.get("OrchardLayoutPolicy") == "capture-v10" and
            node.get("OrchardBoardBudget") == "two-passes-v1" and
            node.get("OrchardBoardState") == "surface-image-and-released" and
            node.get("OrchardDecodeRestored") is True and
            node.get("OrchardBoardFingerprint") == sha256(body).digest() and
            not any(k in node for k in ("OrchardBoardFault", "OrchardBoardTransaction", "OrchardBoardStep",
                                        "OrchardBoardCleanup", "OrchardGP106BoardCopy")),
            "Incomplete board read or changed PCI state. Do not retry.")


def output_ready(out, pending):
    # Match request_capture.m before recording any request. A local file
    # failure must not consume the one opportunity on this boot.
    fd = out.fileno()
    info = os.fstat(fd)
    flags = fcntl.fcntl(fd, fcntl.F_GETFL)
    volume = os.fstatvfs(fd)
    require(stat.S_ISREG(info.st_mode) and info.st_uid == os.getuid() != 0 and
            info.st_nlink == 1 and stat.S_IMODE(info.st_mode) == 0o600 and
            info.st_size == out.tell() == 0 and (flags & os.O_ACCMODE) == os.O_WRONLY and
            not flags & os.O_APPEND and os.path.samestat(info, pending.lstat()) and
            volume.f_frsize > 0 and volume.f_bavail * volume.f_frsize >= LENGTH,
            "Need an empty private output and space for the whole image. No request sent.")
    return info


def collect(parent, helper, login, watch):
    from check_gp106_vbios import _unchanged, read_saved

    directory = private_folder(parent, "board")
    pending, path = directory / "incomplete", directory / "board.rom"
    with os.fdopen(os.open(pending, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600), "wb") as out:
        original = output_ready(out, pending)
        with gpu_pending(login, label="Surface ROM"):
            watch.permit()
            require(subprocess.run([*ADMIN, helper, "--capture"], stdout=out, timeout=30).returncode == 0,
                    "No verified board result. Do not retry on this boot.")
            out.flush()
            os.fsync(out.fileno())
            info = os.fstat(out.fileno())
            require(os.path.samestat(original, info) and info.st_nlink == 1 and info.st_size == LENGTH and
                    info.st_uid == os.getuid() and stat.S_IMODE(info.st_mode) == 0o600 and
                    _unchanged(info, pending.lstat()), "Output changed")
            body = read_saved(pending)
            node, = ir.camera.registry("-c", "OrchardGP106Qualification", 1)
            validate_copy(body, node)
            watch.permit(fresh=True)
            require(_unchanged(info, pending.lstat()), "Private result changed")
            os.link(pending, path, follow_symlinks=False)
            pending.unlink()
            published = path.lstat()
            require(os.path.samestat(info, published) and published.st_nlink == 1 and
                    published.st_mode == info.st_mode and published.st_uid == info.st_uid and
                    read_saved(path) == body and _unchanged(published, path.lstat()), "Board readback changed")
    return path


def attended(root, mounts, pair, initial):
    with (HELPERS / "request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        login, profile = check_live()
        require((login, profile) == initial, "Boot or device changed during recovery checks. No request.")
        if profile in auto.DESKTOP:
            from stage_wireless import desktop
            trial, verify = desktop(profile)
            lease.checked_entry(mounts[0], trial, lease.inventory(trial.profile), verify)
        helper = reader(root)
        require(subprocess.run([helper], timeout=10).returncode == 0,
                "Unavailable GTX, AC, Intel panel, mapper or separate en1 default route")
        require(subprocess.run(["/usr/bin/sudo", "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
                "Use sudo -v in this local Terminal first")
        print("This GTX test may blank the display or freeze the Mac. Stay at the Surface with work saved,")
        print("screen visible, cameras closed, lights off, charger, keyboard base and en1 attached.")
        start = time.monotonic()
        try:
            answer = input("Type BOARD to read once without flashing or executing: ")
        except EOFError:
            answer = ""
        require(answer == "BOARD" and time.monotonic()-start < 60, "Not confirmed. No request.")
        graphics_health.trial_check(login["boot_session"])
        require(check_live() == (login, profile) and
                lease.base.mounted_identity(mounts) == pair and reader(root) == helper and
                time.monotonic()-start < 75, "Confirmation or live state changed. No request.")
        with graphics_health.live_watch(60, session=login["boot_session"]) as watch:
            require(time.monotonic()-start < 75, "Confirmation expired while arming the display observer.")
            path = collect(root / "private", helper, login, watch)
        print("Verified two passes, release and private readback:", path.relative_to(root))
        print("Untrusted diagnostic data. No flashing, NVRAM writes or GPU execution.")
        print("Review offline without another hardware request: ./orchard gpu-review", path.relative_to(root))
        return 0
