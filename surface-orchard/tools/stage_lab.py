"""Rehearse or add a separate, manually selected Surface Book 2 lab profile."""
import argparse
import copy
import fcntl
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from check_restart import check_picker, route_present
from front_frame_on_mount import volumes
from orchard_postboot import GUARDED_REVISIONS, LAB_MARKER, LAB_PASSIVE, PATTERN_REVISIONS, report
from stage_daily import add_profile, fingerprint
from stage_devices import APP, DEVICES, DUAL, KEY, REPLACE, ROOT, WIFI_BIN, WIFI_INFO, WLAN, validate
from stage_experiments import profiles
from stage_front_id import CIO2, Trial
from stage_station import (RADIO_6, RADIO_7, RADIO_8, RADIO_9, RADIO_10, RADIO_11, RADIO_12, SOURCES, STATION,
                           stage as verify_station, verify_build)
from trial_devices import (ATTACH, CHANNEL_ATTACH, GUARD, IMAGE, IR, JOIN_ATTACH, PERSONAL_ATTACH, PINS,
                           IR_PATTERN, RECOVERY_ATTACH, SCAN_ATTACH, SESSION_ATTACH, TOOL, station_snapshot)
from update_camera_app import exchange
from update_front_scene import replace, signature
from usb_gpu_visibility import inventory
from verify_recovery import digest

LAB = Trial("lab", DUAL.driver, "Surface RGB video and manual infrared ID", "-1")
CURRENT = Trial(LAB.slug, LAB.driver, LAB.comment, "-2")
GUARDED = Trial(LAB.slug, LAB.driver, LAB.comment, "-3")
JOIN = Trial(LAB.slug, LAB.driver, LAB.comment, "-4")
PERSONAL = Trial(LAB.slug, LAB.driver, LAB.comment, "-5")
CHANNEL = Trial(LAB.slug, LAB.driver, LAB.comment, "-6")
SESSION = Trial(LAB.slug, LAB.driver, LAB.comment, "-7")
RECOVERY = Trial(LAB.slug, LAB.driver, LAB.comment, "-8")
GUARD_BINARY = "a229c94a9ccee299f4f282bbbf785fd2c50e9cd19d9671585b8fcd66fe93d21f"
PATTERN_BINARY = "3df9be0c8c6bff7439e5aa44793f05d5c1a5a8bb34edfc1e9bfdccb8160b5ab5"
PAIR_MODES = ("prepare-scan", "check-scan", "update-scan", "rollback-scan")
JOIN_MODES = ("prepare-join", "check-join", "update-join", "rollback-join")
PERSONAL_MODES = ("prepare-personal", "check-personal", "update-personal", "rollback-personal")
CHANNEL_MODES = ("prepare-channel", "check-channel", "update-channel", "rollback-channel")
SESSION_MODES = ("prepare-session", "check-session", "update-session", "rollback-session")
RECOVERY_MODES = ("prepare-recovery", "check-recovery", "update-recovery", "rollback-recovery")
MODES = ("prepare", "publish", "update", "check", *PAIR_MODES, *JOIN_MODES,
         *PERSONAL_MODES, *CHANNEL_MODES, *SESSION_MODES, *RECOVERY_MODES)
STATION_TREE = "bae91fe538fb6f3ef75eab89f6a20e3247cf4b02148da3caaa1a2186151302f8"
PASSIVE_TREE = "f5439c27de8cbb575ec6319a0229fd71205c82c301ed3dbae868aba5f633c6be"
PASSIVE = ROOT/"private/experiments/gpu-visibility"
BASE = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
IGPU = "PciRoot(0x0)/Pci(0x2,0x0)"


