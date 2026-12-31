"""Prepare daily.cfg from two recorded color-camera and scan-list profiles. No default changes."""
import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from check_restart import check_picker, route_present, verify_media
from check_startup import radio_job
from orchard_postboot import report
from stage_devices import APP, BASE_PINS, DUAL, ROOT, WIFI_BIN, WIFI_INFO, WLAN
from stage_front_id import Choice, MENU_REVISIONS, WORK_MENUS, Trial, publish_verified
from update_front_scene import signature
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest

DAILY = Trial("daily", DUAL.driver, "Color cameras and manual scan-list radio")
NAMES = ROOT/"private/experiments/wifi-names"
SCAN = "5da5950a1c2caa024d2990ffc84d3a9eaa3a76181bd9bd165a1420cdbf00652c"
VIDEO_TREE = "51e5eb311fb5a919acebcd15e12631340a9b5f9890561778757afbe9ffd11663"
NAMES_TREE = "d1f6cceb09027823e1318bda3d5ce834a110c546ed1a366d57acbc46f1b576e9"
# The 390 unchanged files shared by Host, Wake and Join. Keep this
# independent of each candidate's whole-tree pin, including config.plist.
DAILY_DEVICES = "c6f3a540657294a6e9ba9873ff3342b41d748ef0b50d5b0896f8cb81a8bbded0"


def fingerprint(files):
    return sha256(json.dumps(files, sort_keys=True, separators=(",", ":")).encode()).hexdigest()


def expected(video, names):
    if (len(video) != 385 or fingerprint(video) != VIDEO_TREE or
            any(video.get(k) != pin for k, pin in BASE_PINS.items()) or
            len(names) != 382 or fingerprint(names) != NAMES_TREE or
            names.get(WIFI_BIN) != SCAN or names.get(WIFI_INFO) != video[WIFI_INFO]):
        raise ValueError("Expected the original video and Wi-Fi names inventories")
    return video | {WIFI_BIN: SCAN}


def validate(folder, files):
    if folder.is_symlink() or inventory(folder) != files:
        raise ValueError("Daily profile differs beyond the scan-list executable")
    config = plistlib.loads((folder/"config.plist").read_bytes())
    check_picker(config)
    info = plistlib.loads((folder/WIFI_INFO).read_bytes())
    radio = info["IOKitPersonalities"]["MarvellW8897-PCIe"]
    if (radio.get("MarvellAutoStart") is not False or
            WLAN in config["DeviceProperties"]["Add"] or
            config["Misc"]["Security"]["AllowSetDefault"] is not False):
        raise ValueError("Unexpected firmware activation, native Wi-Fi marker or default policy")
    signature(folder/APP)


def prepare(video, names, target, files):
    if target.is_symlink():
        raise ValueError("Refuse a linked destination")
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            ready = Path(tmp)/"profile"
            shutil.copytree(video, ready, symlinks=True, copy_function=shutil.copyfile)
            if inventory(ready) != files | {WIFI_BIN: BASE_PINS[WIFI_BIN]}:
                raise ValueError("Video source changed while staging")
            shutil.copyfile(names/WIFI_BIN, ready/WIFI_BIN, follow_symlinks=False)
            validate(ready, files)
            if target.exists() or target.is_symlink():
                raise FileExistsError("Destination appeared during staging")
            ready.rename(target)
    validate(target, files)


