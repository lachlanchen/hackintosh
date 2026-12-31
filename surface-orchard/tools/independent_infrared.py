"""One locally approved passive still. Never request an exposure or read an image here."""
import fcntl
import os
import stat
import subprocess
import sys
import time

import camera_runtime as camera
import graphics_health
import fusion_state as state
import independent_devices as auto
from fusion_state import require
from orchard_postboot import ROOT, camera_clients_present
from trial_devices import PATTERN_ARMED, PINS, camera_wiring
from trial_fusion import ADMIN, HELPERS, INFRARED, stopped
from verify_recovery import digest

LIGHT = (state.WHITE, "idle", "locked", "locked")
STANDBY = (state.WHITE, state.STANDBY, PATTERN_ARMED, "locked")
TESTED = (state.WHITE, state.STANDBY, state.BARS, "tested")
DONE = (*TESTED[:3], state.EXPOSED)
CONSUMED = (*TESTED[:3], "consumed")
CANCELLED = (*TESTED[:3], "expired")
# The required state before each action is also the previous action's
# readback. Take it once at the last boundary before issuing the command.
STEPS = (("ir-pulse", state.IDLE), ("ir-standby", LIGHT),
         ("ir-pattern", STANDBY), ("ir-still", TESTED))
LOCAL = {"ir-guard": "11a72f0e817e17f1b41d1605a0016aca7ec20b880b21215c794f007435dfcda6",
         "ir-still": "6003a7b1554cc5da10b60a1813f2ce134c57bf2695120ba8dd09fdfa714e1cde"}


class ExpiredStill(ValueError):
    """The driver still records an armed ticket, but its window has closed."""


def phase(nodes, now):
    value, ident = auto.color(nodes, passive=True)
    require(type(ident) is int and 0 < ident < 1 << 64 and value in ("rgb-on-demand", "rgb-ready"),
            "No independent passive camera with valid mapping")
    cam, = nodes[0]["IORegistryEntryChildren"]
    status = state.check_camera(cam, passive=True)
    require(status in (state.IDLE, LIGHT, STANDBY, TESTED, state.ARMED, DONE, CANCELLED) and
            (value == "rgb-ready" or status == state.IDLE), "Interrupted or expired IR check. Do not retry.")
    if status == CANCELLED:
        # readLive cancels the ticket under the camera lock before color starts.
        # An elapsed deadline, a power event or a failed open isn't that handoff.
        require("InfraredPreviewDeadlineUS" not in cam and
                "stream stopped" in (cam["FrontCaptureStatus"], cam["RearCaptureStatus"]),
                "IR cancellation without a clean color shutdown. Do not retry.")
    if status == state.ARMED:
        remaining = cam["InfraredPreviewDeadlineUS"] - now
        if remaining <= 0:
            raise ExpiredStill("IR approval expired without a recorded exposure. Do not retry.")
        require(remaining <= 30_000_000, "Invalid IR deadline")
    return ident, status


def snapshot():
    require(camera.run("/usr/bin/sw_vers", "-buildVersion").strip() == b"24G720", "Unqualified macOS build")
    session = camera.run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip()
    loaded = camera.run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    if not auto.loaded_once(loaded, state.CAMERA, "0.1.0", auto.PASSIVE_UUID):
        return None
    require(session and not stopped({"boot_session": session}) and
            state.no_legacy_service(camera.registry) and not camera_clients_present(),
            "Trial stopped, other camera service or open camera client")
    nodes = camera.registry("-k", "orchard,front-scene-trial", 2)
    return session, *phase(nodes, state.uptime_us())


def update_guard():
    """Bind an existing app upgrade to this quiet independent camera and boot."""
    from update_camera_app import idle
    idle()
    first = snapshot()
    require(first is not None and first[2] in (state.IDLE, DONE, CANCELLED),
            "Need an idle independent camera with no IR check in progress")
    build = camera.release_build(camera.EXT)
    require(build in ("14", "15"), "Independent update requires Camera 14 or 15")
    team = camera.verify_stream_release((build,))
    seal = viewer_seal()

    def unchanged():
        require(snapshot() == first and viewer_seal() == seal,
                "Camera session or installed viewer changed during update")
        camera.require_active_release(team, build)
        idle()

    return unchanged


