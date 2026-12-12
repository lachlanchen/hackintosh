"""Read-only evidence for the attended Kingston camera boot, not a restart command."""
import os
from pathlib import Path
import plistlib
import re
import subprocess

from normal_camera_warmup import DUAL_RELEASES, STREAM_RELEASES, verify_stream_release
from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED
from stage_calibration import compare, inspect
from stage_front_id import CAMERA, DUAL, SCENE
from usb_gpu_visibility import inventory
from verify_recovery import digest


# Only describe the menu whose actual default and timeout we inspected.
BOOT_FILES = {
    "EFI/boot/bootx64.efi": "6fe6e1bcbe6cf6baec8e056d40361ca1aa715cc04ddcc2855351de060b84350b",
    "EFI/boot/grubx64.efi": "1f24ea5de841e14577a729b6dc29a6763ebffaee4f3df1d34c5408bff6e985e8",
    "boot/grub/grub.cfg": "779e1859a274a4d6a7ed7cd6a55db371a361076b6f33afb341b8ae3ba137ad0c",
}
UU_DIR = "/Applications/UURemote.app/Contents/MacOS/"
PACKED = "packed video and rear bars trial"


def check_picker(config):
    boot = config.get("Misc", {}).get("Boot", {})
    quirks = config.get("UEFI", {}).get("Quirks", {})
    if (boot.get("ShowPicker") is not True or type(boot.get("Timeout")) is not int
            or boot["Timeout"] != 5 or quirks.get("RequestBootVarRouting") is not True):
        raise ValueError("Unrecognized camera picker, timeout or firmware routing")


def verify_media(usb, installed, trial=CAMERA):
    verify_stream_release(DUAL_RELEASES if trial == DUAL else STREAM_RELEASES)
    base, staged = inventory(SCENE.profile), inventory(trial.profile)
    compare(base, staged, trial)
    inspect(usb, installed, base, staged, ready=True, trial=trial)
    for file, pin in BOOT_FILES.items():
        if (usb/file).is_symlink() or digest(usb/file) != pin:
            raise ValueError("Different USB loader or GRUB menu; do not assume a default")
    check_picker(plistlib.loads((usb/"SB2"/trial.slug/"config.plist").read_bytes()))


def video_profile(data, viewer, extension, usb, installed):
    """Read back the camera + normal-radio fallback even on another dual-video boot."""
    from check_startup import audit as startup
    from stage_devices import BASE_PINS
    if os.getuid() == 0 or data.get("macos_build") != "24G720":
        raise ValueError("Use the qualified 24G720 desktop, without sudo")
    usb, installed = usb.resolve(strict=True), installed.resolve(strict=True)
    verify_media(usb, installed, DUAL)
    folder = usb/"SB2"/DUAL.slug
    if any(digest(folder/name) != pin for name, pin in BASE_PINS.items()):
        raise ValueError("Unrecognized video.cfg camera, radio or OpenCore configuration")
    print("Verified Kingston video.cfg: both color cameras, count-only Marvell, five-second OpenCore picker.")
    print("The earlier GRUB menu defaults to Ubuntu. No restart, device activation or boot changes.")
    if startup(data, viewer, extension, dual=True):
        print("The running desktop does not meet all video.cfg checks. Media verification is separate.")
        if data.get("marvell_build") == "native-attach-blocked":
            print("Retired radio trial detected. Do not attach it or select devices.cfg.")
        print("For a future attended test only: Kingston GRUB > c > configfile /video.cfg")
        return 77
    return 0


def running(text, path):
    # Ignore nested launchctl sections, which also contain a state and a path.
    return (re.findall(r"^\tstate = (.*)$", text, re.MULTILINE) == ["running"] and
            re.findall(r"^\tprogram = (.*)$", text, re.MULTILINE) == [path])


def remote_agent(plist):
    sessions = plist.get("LimitLoadToSessionType")
    return (plist.get("Label") == "com.netease.uuremote.agent" and
            plist.get("ProgramArguments") == [UU_DIR+"UURemoteService", "-agent"] and
            "Program" not in plist and not plist.get("Disabled") and
            plist.get("RunAtLoad") is True and isinstance(sessions, list) and
            "LoginWindow" in sessions and "Aqua" in sessions)