def configuration(station, passive):
    """Allow only the two historical GPU visibility edits plus a trial tag and comment."""
    check_picker(station)
    cfg = copy.deepcopy(station)
    props = cfg["DeviceProperties"]["Add"]
    radio, camera = cfg["Kernel"]["Add"][-2:]
    controls = [e for e in cfg["ACPI"]["Add"] if e["Path"] == "SSDT-RMDGPU.aml"]
    if (len(controls) != 1 or controls[0]["Enabled"] is not True or
            props[IGPU].get("disable-external-gpu") != b"\1\0\0\0" or
            props.get(WLAN) != {"orchard,native-wifi-trial": b"\1"} or
            props.get(CIO2) != {"orchard,front-scene-trial": b"\1"} or
            any(LAB_MARKER in v or "orchard,native-wifi-ready" in v for v in props.values()) or
            cfg["Misc"]["Boot"]["LauncherOption"] != "Disabled" or
            cfg["Misc"]["Security"]["AllowSetDefault"] is not False or
            radio["BundlePath"] != "MarvellW8897Kext.kext" or camera["BundlePath"] != "OrchardFrontVideo.kext" or
            any(k["Enabled"] is not True or k["Arch"] != "x86_64" or
                k["MinKernel"] != "24.6.0" or k["MaxKernel"] != "24.6.0" for k in (radio, camera)) or
            any("gp106" in k["BundlePath"].casefold() for k in cfg["Kernel"]["Add"]) or
            cfg["Kernel"]["Quirks"]["DisableIoMapper"] is not True):
        raise ValueError("Not the gated station boot with the original GPU settings")
    controls[0]["Enabled"] = False
    del props[IGPU]["disable-external-gpu"]
    props[CIO2][LAB_MARKER] = b"\1"
    camera["Comment"] = LAB.comment

    # Remove only the known station/camera additions. What remains must be the
    # independently recorded passive GPU profile, including all boot arguments.
    projection = copy.deepcopy(cfg)
    del projection["Kernel"]["Add"][-2:]
    for path in (CIO2, WLAN):
        del projection["DeviceProperties"]["Add"][path]
    projection["Misc"]["Boot"]["Timeout"] = 0
    if projection != passive:
        raise ValueError("Does not reduce to the passive GPU profile")
    return cfg


def expected():
    station, passive = inventory(STATION.profile), inventory(PASSIVE)
    if (fingerprint(station) != STATION_TREE or fingerprint(passive) != PASSIVE_TREE or
            any(v != station.get(k) for k, v in passive.items() if k != "config.plist")):
        raise ValueError("Recorded station or passive GPU inventory differs")
    reference = profiles(plistlib.loads(BASE.read_bytes()))["gpu-visibility"]
    if reference != plistlib.loads((PASSIVE/"config.plist").read_bytes()):
        raise ValueError("Private GPU visibility baseline differs")
    # The older devices profile is retired. Borrow its signed camera executable
    # only. Its Marvell executable, config and all other files are excluded.
    ir = DEVICES.profile/KEY
    if DEVICES.profile.is_symlink() or ir.resolve(strict=True) != ir or digest(ir) != REPLACE[KEY]:
        raise ValueError("Expected the identified standby-only infrared build")
    signature(DEVICES.profile/APP)
    cfg = configuration(plistlib.loads((STATION.profile/"config.plist").read_bytes()), reference)
    encoded = plistlib.dumps(cfg, sort_keys=False)
    files = station | {KEY: REPLACE[KEY], "config.plist": sha256(encoded).hexdigest()}
    return encoded, files


def prepare(encoded, files, source, *, camera=None, trial=CURRENT):
    target = trial.profile
    if target.is_symlink() or target.parent.resolve(strict=True) != target.parent:
        raise ValueError("Unexpected private lab location")
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            ready = Path(tmp)/"profile"
            shutil.copytree(STATION.profile, ready, symlinks=True, copy_function=shutil.copyfile)
            if fingerprint(inventory(ready)) != STATION_TREE:
                raise ValueError("Station source changed during staging")
            shutil.copyfile(camera or DEVICES.profile/KEY, ready/KEY, follow_symlinks=False)
            shutil.copyfile(source, ready/WIFI_BIN, follow_symlinks=False)
            (ready/"config.plist").write_bytes(encoded)
            validate(ready, files)
            exchange(ready, target, exclusive=True)
    validate(target, files)