def direct_profiles():
    """Oldest first. The writer and read-only recommendation use the same pins."""
    import stage_auto as auto
    import stage_plus as plus
    import stage_sync as sync
    import stage_home as home
    import stage_wireless as wireless
    import stage_mesh as mesh
    return {trial.slug: (trial, tree, verify) for trial, tree, verify in (
        (auto.AUTO, auto.TREE, auto.check),
        (plus.PLUS, plus.TREE, plus.check),
        (sync.SYNC, sync.TREE, sync.check),
        (sync.CLOCK, sync.CLOCK_TREE, sync.check_clock),
        (home.HOME, home.TREE, home.check),
        (wireless.WIRELESS, wireless.TREE, wireless.check),
        (wireless.SHARE, wireless.SHARE_TREE, wireless.check_share),
        (wireless.READY, wireless.READY_TREE, wireless.check_ready),
        (wireless.PEER, wireless.PEER_TREE, wireless.check_peer),
        (wireless.RUN, wireless.RUN_TREE, wireless.check_run),
        (wireless.VISIT, wireless.VISIT_TREE, wireless.check_visit),
        (wireless.STEADY, wireless.STEADY_TREE, wireless.check_steady),
        (wireless.RELAY, wireless.RELAY_TREE, wireless.check_relay),
        (mesh.MESH, mesh.TREE, mesh.check),
        (mesh.HCI, mesh.HCI_TREE, mesh.check_hci),
        (mesh.START, mesh.START_TREE, mesh.check_start),
        (mesh.COMBO, mesh.COMBO_TREE, mesh.check_combo),
        (mesh.TWIN, mesh.TWIN_TREE, mesh.check_twin),
        (mesh.PORT, mesh.PORT_TREE, mesh.check_port),
        (mesh.HOST, mesh.HOST_TREE, mesh.check_host),
        (mesh.WAKE, mesh.WAKE_TREE, mesh.check_wake),
        (mesh.JOIN, mesh.JOIN_TREE, mesh.check_join),
        (mesh.FLOW, mesh.FLOW_TREE, mesh.check_flow),
        (mesh.REPLY, mesh.REPLY_TREE, mesh.check_reply),
        (mesh.BURST, mesh.BURST_TREE, mesh.check_burst),
        (mesh.SEND, mesh.SEND_TREE, mesh.check_send),
        (mesh.NEAR, mesh.NEAR_TREE, mesh.check_near),
        (mesh.WAVE, mesh.WAVE_TREE, mesh.check_wave),
        (mesh.CARRY, mesh.CARRY_TREE, mesh.check_carry),
        (mesh.SIGNAL, mesh.SIGNAL_TREE, mesh.check_signal),
        (mesh.RETRY, mesh.RETRY_TREE, mesh.check_retry),
        (mesh.PULSE, mesh.PULSE_TREE, mesh.check_pulse),
        (mesh.RECEIPT, mesh.RECEIPT_TREE, mesh.check_receipt),
    )}


def automatic_chain(profiles):
    """HS06 profiles are additive. Each one must retain its predecessor."""
    names = tuple(profiles)
    first = names.index("mesh")
    return dict(zip(names[first + 1:], names[first:]))


def check_daily_devices(slug, files):
    # Only call for reviewed direct entries, not a rescue or manual menu.
    # Older profiles carry other controller mappings. New entries inherit
    # the working baseline by default, not by adding another opt-in flag.
    if slug in ("auto", "plus", "sync", "clock", "home", "wifi", "share", "ready",
                "peer", "run", "visit", "steady", "relay", "mesh", "hci", "start",
                "combo", "twin", "port"):
        return
    from stage_wireless import GPU_BIN
    stable = {key: value for key, value in files.items() if key not in (WIFI_BIN, GPU_BIN)}
    if (not files.get(WIFI_BIN) or not files.get(GPU_BIN) or len(stable) != 390
            or fingerprint(stable) != DAILY_DEVICES):
        raise ValueError("Daily devices changed: review the automatic station, HS06, camera and input baseline")


def check_fallbacks(usb, profiles, slug, inventory_before, shortcuts):
    """Use the pre-write inventory so a missing fallback stops publication."""
    chain = automatic_chain(profiles)
    while slug in chain:
        slug = chain[slug]
        trial, expected, _ = profiles[slug]
        prefix = slug + "/"
        files = {k[len(prefix):]: v for k, v in inventory_before.items() if k.startswith(prefix)}
        if (shortcuts.get(usb/(slug+".cfg")) != sha256(trial.shortcut).hexdigest() or
                fingerprint(files) != expected):
            raise ValueError("Missing or changed fallback: " + slug)
        check_daily_devices(slug, files)