def query(*command):
    return subprocess.check_output(command, text=True, stderr=subprocess.DEVNULL, timeout=8)


def uu_present():
    config = Path("/Library/LaunchAgents/com.netease.uuremote.agent.plist")
    return (remote_agent(plistlib.loads(config.read_bytes())) and
            running(query("/bin/launchctl", "print", "system/com.netease.uuremote.daemon"),
                    UU_DIR+"UURemoteDaemon") and
            running(query("/bin/launchctl", "print", f"gui/{os.getuid()}/com.netease.uuremote.agent"),
                    UU_DIR+"UURemoteService"))


def route_present():
    text = query("/sbin/route", "-n", "get", "default")
    return bool(re.search(r"^\s*interface:\s+en1$", text, re.MULTILINE) and
                re.search(r"^\s*status: active$", query("/sbin/ifconfig", "en1"), re.MULTILINE))


def application_count():
    # Ask Workspace, not the apps. Never query titles, documents or UI contents.
    result = query("/usr/bin/osascript", "-l", "JavaScript", "-e", """
        ObjC.import("AppKit");
        const keep = ["com.apple.Terminal", "com.apple.finder", "com.netease.uuremote"];
        $.NSWorkspace.sharedWorkspace.runningApplications.js.filter(app =>
            app.activationPolicy === 0 && !keep.includes(ObjC.unwrap(app.bundleIdentifier))
        ).length
    """).strip()
    if not re.fullmatch(r"[0-9]+", result):
        raise ValueError("Could not count foreground applications")
    return int(result)


def camera_state(data, viewer, extension):
    camera = data.get("front_camera_trial") or {}
    build = camera.get("scene_build")
    if (data.get("legacy_camera_kext_loaded") is not False or viewer != extension or viewer not in STREAM_RELEASES
            or camera.get("front_scene") != SCENE_ATTACHED
            or build not in (DUAL_VIDEO, PACKED, "continuous video trial", "unbinned video trial")
            or camera.get("front_field") not in ("wide", "full", "standard")
            or (build != DUAL_VIDEO and camera.get("rear_id") != "idle")
            or (build == DUAL_VIDEO and (viewer not in DUAL_RELEASES or
                                         camera.get("rear_capture") not in ("idle","stream stopped")))
            or camera.get("driver_status") not in ("idle", "stream stopped")
            or (build == PACKED and camera.get("rear_pattern") not in ("idle", "OV8865 bars verified"))):
        raise ValueError("Camera is busy, faulted or unverified. Check status before any restart.")
    return build


def audit(data, viewer, extension, usb, installed):
    if os.getuid() == 0 or data.get("macos_build") != "24G720":
        raise ValueError("Run from the recorded 24G720 desktop, without sudo")
    print("Remote camera restart check: observation only. No restart or automatic login.")
    for label, probe in (("UU services running and LoginWindow agent configured", uu_present),
                         ("Recorded en1 default route and active link", route_present),
                         ("AC connected", lambda: data.get("ac_power") is True)):
        try:
            ok = probe()
        except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
            ok = False
        print(("  Present: " if ok else "  Not confirmed: ") + label)
    print("  Other regular apps (excluding UU, Terminal, Finder):", application_count())
    print("These observations cannot verify saved work or predict remote reconnection.")
    current = camera_state(data, viewer, extension)
    if current == DUAL_VIDEO:
        print("Dual video driver already active. No restart for this driver.")
        return 0
    target = DUAL if viewer in DUAL_RELEASES and (usb/"video.cfg").is_file() else CAMERA
    if current == PACKED and target == CAMERA:
        print("The packed camera driver is already active. No restart for this driver.")
        return 0
    verify_media(usb.resolve(strict=True), installed.resolve(strict=True), target)
    print(f"Verified {target.slug}.cfg and rescue. The running system does not confirm the target driver.")
    print("Kingston GRUB defaults to Ubuntu after 30 s; the 5 s OpenCore picker comes later.")
    print("Firmware order unknown. Keep UU online. No unattended restart.")
    print(f"When physically present: Kingston GRUB > c > configfile /{target.slug}.cfg")
    return 77