def helpers():
    for helper, _ in INFRARED.values():
        require(helper.resolve(strict=True) == helper and helper.is_file()
                and os.access(helper, os.X_OK) and digest(helper) == PINS[helper],
                "Unconfirmed IR helper")


def local_tools():
    """Require one unchanged local pair; never silently switch to Terminal prompts."""
    build = ROOT / "build"
    require(build.is_dir() and build.resolve(strict=True) == build, "Unconfirmed local build directory")
    for folder in sorted(build.glob("ir-local.????????")):
        info = folder.lstat()
        if (not stat.S_ISDIR(info.st_mode) or folder.resolve(strict=True) != folder or
                info.st_uid != os.getuid() or info.st_mode & 0o077):
            continue
        for name, pin in LOCAL.items():
            path = folder / name
            if not path.is_file():
                break
            item = path.lstat()
            if (not stat.S_ISREG(item.st_mode) or item.st_uid != os.getuid() or item.st_nlink != 1
                    or item.st_mode & 0o022 or not os.access(path, os.X_OK) or digest(path) != pin):
                break
        else:
            return {key: ((folder / exe.name) if exe.name in LOCAL else exe, option)
                    for key, (exe, option) in INFRARED.items()}
    raise ValueError("Missing reviewed IR dialogs. Use tools/build_ir_local.py before an attended test.")


def attend():
    require(os.getuid() == os.geteuid() != 0 and sys.stdin.isatty() and sys.stdout.isatty() and
            os.tcgetpgrp(sys.stdin.fileno()) == os.getpgrp() and os.stat("/dev/console").st_uid == os.getuid() and
            not any(key in os.environ for key in ("SSH_CONNECTION", "SSH_TTY", "SSH_CLIENT")),
            "Use a foreground Terminal at the Surface")
    require(b"AC Power" in camera.run("/usr/bin/pmset", "-g", "ps") and camera.registry("-c", "IntelAccelerator", 1),
            "Require AC power and the Intel display")


def preview_state(identity):
    """Only status and the remaining lease. Never open an input or fetch a frame."""
    nodes = camera.registry("-k", "orchard,front-scene-trial", 2)
    mode, observed = auto.color(nodes, passive=True)
    require(mode == "rgb-ready" and type(observed) is int and observed == identity,
            "Passive camera changed. Do not retry.")
    cam, = nodes[0]["IORegistryEntryChildren"]
    value = state.check_camera(cam, passive=True)
    if value == state.ARMED:
        remaining = cam["InfraredPreviewDeadlineUS"] - state.uptime_us()
        require(remaining <= 30_000_000, "Invalid IR deadline")
        return value, max(0, remaining)
    return value, 0


def infrared_viewer():
    pattern = r"^/Applications/Orchard Camera\.app/Contents/MacOS/OrchardCameraViewer --infrared-standby$"
    result = subprocess.run(["/usr/bin/pgrep", "-u", str(os.getuid()), "-f", pattern],
                            capture_output=True, timeout=3)
    sample = result.stdout.splitlines()
    if result.returncode == 1 and not sample:
        return None
    require(result.returncode == 0 and len(sample) == 1 and sample[0].isdigit()
            and int(sample[0]) > 1, "No unique infrared-only viewer")
    return int(sample[0])


def open_infrared():
    from update_camera_app import idle
    # LaunchServices ignores --args for an existing process. Never start a
    # second app, or consume the indicator opportunity on an RGB window.
    idle()
    subprocess.run(["/usr/bin/open", "-a", str(camera.VIEWER), "--args", "--infrared-standby"],
                   check=True, timeout=5)
    for _ in range(20):
        pid = infrared_viewer()
        if pid:
            return pid
        time.sleep(0.1)
    raise ValueError("Infrared viewer did not launch in standby. No light or exposure requested.")