def switch_radio(profile, source, files, target_hash, check_media, *, backup=None):
    """Replace one known binary and verify the complete tree. The old copy stays private."""
    before = files[WIFI_BIN]
    after = files | {WIFI_BIN: target_hash}
    target = profile/WIFI_BIN
    saved = backup if backup is not None else LAB.profile/WIFI_BIN
    check_media()
    validate(profile, files)
    if (saved.is_symlink() or digest(saved) != before or source.is_symlink() or
            digest(source) != target_hash or before == target_hash):
        raise ValueError("Radio candidate or rollback copy differs")
    try:
        replace(profile, source, before, target_hash, check_media, key=WIFI_BIN)
        validate(profile, after)
        check_media()
    except (Exception, KeyboardInterrupt):
        check_media()
        if digest(target) == target_hash:
            replace(profile, saved, target_hash, before, check_media, key=WIFI_BIN)
            validate(profile, files)
        raise


def update_radio(usb, installed, files, bundle):
    from normal_front import mounted
    from usb_gpu_visibility import verify_inputs
    part, protected, _, _ = verify_inputs(usb, installed)
    verify_build(bundle, revision=6)
    profiles = usb/"SB2"
    shortcuts = {p:digest(p) for p in usb.glob("*.cfg")}
    if (usb/"lab.cfg").read_bytes() != LAB.shortcut:
        raise ValueError("Expected the exact lab chainloader")

    def media_check():
        mounted(usb, part, False)
        if (any(digest(p) != h for p,h in protected.items()) or
                {p:digest(p) for p in usb.glob("*.cfg")} != shortcuts):
            raise ValueError("Unexpected recovery medium change")

    if not route_present() or report().get("ac_power") is not True:
        raise ValueError("Keep the en1 fallback and AC connected")
    switch_radio(profiles/LAB.slug, bundle/SOURCES[WIFI_BIN], files, RADIO_6, media_check)


def switch_pair(profile, old, new, before, after, check_media):
    """Per-file FAT renames. A mixed pair is never authorized by trial_devices."""
    keys = (KEY, WIFI_BIN)
    if (before == after or set(before) != set(after) or
            {k for k in before if before[k]!=after[k]} != set(keys)):
        raise ValueError("Only the two recorded candidate executables may change")
    check_media()
    validate(old, before)
    validate(new, after)
    validate(profile, before)
    try:
        for key in keys:
            replace(profile, new/key, before[key], after[key], check_media, key=key)
        validate(profile, after)
        check_media()
    except (Exception, KeyboardInterrupt):
        check_media()
        for key in reversed(keys):
            if digest(profile/key)==after[key]:
                replace(profile, old/key, after[key], before[key], check_media, key=key)
        validate(profile, before)
        raise


