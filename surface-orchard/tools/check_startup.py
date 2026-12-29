"""Read-only check for the recorded 24G720 daily configuration, not a boot-device detector."""
import os
from pathlib import Path
import plistlib
import re
import subprocess

from normal_camera_warmup import DUAL_RELEASES, FIELD_DIR, FIELD_JOB, ROOT, STREAM_RELEASES, verify_field_setup
from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED
from verify_recovery import digest

PREFIX = "art.lazying.surface-orchard."
RADIO = FIELD_DIR.parent / "Radio"
RADIO_JOB = FIELD_JOB.with_name(PREFIX + "radio.plist")
LEGACY_SCRIPT = "f90027b27e9424a5de20d93cc2a3e0fa25f3a3b7a59d19442d10d2aa1f418f1d"
NATIVE_SCRIPT = "a5a75e604d298b584badadd8f29c06479cbfc84bad633a151e6620108906600a"
NORMAL_SCRIPT = "013141c926aa566e7b3c75562b3908f5b58f4000020ef2de3ccdceb4f65bf46f"
COMBO_SCRIPT = "9397d6cf2fe256206aa59c12a1dcb953cf5193a716c4ac8bb1429b348b3dafa9"
NORMAL_PINS = {
    "normal-boot": "f3d7c0c7ab94acf418c96b7aecd3f66b7d8c0d2bbf605bdf147222620decfb52",
}
FIRST_EARLY = {
    "normal-boot": "03fe024fc07b37f5955091976c814abb94b03d2d349037eabaa17c0810bfcda7",
    "native-boot": "7af3f0b5d5a7d56fc9b8478c9843006b3e6616ffdcf9e4cfb253165287de6e16",
}
EARLY_PINS = {
    "normal-boot": "37974077044a5126a5ecd553ddaeecf2a21253bb058f602d6136eb0493ec9afd",
    "normal-boot-login": NORMAL_PINS["normal-boot"],
}
EARLY_PENDING = ".early-station-pending"
NATIVE_PINS = {
    "native-boot": "2ff16d21eb40656f00a4fa619542854502782a9ea27c3c4804d6cb87ccbbf874",
    "attach-station-v12": "9fd2f5ff58eef6bb00a4248cf81f525ea45fec0fa63e47b7ae8a70a9ec5861d2",
}
EARLY_USB_PINS = {
    "native-boot": "b1d5c0540a5e2c4c2ccc400c29419fa1d99a10829df3486c71d3ef0459c825bc",
    "native-boot-login": NATIVE_PINS["native-boot"],
}
EARLY_USB_PENDING = ".early-usb-pending"
SECOND_EARLY = {"normal-boot": EARLY_PINS["normal-boot"], "native-boot": EARLY_USB_PINS["native-boot"]}
SETTLED_PINS = {
    "normal-boot": "805bcc7d10a20f991c8ee61a118c5f4bc99dfa844181dd63c6ba56e961e7c7d1",
    "native-boot": "7037ec546d19e4b746d5107f70042f9c6f7e98bbafd428925c5d4c98db841f72",
}
REGISTRY_PINS = {
    "normal-boot": "22f583d0b565de7dd2c659377b52fc835a82a98f975a4c19e96ba382a092da50",
    "native-boot": "12440185de8ae5fd24dc6345d2b58f698f1400b2f143b7ff8022e3c44d657653",
}
RESAMPLE_PINS = {
    "normal-boot": "a6255cfa3cb14033c1bcf1daf9eb438bd3f5d84ac890ddd36e6b184e0b1c100e",
    "native-boot": "d3dc8ab79a77d2e743f53c90359af838a878c117f8863ad555b2f4e28edcf67c",
}
LOGIN_PINS = {
    "normal-boot": "72f6531aa4e79c3f307804e14bcbe9ca2b0821b4486f6486976dfd5723068140",
    "native-boot": "8301ae10392e479e8975dac5ac91ae4fa608df2f78eac5ef66a1d90709f791a8",
}
SNAPSHOT_PINS = {
    "normal-boot": "00c9e649c63f182e5c2c53c98ba2221db177f50eaec0cfd2ee88e7b5b4d26231",
    "native-boot": "482f4bf8407d6226e0112216103e3e7871310a5d8e709bc091c129518db1482c",
}
DIRECT_PINS = {
    "normal-boot": "4b986877ca56b4ebe3c61949fa67d35c57073002de7b8af3222008c2272c17d9",
    "native-boot": "2263ad7e4b69ee175476e7703ceac86aee742ab81ea0d817684d9160cb218c3c",
}
RADIO_PINS = {
    "marvell_fwupload": "3db123a9f6a8d32aa0554b0e7846821c58a491a227db2368fe0b4f12e70fa043",
    "orchard_scan_reader": "3b0fb204be75bc69b02dc22509659f127a565d4dcd69c5440703f664cfaa8f0d",
    "pcie8897_uapsta.bin": "cf4f51f41bd7ef4d7fe65fb76b8a2a0897bc70a0742bc4aea13d93b03fffd03a",
}