def view_once(session, identity, *, dedicated=None):
    value, remaining = preview_state(identity)
    if value not in (CONSUMED, DONE) and (value != state.ARMED or not remaining):
        if value == CANCELLED:
            print("IR ticket expired or was cancelled by color video. No IR scene confirmed.")
        print("No active IR approval. Do not retry.")
        return 77
    end = time.monotonic() + remaining / 1e6 + 4
    if value == state.ARMED:
        # The signed viewer rechecks authorization on click, never on activation.
        print(f"Click Still once now ({remaining / 1e6:.1f}s remaining). Verify the indicator goes off.", flush=True)
        if dedicated is not None:
            require(infrared_viewer() == dedicated, "Infrared viewer closed. Do not retry.")
            subprocess.run(["/usr/bin/open", "-a", str(camera.VIEWER), "--args", "--infrared-standby"],
                           check=True, timeout=5)
            require(infrared_viewer() == dedicated, "Infrared viewer changed. Do not retry.")
        else:
            subprocess.run(["/usr/bin/open", str(camera.VIEWER)], check=True, timeout=5)
    taken = value in (CONSUMED, DONE)
    stopped_once = value == DONE
    while time.monotonic() < end:
        if value == DONE:
            taken = stopped_once = True
            if not camera_clients_present():
                require(snapshot() == (session, identity, DONE), "Unconfirmed IR release. Do not retry.")
                print("Driver reports passive exposure stopped and camera client closed. "
                      "Check the still in the viewer; no image was read here.")
                return 0
        elif value == CONSUMED and not stopped_once:
            taken = True
        elif value != state.ARMED or taken or not remaining:
            break
        time.sleep(0.5)
        value, remaining = preview_state(identity)
    print("No confirmed IR completion and release. Check the indicator. Do not retry.")
    return 77


def viewer_seal():
    from camera_archive import FILES
    from update_camera_app import inventory
    app = camera.VIEWER
    require(app.resolve(strict=True) == app, "Unexpected viewer path")
    before = app.lstat()
    files = inventory(app)
    require(files.keys() == FILES and os.path.samestat(before, app.lstat()), "Camera app changed")
    return before.st_dev, before.st_ino, files


def handoff(session, identity, seal, build, team, *, dedicated=None):
    # The helper already sampled the armed ticket. Repeating stapler, spctl
    # and kmutil here can cost much of its 30 s (or shorter) lifetime.
    attend()
    camera.require_active_release(team, build)
    require(camera.run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip() == session and
            not stopped({"boot_session": session}) and viewer_seal() == seal,
            "Boot or signed viewer changed. Do not retry.")
    if build in ("14", "15"):
        require(type(dedicated) is int and dedicated > 1, "No dedicated IR viewer. Do not retry.")
        return view_once(session, identity, dedicated=dedicated)
    return view_once(session, identity)


def local_console(actions):
    # The pinned helper returns before IOService lookup on this path. A sudo
    # timestamp check can fail even when this exact noninteractive command works.
    guard = actions["ir-pulse"][0]
    for prefix in ([], ADMIN):
        require(actions == local_tools(), "IR dialog helpers changed. No light requested.")
        require(subprocess.run([*prefix, guard, "--check-console"], stdin=subprocess.DEVNULL,
                               timeout=5).returncode == 0,
                "Need an unlocked local console and authorized IR helper. No light requested.")