def update_pair(usb, installed, files, candidate, rollback, *, trial=GUARDED):
    from normal_front import mounted
    from usb_gpu_visibility import verify_inputs
    part, protected, _, _ = verify_inputs(usb, installed)
    profile = usb/"SB2"/LAB.slug
    shortcuts = {p:digest(p) for p in usb.glob("*.cfg")}
    if (usb/"lab.cfg").read_bytes()!=LAB.shortcut:
        raise ValueError("Unexpected lab shortcut")

    def media_check():
        mounted(usb, part, False)
        if (any(digest(p)!=h for p,h in protected.items()) or
                {p:digest(p) for p in usb.glob("*.cfg")}!=shortcuts):
            raise ValueError("Recovery medium or shortcuts changed")

    if trial in (JOIN,PERSONAL,CHANNEL,RECOVERY):
        camera = PATTERN_BINARY if trial==RECOVERY else GUARD_BINARY
        if trial==RECOVERY:
            old,new = SESSION.profile,RECOVERY.profile
            pins = RADIO_11,RADIO_12
        elif trial==CHANNEL:
            old,new = PERSONAL.profile,CHANNEL.profile
            pins = RADIO_9,RADIO_10
        elif trial==PERSONAL:
            old,new = JOIN.profile,PERSONAL.profile
            pins = RADIO_8,RADIO_9
        else:
            old,new = GUARDED.profile,JOIN.profile
            pins = RADIO_7,RADIO_8
        if rollback:
            old,new,files,candidate = new,old,candidate,files
            pins = pins[::-1]
        if (files[WIFI_BIN], candidate[WIFI_BIN]) != pins:
            raise ValueError("Unexpected lab join transition")
        if candidate != files | {WIFI_BIN:candidate[WIFI_BIN]} or files[KEY]!=camera:
            raise ValueError("Only the radio may change in the guarded lab")
        validate(old,files)
        validate(new,candidate)
        switch_radio(profile,new/WIFI_BIN,files,candidate[WIFI_BIN],media_check,backup=old/WIFI_BIN)
        return
    if trial==SESSION:
        if (files[WIFI_BIN]!=RADIO_9 or files[KEY]!=GUARD_BINARY or
                candidate!=files | {WIFI_BIN:RADIO_11,KEY:PATTERN_BINARY}):
            raise ValueError("Expected the recorded personal to session transition")
        old,new = PERSONAL.profile,SESSION.profile
    elif trial==GUARDED:
        old,new = CURRENT.profile,GUARDED.profile
    else:
        raise ValueError("Unknown lab transition")
    if rollback:
        old,new,files,candidate = new,old,candidate,files
        # Allow recovery after interruption between the two FAT renames.
        media_check()
        observed=inventory(profile)
        if observed==files | {KEY:candidate[KEY]} or observed==files | {WIFI_BIN:candidate[WIFI_BIN]}:
            validate(new,candidate)
            for key in (WIFI_BIN,KEY):
                if observed[key]!=candidate[key]:
                    replace(profile,new/key,observed[key],candidate[key],media_check,key=key)
            validate(profile,candidate)
            media_check()
            return
    switch_pair(profile,old,new,files,candidate,media_check)