def job_matches(cfg, path, args, loaded, overrides, *, oneshot, stopped=False):
    if (not isinstance(cfg, dict) or cfg.get("Label") != path.stem or cfg.get("ProgramArguments") != args or
            cfg.get("RunAtLoad") is not True or cfg.get("Disabled") or "Program" in cfg or
            "disabled services = {" not in overrides):
        return False
    for line in overrides.splitlines():
        if f'"{path.stem}"' in line and line.strip() != f'"{path.stem}" => enabled':
            return False
    # Nested launchctl sections also have 'state' and 'path'. Use the job's own fields.
    if loaded.splitlines().count("\targuments = {") != 1 or (
            "\targuments = {\n\t\t" + "\n\t\t".join(args) + "\n\t}\n" not in loaded):
        return False
    entries = re.findall(r"^\t([^\s=][^=\n]*?) = ([^\n]+)$", loaded, re.MULTILINE)
    fields = dict(entries)
    if (fields.get("path") != str(path) or fields.get("program") != args[0] or
            "runatload" not in fields.get("properties", "").split(" | ") or
            not re.fullmatch("[1-9][0-9]*", fields.get("runs", ""))):
        return False
    if stopped:
        # The repair installer can recognize a single refusal, never a successful run.
        return (oneshot and path == RADIO_JOB and args == ["/bin/sh", str(RADIO / "start-trial.sh")] and
                len(entries) == len(fields) and "pid" not in fields and "last terminating signal" not in fields and
                fields.get("runs") == "1" and fields.get("state") == "not running" and
                fields.get("last exit code") == "77: EX_NOPERM")
    if oneshot:
        return fields.get("state") == "not running" and fields.get("last exit code") == "0"
    return fields.get("state") == "running"


def check_job(path, args, *, oneshot, stopped=False):
    domain = "system" if oneshot else f"gui/{os.getuid()}"
    def launchctl(command, target):
        return subprocess.check_output(["/bin/launchctl", command, target], text=True,
                                       stderr=subprocess.DEVNULL, timeout=8)
    if path.is_symlink() or path.stat().st_uid != (0 if oneshot else os.getuid()):
        return False
    return job_matches(plistlib.loads(path.read_bytes()), path, args,
                       launchctl("print", domain + "/" + path.stem),
                       launchctl("print-disabled", domain), oneshot=oneshot, stopped=stopped)


def camera_job():
    verify_field_setup()
    return check_job(FIELD_JOB, ["/bin/sh", str(FIELD_DIR / "start-standard.sh")], oneshot=True)


def early_files(*, usb=False):
    path = RADIO / ("native-boot" if usb else "normal-boot")
    pins = EARLY_USB_PINS if usb else EARLY_PINS
    if path.is_symlink() or not path.is_file():
        return {}
    current = digest(path)
    if current in (REGISTRY_PINS[path.name], RESAMPLE_PINS[path.name], LOGIN_PINS[path.name],
                   SNAPSHOT_PINS[path.name], DIRECT_PINS[path.name]):
        backups = {path.name+"-v2": SECOND_EARLY[path.name], path.name+"-v3": SETTLED_PINS[path.name]}
        if current != REGISTRY_PINS[path.name]:
            backups[path.name+"-v4"] = REGISTRY_PINS[path.name]
        if current in (SNAPSHOT_PINS[path.name], DIRECT_PINS[path.name]):
            backups[path.name+"-v5"] = LOGIN_PINS[path.name]
        if current == DIRECT_PINS[path.name]:
            backups[path.name+"-v6"] = SNAPSHOT_PINS[path.name]
        return pins | {path.name: current} | backups
    if current == FIRST_EARLY[path.name]:
        return pins | {path.name: current}
    if current == SETTLED_PINS[path.name]:
        return pins | {path.name: current, path.name+"-v2": SECOND_EARLY[path.name]}
    return pins if current == pins[path.name] else {}


def early_installed(*, usb=False):
    return bool(early_files(usb=usb))