def prepare_still(first, *, viewer=False, local=False):
    require(not local or viewer, "Local consent requires the viewer")
    session, identity, status = first
    require(status == state.IDLE, "Not a new check. Do not repeat the request.")
    attend()
    helpers()
    require(camera_wiring(), "Surface camera wiring not confirmed")
    build = camera.release_build(camera.EXT)
    require(build in camera.PASSIVE_RELEASES, "Unsupported camera release")
    seal = viewer_seal() if viewer else None
    team = camera.verify_stream_release((build,))
    if viewer:
        from surface_orchard import formats
        require(viewer_seal() == seal and formats(build, "sealed") == 0,
                "Expected signed viewer and all three camera formats. No indicator request.")
    if not local:
        require(subprocess.run(["/usr/bin/sudo", "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5).returncode == 0,
                "Use sudo -v in the local terminal before this test")
    actions = local_tools() if local else INFRARED
    graphics_health.trial_check(session)
    if local:
        local_console(actions)
    dedicated = None
    if viewer and build in ("14", "15"):
        dedicated = open_infrared()
        if not local:
            print("Infrared standby selected. Leave Still untouched until approval.", flush=True)
    elif viewer:
        # Selecting an input does not request a frame. Do this
        # before either the indicator deadline or the exposure deadline starts.
        if not local:
            print("In Orchard Camera select Surface Infrared Camera. Leave it stopped, then return here.",
                  flush=True)
            print("Locked is expected. Wait to click Still until this Terminal says to do so.", flush=True)
        subprocess.run(["/usr/bin/open", str(camera.VIEWER)], check=True, timeout=5)
    else:
        print("Close all camera apps.")
    if not local:
        print("The first check pulses only the front white indicator.")
        print("Confirm WHITE only if it lights alone and goes off. Standby and test bars then run once.")
        print("Only the signed viewer can request the still after your separate STILL approval.")
        require(input("At the Surface, work saved, screen visible, both lights off? Type READY: ") == "READY",
                "Cancelled before indicator test")
    for action, before in STEPS:
        attend()
        helpers()
        if dedicated:
            require(infrared_viewer() == dedicated, "Infrared viewer changed. No further request.")
        if viewer and action == "ir-still":
            require(viewer_seal() == seal, "Viewer changed before approval. No request.")
        require(snapshot() == (session, identity, before),
                f"{action}: camera, boot or previous transition not confirmed. No further request.")
        if local:
            require(actions == local_tools(), "IR dialog helpers changed. Do not retry.")
            # The pinned GUI helpers never read a reply from stdin. They and
            # the pattern reader require the inherited foreground TTY.
            result = subprocess.run([*ADMIN, *actions[action]], timeout=60)
            if result.returncode == 77:
                print(f"{action}: local consent cancelled, timed out or camera unavailable. No further step.")
                return 77
            result.check_returncode()
        else:
            subprocess.run([*ADMIN, *actions[action]], check=True, timeout=60)
    if viewer:
        if dedicated:
            require(infrared_viewer() == dedicated, "Viewer closed during approval. Do not retry.")
            return handoff(session, identity, seal, build, team, dedicated=dedicated)
        return handoff(session, identity, seal, build, team)
    require(snapshot() == (session, identity, state.ARMED), "Unconfirmed IR approval. Do not retry.")
    print("On Surface Infrared Camera, click Still once now. Verify the light goes off.", flush=True)
    return 0


def run(*, prepare=False, viewer=False, local=False):
    require(not local or viewer, "Local consent requires the viewer")
    require(not viewer or prepare, "Viewer needs attended still preparation")
    try:
        current = snapshot()
    except ExpiredStill as exc:
        if prepare:
            raise
        print("Independent passive IR: bars verified.", exc)
        return 77
    if not current:
        print("Passive IR not available on this driver. No camera access requested.")
        return 77
    if not prepare:
        if current[2] == CANCELLED:
            print("Independent passive IR: request cancelled, color stopped. No IR image confirmed. Do not retry.")
            return 77
        label = {state.IDLE: "idle", LIGHT: "indicator cycled", STANDBY: "standby",
                 TESTED: "bars verified", state.ARMED: "armed", DONE: "exposure stopped"}
        print("Independent passive IR:", label[current[2]], "No sensor request or image check.")
        return 0
    with (HELPERS / "request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        try:
            return prepare_still(current, viewer=viewer, local=local)
        except EOFError:
            raise ValueError("No local confirmation") from None