def review(mode, bundle=None):
    if os.getuid() == 0 or mode not in MODES:
        raise ValueError("Use the desktop user and select one operation")
    if mode.startswith("prepare") != (bundle is not None):
        raise ValueError("Provide a verified bundle for private preparation only")
    media = volumes()
    if not media:
        raise ValueError("Need the distinct mounted Kingston and installed Ubuntu volumes")
    usb, installed = media
    verify_station((STATION.profile/WIFI_INFO).parents[1], usb, installed, check=True)
    observed = digest(usb/"SB2"/LAB.slug/WIFI_BIN) if mode=="check" else None
    channel = mode in CHANNEL_MODES or observed==RADIO_10
    recovery = mode in RECOVERY_MODES or observed==RADIO_12
    session = recovery or mode in SESSION_MODES or observed==RADIO_11
    personal = channel or session or mode in PERSONAL_MODES or observed==RADIO_9
    join = personal or mode in JOIN_MODES or observed==RADIO_8
    pair = join or mode in PAIR_MODES or observed==RADIO_7
    helpers = (JOIN_ATTACH,SCAN_ATTACH,GUARD) if join else (SCAN_ATTACH,GUARD) if pair else (ATTACH,IR)
    if personal:
        helpers = (PERSONAL_ATTACH,*helpers)
    if channel:
        helpers = (CHANNEL_ATTACH,*helpers)
    if session:
        helpers = (SESSION_ATTACH,IR_PATTERN,*helpers)
    if recovery:
        helpers = (RECOVERY_ATTACH,*helpers)
    for path in (*helpers, IMAGE, TOOL):
        mode_bits = os.R_OK if path == IMAGE else os.R_OK | os.X_OK
        if (path.resolve(strict=True) != path or not path.is_file() or
                not os.access(path, mode_bits) or digest(path) != PINS[path]):
            raise ValueError("Unknown helper or firmware")
    encoded, original = expected()
    files = original | {WIFI_BIN: RADIO_6}
    if mode == "prepare":
        verify_build(bundle, revision=6)
        prepare(encoded, files, bundle/SOURCES[WIFI_BIN])
        print("385 files verified privately. No changes to the USB or boot settings.")
        return 0
    validate(CURRENT.profile, files)
    candidate = files | {KEY:GUARD_BINARY, WIFI_BIN:RADIO_7}
    if pair:
        if mode=="prepare-scan":
            verify_build(bundle)
            camera = GUARD.parent/"OrchardFrontVideo.kext"
            exe = camera/"Contents/MacOS/OrchardFrontVideo"
            if exe.resolve(strict=True)!=exe or digest(exe)!=GUARD_BINARY:
                raise ValueError("Need the exact guarded camera")
            signature(camera)
            prepare(encoded,candidate,bundle/SOURCES[WIFI_BIN],camera=exe,trial=GUARDED)
            print("385 private files verified: guarded IR and binding-7. No USB changes.")
            return 0
        validate(GUARDED.profile,candidate)
        verify_build((GUARDED.profile/WIFI_INFO).parents[1])
    if join:
        joined = candidate | {WIFI_BIN:RADIO_8}
        if mode=="prepare-join":
            verify_build(bundle,revision=8)
            prepare(encoded,joined,bundle/SOURCES[WIFI_BIN],camera=GUARDED.profile/KEY,trial=JOIN)
            print("385 private files verified: only the lab radio differs. No USB changes.")
            return 0
        validate(JOIN.profile,joined)
        verify_build((JOIN.profile/WIFI_INFO).parents[1],revision=8)
    if personal:
        mixed = joined | {WIFI_BIN:RADIO_9}
        if mode=="prepare-personal":
            verify_build(bundle,revision=9)
            prepare(encoded,mixed,bundle/SOURCES[WIFI_BIN],camera=GUARDED.profile/KEY,trial=PERSONAL)
            print("385 private files verified: only the lab radio differs. No USB changes.")
            return 0
        validate(PERSONAL.profile,mixed)
        verify_build((PERSONAL.profile/WIFI_INFO).parents[1],revision=9)
    if channel:
        fixed = mixed | {WIFI_BIN:RADIO_10}
        if mode=="prepare-channel":
            verify_build(bundle,revision=10)
            prepare(encoded,fixed,bundle/SOURCES[WIFI_BIN],camera=GUARDED.profile/KEY,trial=CHANNEL)
            print("385 private files verified: only the lab radio differs. No USB changes.")
            return 0
        validate(CHANNEL.profile,fixed)
        verify_build((CHANNEL.profile/WIFI_INFO).parents[1],revision=10)
    if session:
        paired = mixed | {KEY:PATTERN_BINARY,WIFI_BIN:RADIO_11}
        if mode=="prepare-session":
            verify_build(bundle,revision=11)
            camera = IR_PATTERN.parent/"OrchardFrontVideo.kext"
            exe = camera/"Contents/MacOS/OrchardFrontVideo"
            if exe.resolve(strict=True)!=exe or digest(exe)!=PATTERN_BINARY:
                raise ValueError("Need the exact guarded pattern build")
            signature(camera)
            prepare(encoded,paired,bundle/SOURCES[WIFI_BIN],camera=exe,trial=SESSION)
            print("385 private files verified: binding-11 and guarded pattern. No USB changes.")
            return 0
        validate(SESSION.profile,paired)
        verify_build((SESSION.profile/WIFI_INFO).parents[1],revision=11)
    if recovery:
        backed_off = paired | {WIFI_BIN:RADIO_12}
        if mode=="prepare-recovery":
            verify_build(bundle,revision=12)
            prepare(encoded,backed_off,bundle/SOURCES[WIFI_BIN],camera=SESSION.profile/KEY,trial=RECOVERY)
            print("385 private files verified. Only the radio changes from binding-11. USB unchanged.")
            return 0
        validate(RECOVERY.profile,backed_off)
        verify_build((RECOVERY.profile/WIFI_INFO).parents[1],revision=12)
    data = report()
    if (data["macos_build"] != "24G720" or data["ac_power"] is not True or
            data["intel_accelerator_attached"] is not True or not route_present() or volumes() != media):
        raise ValueError("Require stable mounts, recorded macOS, AC, Intel display and independent en1")
    if mode == "update":
        validate(LAB.profile, original)
        update_radio(usb, installed, original, (CURRENT.profile/WIFI_INFO).parents[1])
    if mode == "publish":
        add_profile(usb, installed, CURRENT, files, validate)
    if mode in ("update-scan","rollback-scan"):
        update_pair(usb,installed,files,candidate,mode=="rollback-scan")
    if mode in ("update-join","rollback-join"):
        update_pair(usb,installed,candidate,joined,mode=="rollback-join",trial=JOIN)
    if mode in ("update-personal","rollback-personal"):
        update_pair(usb,installed,joined,mixed,mode=="rollback-personal",trial=PERSONAL)
    if mode in ("update-channel","rollback-channel"):
        update_pair(usb,installed,mixed,fixed,mode=="rollback-channel",trial=CHANNEL)
    if mode in ("update-session","rollback-session"):
        update_pair(usb,installed,mixed,paired,mode=="rollback-session",trial=SESSION)
    if mode in ("update-recovery","rollback-recovery"):
        update_pair(usb,installed,paired,backed_off,mode=="rollback-recovery",trial=RECOVERY)
    if mode=="publish" or mode.startswith(("update","rollback")):
        verify_station((STATION.profile/WIFI_INFO).parents[1], usb, installed, check=True)
    entry = usb/(LAB.slug+".cfg")
    if volumes() != media or entry.is_symlink() or entry.read_bytes() != LAB.shortcut:
        raise ValueError("Unexpected mount or lab shortcut. Do not boot this entry.")
    if recovery and mode!="rollback-recovery":
        validate(usb/"SB2"/LAB.slug, backed_off)
        print("Verified optional lab.cfg: binding-12, guarded IR pattern and passive GTX.")
    elif session and mode!="rollback-session":
        validate(usb/"SB2"/LAB.slug, paired)
        print("Verified optional lab.cfg: binding-11, guarded IR pattern and passive GTX.")
    elif channel and mode!="rollback-channel":
        validate(usb/"SB2"/LAB.slug, fixed)
        print("Verified optional lab.cfg: binding-10 channel trial, guarded camera and passive GTX.")
    elif personal and mode!="rollback-personal":
        validate(usb/"SB2"/LAB.slug, mixed)
        print("Verified optional lab.cfg: binding-9 WPA2 trial, guarded camera and passive GTX.")
    elif join and mode!="rollback-join":
        validate(usb/"SB2"/LAB.slug, joined)
        print("Verified optional lab.cfg: binding-8, guarded camera and passive GTX. Mixed WPA2 blocked.")
    elif pair and mode!="rollback-scan":
        validate(usb/"SB2"/LAB.slug, candidate)
        print("Verified optional lab.cfg: binding-7, color cameras, white-light guard and passive GTX.")
    else:
        validate(usb/"SB2"/LAB.slug, files)
        print("Verified optional lab.cfg: binding-6, color cameras, IR standby ID and GTX visibility.")
    print("No automatic radio start, GPU probe, IR stream, AirDrop or CUDA. No default change.")
    return 0