def radio_files():
    """Verify files on disk, independently of what ran earlier this boot."""
    files = {RADIO / name: sha for name, sha in RADIO_PINS.items()}
    files[RADIO_JOB] = digest(ROOT / "radio" / RADIO_JOB.name)
    script = RADIO / "start-trial.sh"
    if script.is_symlink() or not script.is_file():
        return False
    files[script] = digest(script)
    if files[script] in (NATIVE_SCRIPT, NORMAL_SCRIPT, COMBO_SCRIPT):
        files.update({RADIO / name: sha for name, sha in NATIVE_PINS.items()})
        files.update({RADIO / name: sha for name, sha in early_files(usb=True).items()})
        if files[script] in (NORMAL_SCRIPT, COMBO_SCRIPT):
            normal = early_files() or NORMAL_PINS
            files.update({RADIO / name: sha for name, sha in normal.items()})
    elif files[script] != LEGACY_SCRIPT:
        return False
    direct = [files.get(RADIO / name) == pin for name, pin in DIRECT_PINS.items()]
    if any(direct) and (not all(direct) or files[script] != COMBO_SCRIPT):
        return False
    for path, sha in files.items():
        if any(p.is_symlink() or p.stat().st_uid or p.stat().st_mode & 0o6022
               for p in (path, *path.parents)):
            return False
        if (not path.is_file() or digest(path) != sha or
                (path.name in (*NATIVE_PINS, *EARLY_PINS, *EARLY_USB_PINS, "native-boot-v2", "normal-boot-v2",
                               "native-boot-v3", "normal-boot-v3", "native-boot-v4", "normal-boot-v4",
                               "native-boot-v5", "normal-boot-v5", "native-boot-v6", "normal-boot-v6") and
                 (not os.access(path, os.X_OK) or path.stat().st_nlink != 1))):
            return False
    return True


def radio_job(*, stopped=False):
    return radio_files() and check_job(RADIO_JOB, ["/bin/sh", str(RADIO / "start-trial.sh")],
                                       oneshot=True, stopped=stopped)


def agent(suffix, folder, executable):
    library = Path.home() / "Library"
    path = library / "LaunchAgents" / (PREFIX + suffix + ".plist")
    exe = library / "Application Support/SurfaceOrchard" / folder / executable
    if exe.is_symlink() or exe.stat().st_uid != os.getuid() or not os.access(exe, os.X_OK):
        return False
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", exe],
                   capture_output=True, check=True, timeout=10)
    return check_job(path, [str(exe)], oneshot=False)


LEGACY_RADIO = ("Legacy Ethernet-style Marvell driver loaded, not native Wi-Fi. "
                "The login power setting cannot switch drivers. Shut down, unplug the Kingston, "
                "power on directly on AC and sign in within three minutes with Camera closed. "
                "The USB normal.cfg is a rescue profile.")


def runtime(data, host, active, *, dual=False):
    camera = data.get("front_camera_trial") or {}
    states = ("idle", "streaming", "stream stopped", "stream stopped for power transition")
    if dual:
        camera_label = "Dual color driver, full front field and no IR trial"
        match = (camera.get("scene_build") == DUAL_VIDEO and "infrared_id" not in camera
                 and camera.get("front_field") == "full" and camera.get("rear_capture") in states
                 and not (camera.get("rear_capture") == camera.get("driver_status") == "streaming"))
    else:
        camera_label = "Normal front driver and standard field"
        match = (camera.get("scene_build") == "continuous video trial"
                 and camera.get("front_field") == "standard")
    return {
        "Qualified OS and Intel acceleration": data.get("macos_build") == "24G720"
            and data.get("intel_accelerator_attached") is True,
        camera_label: data.get("legacy_camera_kext_loaded") is False and match
            and camera.get("front_scene") == SCENE_ATTACHED and camera.get("driver_status") in states,
        "Matching viewer and active extension": host == active and active in (DUAL_RELEASES if dual else STREAM_RELEASES),
        "Legacy Marvell driver attached (not Apple Wi-Fi)": data.get("marvell_build") == "normal-count-only"
            and data.get("marvell_controller_attached") is True,
        "Marvell firmware bands and network port published": data.get("marvell_interface_published") is True,
        "Bluetooth USB device visible": data.get("marvell_bluetooth_usb") is True,
    }


def audit(data, host, active, *, dual=False):
    if data.get("marvell_build") == "normal-count-only":
        print(LEGACY_RADIO)
    checks = runtime(data, host, active, dual=dual)
    for name, check in (
        ("Standard-field startup files and last exit", camera_job),
        ("Radio startup files and last exit", radio_job),
        ("Touch login job", lambda: agent("touch", "Touch", "OrchardTouch")),
        ("Orchard menu login job", lambda: agent("wifi-menu", "Menu", "OrchardWiFi")),
    ):
        try:
            checks[name] = check()
        except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
            checks[name] = False
    print(("Dual video" if dual else "Daily") + " startup checks (matching drivers do not identify the boot disk):")
    for name, ok in checks.items():
        print("  " + ("OK" if ok else "CHECK") + ": " + name)
    print("No hardware test: check preview, touch, Wi-Fi traffic and Bluetooth audio separately.")
    return 0 if all(checks.values()) else 1