def add_profile(usb, installed, trial, files, verify):
    # Opt-in, additive only. Never replace a boot entry or set a default.
    part, protected, _, _ = verify_inputs(usb, installed)
    kit, shortcut = usb/"SB2", usb/(trial.slug+".cfg")
    if trial.slug in MENU_REVISIONS:
        if type(trial) is not Choice or MENU_REVISIONS[trial.slug] != trial.revision:
            raise ValueError("The combined entry requires the timed daily menu")
    elif trial.slug == "clean":
        from stage_clean import CLEAN, TREE, verify as verify_clean
        if type(trial) is not Trial or trial != CLEAN or fingerprint(files) != TREE:
            raise ValueError("Expected the reviewed Bluetooth isolation profile")
        verify = verify_clean
    elif entry := direct_profiles().get(trial.slug):
        reviewed, expected, verify = entry
        if type(trial) is not type(reviewed) or trial != reviewed or fingerprint(files) != expected:
            raise ValueError("Expected the reviewed independent policy profile: " + reviewed.slug)
        check_daily_devices(trial.slug, files)
    elif type(trial) is not Trial or (trial.slug, trial.revision) not in (
            ("daily",""), ("station","-5"), ("lab","-2"), ("native","-12"), ("preview","-1"),
            ("compute","-1"), ("pair","-1"), ("fusion","-1"), ("all","-1"), ("work","-1")):
        raise ValueError("Unexpected trial target")
    if trial.slug in WORK_MENUS:
        import stage_audit as audit
        import stage_link as link
        import stage_pace as pace
        import stage_owner as owner
        import stage_dock as dock
        import stage_one as one
        reviewed = {
            "audit": (audit.AUDIT, audit.TREE, audit.check),
            "link": (link.LINK, link.TREE, link.check),
            "pace": (pace.PACE, pace.TREE, pace.check),
            "owner": (owner.OWNER, owner.TREE, owner.check),
            "mirror": (owner.MIRROR, owner.MIRROR_TREE, owner.check_mirror),
            "span": (owner.SPAN, owner.SPAN_TREE, owner.check_span),
            "proof": (owner.PROOF, owner.PROOF_TREE, owner.check_proof),
            "step": (owner.STEP, owner.STEP_TREE, owner.check_step),
            "bridge": (owner.BRIDGE, owner.BRIDGE_TREE, owner.check_bridge),
            "dock": (dock.DOCK, dock.TREE, dock.check),
            "one": (one.ONE, one.TREE, one.check),
        }
        if reviewed.keys() != set(WORK_MENUS):
            raise ValueError("Missing reviewed work menu")
        profile, tree, verify = reviewed[trial.slug]
        if trial != profile or fingerprint(files) != tree:
            raise ValueError("Only the reviewed driver set may use this menu")
        audit.default_entry(usb)
    if trial.slug == "work":
        from stage_work import WORK, TREE
        if type(trial) is not Trial or trial != WORK or fingerprint(files) != TREE:
            raise ValueError("Only the reviewed automatic station and typing profile may use work.cfg")
    if any(p.exists() or p.is_symlink() for p in (shortcut, kit/trial.slug)):
        raise FileExistsError("Entry exists. Use --check-usb instead.")
    verify(trial.profile, files)
    before = inventory(kit)
    shortcuts = {p: digest(p) for p in usb.glob("*.cfg")}
    profiles = direct_profiles()
    if trial.slug in profiles:
        check_fallbacks(usb, profiles, trial.slug, before, shortcuts)
    if report().get("ac_power") is not True or not route_present():
        raise ValueError("Need AC power and the independent en1 connection")
    publish_verified(usb, part, protected, trial, files)
    if (inventory(kit) != before | {trial.slug+"/"+k: v for k, v in files.items()} or
            {p: digest(p) for p in usb.glob("*.cfg")} != shortcuts | {shortcut: sha256(trial.shortcut).hexdigest()}):
        raise ValueError("Unexpected recovery inventory change. Do not boot the entry.")
    if trial.slug in WORK_MENUS:
        audit.default_entry(usb)


def add_reviewed(usb, installed, files):
    add_profile(usb, installed, DAILY, files, validate)


def run(usb, installed, *, publish=False, check=False):
    if (os.getuid() == 0 or (publish and check) or
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"], text=True).strip() != "24G720"):
        raise ValueError("Use a single action on the recorded desktop without sudo")
    parent = DAILY.profile.parent
    if (parent.resolve(strict=True) != parent or parent.stat().st_uid != os.getuid() or
            parent.stat().st_mode & 0o077 or DUAL.profile.is_symlink() or NAMES.resolve(strict=True) != NAMES):
        raise ValueError("Require the original private, user-owned staging tree")
    verify_media(usb, installed, DUAL)
    video, names = inventory(DUAL.profile), inventory(NAMES)
    files = expected(video, names)
    if not radio_job() or inventory(usb/"SB2/orchard/wifi") != names:
        raise ValueError("Unrecognized startup policy or USB scan-list source")
    if not (publish or check):
        prepare(DUAL.profile, NAMES, DAILY.profile, files)
        print("Prepared 385 private files. Only the radio executable differs from video.cfg.")
        print("No USB or internal boot changes, firmware start or reboot.")
        return
    if publish:
        add_reviewed(usb, installed, files)
        verify_media(usb, installed, DUAL)
    if (usb/"daily.cfg").read_bytes() != DAILY.shortcut:
        raise ValueError("Unexpected daily shortcut")
    validate(usb/"SB2/daily", files)
    print("Verified optional daily.cfg. Radio start remains manual. Nothing activated.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("kingston", type=Path)
    p.add_argument("installed_ubuntu", type=Path)
    actions = p.add_mutually_exclusive_group()
    actions.add_argument("--add-reviewed-usb", action="store_true",
                         help="only after private preparation and review, add the optional Kingston entry")
    actions.add_argument("--check-usb", action="store_true", help="verify an existing entry, read-only")
    args = p.parse_args()
    try:
        run(args.kingston.resolve(strict=True), args.installed_ubuntu.resolve(strict=True),
            publish=args.add_reviewed_usb, check=args.check_usb)
    except (ValueError, OSError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