def check_boot(*, require_scan=False, require_join=False, require_personal=False, require_channel=False,
               require_session=False, require_recovery=False):
    """Observe the current lab or check the optional media. Never start a device."""
    if os.getuid() == 0:
        raise ValueError("Run as the desktop user")
    current = report()
    if current["macos_build"] != "24G720":
        raise ValueError("The lab is qualified for build 24G720 only")
    revision = current.get("native_revision")
    specific = require_scan or require_join or require_personal or require_channel or require_session or require_recovery
    if specific and current.get("lab_trial") is None:
        print("The running system has no lab marker. A prepared USB is not a running scan driver.")
        return 77
    if current["marvell_build"] == "native-width-blocked":
        print("Loaded binding-5: version request failed. Do not start this radio again.")
    elif current.get("lab_trial") is not None:
        print("Current lab:", current["lab_trial"], "GTX PCI:", current["gtx_pci"])
        print("IR identity:", current["front_camera_trial"].get("infrared_id", "unavailable"))
        print("Marvell gate:", current["native_gate"] or "not verified")
        known = revision=="binding-6" or revision in GUARDED_REVISIONS
        print("Running Wi-Fi driver:", revision if known else "unverified")
        if (current["lab_trial"] != LAB_PASSIVE or current["marvell_build"] != "native-binding-trial" or
                not known or current["native_gate"] not in ("waiting", "matching") or
                (revision in GUARDED_REVISIONS) != ("infrared_light" in current["front_camera_trial"]) or
                (revision in PATTERN_REVISIONS) != ("infrared_pattern" in current["front_camera_trial"]) or
                current["intel_accelerator_attached"] is not True or current["ac_power"] is not True or
                not route_present()):
            print("Trial prerequisites not confirmed. Do not start devices.")
            return 77
        station_snapshot(current)
        if require_recovery and revision!="binding-12":
            print("Binding-12 is not running. No USB check or device request.")
            return 77
        if require_session and revision!="binding-11":
            print("The binding-11 and guarded pattern pair is not loaded. This does not check the USB.")
            return 77
        if require_channel and revision!="binding-10":
            print("The binding-10 channel trial is not loaded. This does not check the USB.")
            return 77
        if require_personal and revision!="binding-9":
            print("The binding-9 WPA2 trial is not loaded. This does not check the USB.")
            return 77
        if require_join and revision!="binding-8":
            print("The binding-8 join trial is not loaded. This does not check the USB.")
            return 77
        if revision == "binding-6":
            print("Older lab: the binding-7 scan changes are not loaded. Check the USB before switching boots.")
            if require_scan:
                return 77
        elif revision=="binding-12":
            print("Binding-12 loaded: targeted confirmation, backoff and association feedback.")
            print("IR pattern:",current["front_camera_trial"]["infrared_pattern"])
        elif revision=="binding-11":
            print("Binding-11 loaded. IR pattern:", current["front_camera_trial"]["infrared_pattern"])
            print("Channel, session and RX timer changes present. No traffic test.")
        elif revision=="binding-10":
            print("Binding-10 scan driver loaded, including firmware channel handling. No traffic test.")
        elif revision=="binding-9":
            print("Binding-9 scan driver loaded, including mixed WPA2 selection. No traffic test.")
        elif revision=="binding-8":
            print("Binding-8 scan driver loaded, including join preflight. No association confirmed.")
        else:
            print("Binding-7 scan driver loaded. No restart needed for the network-list test.")
        print("No scan, join, IR video or CUDA test performed.")
        return 0
    if specific:
        print("The current radio cannot run the network-list test. No media check or hardware request.")
        return 77
    if current["marvell_build"] == "native-binding-trial":
        print("Already on a station build without the lab marker. Finish Wi-Fi checks before changing boots.")
        return 77
    if current["marvell_build"] == "native-attach-blocked":
        print("The current radio is retired. Do not attach it.")
    review("check")
    print("Attended trial only. Save work. Keep AC and the separate USB network adapter connected.")
    print("Kingston GRUB > c > configfile /lab.cfg > macOS. Five-second picker after GRUB.")
    print("After login: ./orchard check-lab-boot. No automatic firmware start or hardware test.")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=MODES)
    parser.add_argument("bundle", nargs="?", type=Path)
    try:
        args = parser.parse_args()
        with Path(__file__).open("rb") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            raise SystemExit(review(args.mode, args.bundle.absolute() if args.bundle else None))
    except (ValueError, OSError, subprocess.SubprocessError, plistlib.InvalidFileException) as error:
        raise SystemExit("Stopped: " + str(error))
