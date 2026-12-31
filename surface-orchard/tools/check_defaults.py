"""Read installed daily startup inputs, even from a different running profile."""
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess

from apple_preference import boolean
import bluetooth_health
from camera_runtime import PASSIVE_RELEASES, verify_stream_release
from check_native_startup import startup_profile
from check_restart import BOOT_FILES
from check_startup import (COMBO_SCRIPT, EARLY_PENDING, EARLY_USB_PENDING, LEGACY_RADIO, NORMAL_SCRIPT, RADIO,
                           DIRECT_PINS, LOGIN_PINS, SNAPSHOT_PINS, agent, camera_job, early_files, early_installed, radio_job)
from fusion_state import (BIND_PROFILES, DESKTOP_VARIANTS, LINES_PROFILES, PAIRED_PROFILES,
                          station_label, wifi_status)
from native_startup import SCRIPT, trusted
from normal_front import mounted
from orchard_postboot import report
from prepare_live_check import disk
from review_normal_video import LOADERS, checked_source
from stage_daily import automatic_chain, check_daily_devices, direct_profiles, fingerprint
from touch_status import installed as touch
from undo_station import AFTER
from undo_typing import ACTIVE as GUARDED_CONFIG
from update_menu import existing
from usb_gpu_visibility import inventory
from verify_recovery import digest

# Recorded internal readback, not a recipe for building a different Surface.
NORMAL_TREE = "480df8363879836bf4d25741e34123ee52a59223b8dd9779ca5dc92b0bdd67c1"
GUARDED_TREE = "2bbc2335147034d8817c71c27f0d4870b72eba609def2e4ee9f57b554b1c242b"
INACTIVE_TREE = "0a9f93d1dc89bb3e1948b6c0831eda2a0f8a25360e983d6fea2b9b2cca836fab"
MENU = "a8a0dece78fb820be75eabb017eea0f57b27720cc192af1ccb32aa1a828b3dfc"
VISIT_MENU = "6ba89e2c7ce98ad8ac69de2a7e2c0fedf1949c39d77b771403255058cd5cdbdd"
STEADY_MENU = "68dfb488cb8af53d7fef8796d9e6dc9f32db0ff3ccebe4d4b575b67fda4b4e78"
RELAY_MENU = "e8229e53dfbbd17b175e5f7207e7b4caa89bcda042fd085ce9183fe2c2cdfdfa"
MESH_MENU = "139646b95795b2173ecf2b67ce89d70ded01b59f1073a1833d7a0cf23061c837"
START_MENU = "c9372b9c688ff656d9350a579d6e94166ba867e7a5a7737959294d867a2b5d4d"
FLOW_MENU = "3c556927ee13323c359fddfd9f2587102962b882868f1ae668e83d573a3a4380"
REPLY_MENU = "f497842cc603aca45182b95a9bcf165c3a48c757bb937a82c7a1a72ef0d9fca5"
BURST_MENU = "e088b826f0bc1387c669f2280f1cd789fde7e47015e4f305d31fdebc27ae32d2"
SEND_MENU = "24f77f214f3d177b7967f6b02beb28029a6bbaea74a5dbd454b930f8718f5062"
NEAR_MENU = "218c512147f036b72f333dc0eae46aa95553b80cabe07caeab7a811d049f298d"
WAVE_MENU = "2052f7ace516dd50807f31f87e7a5f8a3baceae2407624acdb74a09ca196226b"
CARRY_MENU = "29f00e8b2ba2afdaf451f2dfa8b405f1ab381ad9786f672418112f90e45bfc52"
SIGNAL_MENU = "69b3486a40e4f5011b6d7ff5f0aa07ae94f4743a45b30a38841e5a94e621e929"
RETRY_MENU = "0d15b86351543680c229f89ce3b8d9a81c7e542e7aee6dad76a34c6ccbacbdc8"
PULSE_MENU = "c5d098b8a057a3fcaf9289767a753df74b8e39be8bcce02a33d9b3f3afc6bff2"
RECEIPT_MENU = "b1c4268118ee33d238c8dbb33af5e7545cbcee53fdd2d4eb605c6ee8641e4f66"
JOIN_MENU = "fbab53ac6e9a3e18728fbe4abb6e16833c15acf4ff349a9fe752a3fadbeb4036"
WAKE_MENU = "91c386a89ddbc7191bd375389b4eb63aebc41652c33ffc243483cfc4a7a9fbc7"


def payload_state(files):
    key = len(files), files.get("config.plist"), fingerprint(files)
    if key == (401, AFTER, NORMAL_TREE):
        return "original"
    if key == (407, AFTER, INACTIVE_TREE):
        return "inactive"
    if key == (407, GUARDED_CONFIG, GUARDED_TREE):
        return "guarded"
    raise ValueError("Normal OpenCore tree changed")


def checked_payload(root):
    for name, pin in LOADERS.items():
        checked_source(root/name, pin)
    files = inventory(root/"EFI/OC")
    return files, payload_state(files)


def verify_payload(root):
    files, state = checked_payload(root)
    if state != "original":
        raise ValueError("Expected the original daily reference")
    return {"EFI/OC/"+name for name in files} | set(LOADERS)


def verify_efi(esp):
    """Only an existing read-only internal mount. No recovery USB required."""
    if esp.parent != Path("/Volumes") or esp.resolve(strict=True) != esp or not esp.is_mount():
        raise ValueError("Use the existing read-only EFI mount")
    identity = disk("disk0s1")

    def guard():
        d = mounted(esp, identity, True)
        if (d.get("Content") != "EFI" or d.get("FilesystemType") != "msdos" or
                d.get("BusProtocol") != "PCI-Express" or d.get("DeviceIdentifier") != "disk0s1" or
                not d.get("DiskUUID") or d.get("WritableVolume") is not False or
                not (os.statvfs(esp).f_flag & os.ST_RDONLY)):
            raise ValueError("Need internal disk0s1 already mounted read-only")

    guard()
    _, state = checked_payload(esp)
    guard()
    print("Internal Type Cover selection:", {
        "original": "stock input",
        "inactive": "stock input (typing guard not selected)",
        "guarded": "400 ms guard on Darwin 24.6.0, stock on other kernels",
    }[state])
    return True


def dispatch():
    combo = trusted(RADIO/SCRIPT, COMBO_SCRIPT)
    if not (combo or trusted(RADIO/SCRIPT, NORMAL_SCRIPT)) or not radio_job():
        return False
    if combo:
        print("Shared startup: seed absent Bluetooth controller defaults on this Surface.")
    return True


def hci_staging_dispatch():
    """Only for preparing the independent USB station, never live activation."""
    if dispatch():
        return True
    from station_update import repaired_inputs
    return repaired_inputs()


def menu(*, visit=False, steady=False, relay=False, mesh=False, start=False, wake=False, join=False, flow=False, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
    revisions = (MENU, VISIT_MENU, STEADY_MENU, RELAY_MENU, MESH_MENU, START_MENU, WAKE_MENU, JOIN_MENU, FLOW_MENU, REPLY_MENU, BURST_MENU, SEND_MENU, NEAR_MENU, WAVE_MENU, CARRY_MENU, SIGNAL_MENU, RETRY_MENU, PULSE_MENU, RECEIPT_MENU)
    enabled = (True, visit, steady, relay, mesh, start, wake, join, flow, reply, burst, send, near, wave, carry, signal, retry, pulse, receipt)
    pins = revisions[max(i for i, selected in enumerate(enabled) if selected):]
    return agent("wifi-menu", "Menu", "OrchardWiFi") and sha256(existing()[1]).hexdigest() in pins


def login_power():
    """Read only NativePower.enabled. An absent key is not an explicit opt-out."""
    return boolean("art.lazying.surface-orchard.wifi", "powerOnAppleWiFiAtLogin")


def direct_entries(usb):
    """A partial direct profile must not fall back to an older recommendation."""
    from stage_front_id import PrimaryTrial
    present = []
    profiles = direct_profiles()
    fallback = automatic_chain(profiles)
    for trial, expected, _ in profiles.values():
        shortcut, folder = usb / (trial.slug + ".cfg"), usb / "SB2" / trial.slug
        if os.path.lexists(shortcut) or os.path.lexists(folder):
            extra = isinstance(trial, PrimaryTrial) or trial.slug in fallback
            present.append((trial, 392 if extra else 391, expected))
    slugs = {trial.slug for trial, _, _ in present}
    for name, prior in fallback.items():
        if name in slugs and prior not in slugs:
            raise ValueError(f"{name} requires the {prior} fallback")
    return present


def mesh_variant(direct):
    from camera_runtime import registry
    from surface_bluetooth import selection
    variant = [row for row in direct if row[0].slug == "hci"]
    match = selection(registry("-c", "AppleUSBHostPort", 2))
    if match not in ("selected", "original") or (match == "selected" and not variant):
        raise ValueError("Cannot confirm the Mesh USB variant and matching recovery files")
    return variant


def start_variant(direct):
    from camera_runtime import registry
    from surface_bluetooth import CONFIGURED, LABELS, interfaces, legacy_label, selection
    ports = registry("-c", "AppleUSBHostPort", 3)
    match = selection(ports)
    if match == "selected":
        return []
    variant = [row for row in direct if row[0].slug == "combo"]
    if match in LABELS:
        order = ("combo", "twin", "port", "host")
        required = order[:order.index(match)+1]
        active = [row for row in direct if row[0].slug in required]
        if (tuple(row[0].slug for row in active) != required or
                legacy_label(ports, registry("-c", "IOUSBDevice", 1)) != LABELS[match]):
            raise ValueError("Need both HS06 views and matching profile and fallback files")
        return active
    if match != "composite" or len(variant) != 1 or interfaces(ports) != CONFIGURED:
        raise ValueError("No matching Start/Combo controller and recovery files")
    return variant


def check_usb(usb, *, recommend=True, live=None):
    """Check all menus. A live request reads only Work and the running desktop payload."""
    import stage_fusion as base
    import stage_owner as owner
    import stage_dock as dock
    import stage_one as one
    import stage_work as work
    import stage_clean as clean
    import stage_native as native
    from stage_front_id import Choice, MENU_REVISIONS, WORK_MENUS

    original = base.volume_identity(usb, internal=False)
    if not original[1] or one.ONE.slug not in WORK_MENUS:
        raise ValueError("Missing drive identity or reviewed menu")
    menus = [Choice(slug, "", "", MENU_REVISIONS[slug]) for slug in WORK_MENUS]
    direct = direct_entries(usb)
    if live is not None:
        selected = [row for row in direct if row[0].slug + ".cfg" == live]
        from independent_devices import DESKTOP
        if live not in DESKTOP or len(selected) != 1 or recommend:
            raise ValueError("Need one matching desktop entry for a live check")
        # The driver UUIDs cannot distinguish the optional codeless variant.
        if live == "mesh.cfg":
            selected.extend(mesh_variant(direct))
        elif live == "start.cfg":
            selected.extend(start_variant(direct))
    has_cache_check = os.path.lexists(usb / "gpu")

    def isolation_present():
        pair = [os.path.lexists(p) for p in (usb/"clean.cfg", usb/"SB2"/"clean")]
        if pair[0] != pair[1]:
            raise ValueError("Incomplete Bluetooth isolation profile")
        return pair[0]

    isolation = [clean.CLEAN] if isolation_present() else []

    def check_menus():
        for name, expected in BOOT_FILES.items():
            path = usb/name
            if not base.plain(path) or path.stat().st_dev != original[0] or digest(path) != expected:
                raise ValueError("Changed Kingston boot chain: " + name)
        if direct_entries(usb) != direct:
            raise ValueError("Direct profile list changed")
        if has_cache_check != os.path.lexists(usb / "gpu"):
            raise ValueError("GPU preflight directory changed")
        if has_cache_check:
            from stage_gp106_cache import inspect
            if not any(entry.slug == "clock" for entry, _, _ in direct):
                raise ValueError("Optional GPU preflight needs Clock")
            inspect(usb, original[0])
        if isolation_present() != bool(isolation):
            raise ValueError("Bluetooth isolation profile changed")
        for trial in [work.WORK, native.NATIVE, *isolation, *menus, *(entry[0] for entry in direct)]:
            shortcut = usb / (trial.slug + ".cfg")
            if (not shortcut.is_file() or not base.plain(shortcut) or shortcut.stat().st_dev != original[0]
                    or shortcut.read_bytes() != trial.shortcut):
                raise ValueError("Changed shortcut: " + trial.slug + ".cfg")

    check_menus()
    automatic = {trial.slug for trial, _, _ in direct}
    # Keep old trial bundles off the time-sensitive path. Still hash every file
    # in Work and the active profile, and recheck both menu and volume identity.
    trials = selected if live is not None else [
        (native.NATIVE, 385, native.TREE),
        (owner.PROOF, 391, owner.PROOF_TREE), (owner.STEP, 391, owner.STEP_TREE),
        (owner.BRIDGE, 391, owner.BRIDGE_TREE), (dock.DOCK, 391, dock.TREE),
        (one.ONE, 392, one.TREE), *direct]
    if isolation and live is None:
        trials.append((clean.CLEAN, 388, clean.TREE))
    for entry, count, expected in [(work.WORK, 388, work.TREE), *trials]:
        directory = usb / "SB2" / entry.slug
        if not directory.is_dir() or directory.resolve(strict=True) != directory or directory.stat().st_dev != original[0]:
            raise ValueError("Missing or unexpected USB profile folder: " + entry.slug)
        files = inventory(directory)
        accepted = (expected,one.STATION_TREE) if entry == one.ONE else (expected,)
        if len(files) != count or fingerprint(files) not in accepted:
            raise ValueError("Unconfirmed " + entry.slug + " files")
        if entry.slug in automatic:
            check_daily_devices(entry.slug, files)
    check_menus()
    if base.volume_identity(usb, internal=False) != original:
        raise ValueError("Drive changed during readback")
    if live is not None:
        print(f"  OK: boot chain, menus, Work and {live} payloads. No archive audit.")
        return
    print(f"  OK: {len(menus)} reviewed five-second menus default to Work; Work, Proof, Step, Bridge, Dock and One payloads matched.")
    print("  OK: native.cfg fallback shortcut and 385 driver and boot files matched.")
    if isolation:
        print("  OK: optional clean.cfg and 388 files matched. Not a default or a hardware trial.")
    if direct:
        print("  OK: direct automatic profiles:", ", ".join(t.slug + ".cfg" for t, _, _ in direct))
        if has_cache_check:
            print("  OK: optional GPU cache reader present, not part of default boot.")
        if not recommend:
            return
        # Audit archived payloads without directing the user back to stalled boots.
        stalled = {"peer", "run", "visit", "steady", "join"}
        preferred = next((t for t, _, _ in reversed(direct) if t.slug not in stalled), None)
        if direct[-1][0].slug == "peer":
            print("Peer: macOS progress-bar stall reported. Do not retry that profile.")
        if direct[-1][0].slug in ("run", "visit", "steady"):
            print("Run, Visit and Steady: desktop stalls reported. Do not retry peer startup.")
        if direct[-1][0].slug == "join":
            print("Join: desktop stalls reported. Peer startup disabled; leave the working station on.")
        if preferred and preferred.slug == "wake":
            print("Wake retains Host as fallback. Verify with python3 -B tools/stage_wake.py check")
        elif preferred and preferred.slug == "host":
            print("Host tests the HS06 host match. Verify with python3 -B tools/stage_combo.py check --host")
        elif preferred and preferred.slug == "port":
            print("Port tests legacy transport selection. Verify with python3 -B tools/stage_combo.py check --port")
        elif preferred and preferred.slug == "twin":
            print("Twin tests the legacy USB label. Verify with python3 -B tools/stage_combo.py check --twin")
        elif preferred and preferred.slug == "combo":
            print("Combo is a USB configuration test. Verify with python3 -B tools/stage_combo.py check")
        elif preferred and preferred.slug == "start":
            print("Start is an optional AC trial. Verify with python3 -B tools/stage_start.py check")
        elif preferred and preferred.slug == "hci":
            print("HCI is an optional Mesh variant. Verify with python3 -B tools/stage_mesh.py check --hci")
        elif preferred and preferred.slug == "mesh":
            print('Mesh is an optional trial. Check helpers and recovery: ./orchard check-defaults --usb "$KINGSTON" --mesh')
        elif preferred and preferred.slug == "relay":
            print("Relay files matched. Check the installed helpers and recovery pair before boot:")
            print('  ./orchard check-defaults --usb "$KINGSTON" --relay')
        elif preferred:
            print(f"Kingston GRUB defaults to Ubuntu. Use configfile /{preferred.slug}.cfg with no second hotkey.")
        else:
            print("No recommended automatic trial. Disconnect Kingston for normal macOS.")
    elif recommend:
        print("Kingston GRUB defaults to Ubuntu. In configfile /one.cfg wait five seconds or press A for Work.")
        print("Only T in one.cfg selects manual GTX and radio checks. This is not a hardware test.")


def run_inputs(usb, profile="run.cfg", *, hci_staging=False):
    """Reuse the actual post-login checks that do not require a live trial."""
    import gp106_board_copy as board
    import gp106_capture as capture
    import independent_infrared as ir
    import peer_start as peer

    if profile in LINES_PROFILES:
        import flow_startup
        flow_startup.ready(reply=profile == "reply.cfg", burst=profile == "burst.cfg", send=profile == "send.cfg",
                           near=profile == "near.cfg", wave=profile == "wave.cfg", carry=profile == "carry.cfg", signal=profile == "signal.cfg", retry=profile == "retry.cfg", pulse=profile == "pulse.cfg", receipt=profile == "receipt.cfg")
    elif profile == "join.cfg":
        import join_startup
        join_startup.ready()
    elif profile == "wake.cfg":
        import wake_startup
        wake_startup.ready()
    if hci_staging:
        mounts, pair = peer.verified_media(usb, profile=profile, hci_staging=True)
    else:
        mounts, pair = peer.verified_media(usb, profile=profile)
    root = peer.lease.base.ROOT
    peer.reader(root, profile)
    peer.check_launcher()
    print(f"  OK: {profile} files, recovery pair, desktop peer helper and signed AirDrop launcher.")
    ir.helpers()
    if profile in DESKTOP_VARIANTS:
        ir.local_tools()
        print("  OK: local indicator and consent dialogs. No Terminal answers needed for IR.")
    print("  OK: passive infrared helpers. No light or camera request.")
    if profile in BIND_PROFILES:
        if profile in PAIRED_PROFILES:
            peer.paired_client(profile, "peer-consent")
        if profile in LINES_PROFILES:
            board.reader(root, power=True, lines=True)
        elif profile == "join.cfg":
            board.reader(root, power=True, limits=True)
        else:
            board.reader(root, power=True, settle=profile == "wake.cfg")
        print("  OK: GTX status-only helper, no cache slot, ROM request or automatic GPU action.")
    else:
        capture.check_archive(usb)
        data = capture.verified_slot(usb, pair[0][0])
        state, body = ("blank", b"") if data == capture.ARMED else capture.decode(data)
        if len(body) == board.LENGTH:
            print("  NOTE: complete USB copy present. Use gpu-rom --save instead of a live GTX read.")
        else:
            board.reader(root)
            print(f"  OK: GTX capture helper; USB cache: {state}. No board request.")
    if peer.lease.base.mounted_identity(mounts) != pair:
        raise ValueError("Recovery volumes changed during desktop preflight")


def check(esp=None, *, usb=None, run=False, visit=False, steady=False, relay=False, mesh=False,
          start=False, wake=False, join=False, flow=False, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False, hci_staging=False):
    if hci_staging and (not mesh or usb is None or esp is not None):
        raise ValueError("HCI staging checks only apply to the separate Mesh USB payload")
    desktop = sum((run, visit, steady, relay, mesh, start, wake, join, flow, reply, burst, send, near, wave, carry, signal, retry, pulse, receipt))
    if desktop > 1 or (desktop and usb is None):
        raise ValueError("Verify one desktop profile with its Kingston mount")
    name = next((label for label, active in (("Receipt", receipt), ("Pulse", pulse), ("Retry", retry), ("Signal", signal), ("Carry", carry), ("Wave", wave), ("Near", near), ("Send", send), ("Burst", burst), ("Reply", reply), ("Flow", flow), ("Join", join), ("Wake", wake), ("Start", start), ("Mesh", mesh),
                                             ("Relay", relay),
                                             ("Steady", steady), ("Visit", visit)) if active), "Run")
    if not os.getuid() or not os.geteuid():
        raise ValueError("Check the login jobs as the desktop user, without sudo")
    data = report()
    status = startup_profile(data)
    if status == "normal":
        print("Running: direct-start station marker. Use ./orchard check-normal-boot for live Wi-Fi.")
    elif status == "native":
        print("Running: native USB trial marker, not the direct-start marker.")
    elif data.get("fusion_trial"):
        if data["fusion_trial"] == "auto" and station_label(data) in ("start.cfg", "start.cfg driver"):
            from surface_orchard import start_label
            print("USB profile:", start_label())
        print("Running:", wifi_status(data))
    elif data.get("compute_trial"):
        print("Running: GPU test profile. It does not enable the normal radio and camera pair.")
    elif data.get("marvell_build") == "normal-count-only":
        print("Running:", LEGACY_RADIO)
    else:
        print("Running: direct-start marker not confirmed.")
    checks = {
        "Recorded macOS 24G720": lambda: data.get("macos_build") == "24G720",
        ("Radio files for offline HCI preparation only" if hci_staging else
         "Normal radio dispatch, helper files and job"): hci_staging_dispatch if hci_staging else dispatch,
        "Native Wi-Fi menu for next login": lambda: menu(visit=visit, steady=steady, relay=relay,
                                                         mesh=mesh, start=start, wake=wake, join=join, flow=flow, reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt),
        "Camera startup files and job": camera_job,
        "Matching camera viewer and active extension": lambda: bool(verify_stream_release(PASSIVE_RELEASES)),
        "Surface touch login agent and legacy startup exclusion": touch,
        "System Bluetooth file and current boot read errors": (
            lambda: bool(data.get("boot_session")) and bluetooth_health.check(data["boot_session"])),
    }
    import boot_bluetooth
    if any(os.path.lexists(p) for p, _, _ in boot_bluetooth.files()):
        checks["Host Bluetooth next-boot helper and one-shot job"] = boot_bluetooth.installed
    if esp is not None:
        checks["Internal EFI, five-second picker, native station, Bluetooth support and dual video"] = (
            lambda: verify_efi(esp))
        checks["AC connected for normal radio startup"] = lambda: data.get("ac_power") is True
    passed = True
    for label, probe in checks.items():
        try:
            ok = probe()
        except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
            ok = False
        print(("  OK: " if ok else "  CHECK: ") + label)
        passed = passed and bool(ok)
    try:
        setting = login_power()
        state = "on (default)" if setting is None else "on" if setting else "off by preference"
    except (AttributeError, OSError, ValueError):
        state = "not confirmed"
        setting = False
    print(("  OK: " if setting is not False else "  CHECK: ") +
          "Daily menu: Turn On Wi-Fi at Login is " + state + ".")
    if setting is False:
        print("Check Orchard on a daily boot. No preference changed.")
        passed = False
    if data.get("fusion_trial") == "auto":
        print("Auto: native startup on AC. Color:", data.get("auto_video", "unconfirmed"))
        print("GTX qualification driver loaded:", data.get("auto_gtx_loaded") is True,
              "No GPU command at startup. CUDA not verified.")
    elif data.get("fusion_bridge"):
        print("This manual profile applies the Wi-Fi power preference after attended station startup, not at boot.")
    elif data.get("fusion_trial") or data.get("compute_trial"):
        print("The daily power setting does not start the radio on this test boot.")
    inputs_checked = False
    if usb is not None:
        from check_restart import route_present
        try:
            if data.get("ac_power") is not True or not route_present():
                print("  CHECK: USB automatic startup needs AC and independent en1 as the primary route.")
                passed = False
            if hci_staging:
                run_inputs(usb, "mesh.cfg", hci_staging=True)
            elif desktop and not run:
                run_inputs(usb, name.lower() + ".cfg")
            elif run:
                run_inputs(usb)
            else:
                # Keep the media audit useful without suggesting a trial
                # when the installed system or the independent route failed.
                check_usb(usb, recommend=passed)
            inputs_checked = True
        except (OSError, ValueError, KeyError, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
            print(f"  CHECK: {name} preflight:" if desktop else "  CHECK: Kingston defaults:", exc)
            passed = False
    if esp is None:
        print("EFI not checked. --efi accepts the existing read-only internal mount.")
    if passed:
        if usb is not None:
            if early_installed(usb=True) and not os.path.lexists(RADIO/EARLY_USB_PENDING):
                print("USB Work: early Wi-Fi firmware startup enabled on AC with primary en1 and typing guard.")
            elif early_files(usb=True).get("native-boot") in (
                    LOGIN_PINS["native-boot"], SNAPSHOT_PINS["native-boot"], DIRECT_PINS["native-boot"]):
                print("USB Work: login required in the first hour without sleep, on AC with primary en1.")
            else:
                print("USB Work: sign in within three minutes for login-timed Wi-Fi startup.")
        if early_installed() and not os.path.lexists(RADIO/EARLY_PENDING):
            print("Normal macOS: early Wi-Fi firmware startup enabled on AC. Pre-login connection not tested.")
        elif early_files().get("normal-boot") in (
                LOGIN_PINS["normal-boot"], SNAPSHOT_PINS["normal-boot"], DIRECT_PINS["normal-boot"]):
            print("Normal macOS: login required in the first hour on AC without sleep.")
        else:
            print("For normal macOS, power on directly on AC and sign in within three minutes.")
        if esp is not None and usb is not None:
            print("Plain boot: disconnect Kingston while powered off. No CFG command or separate adapter required.")
    if desktop:
        if passed:
            if receipt:
                print("Receipt tools and startup files verified. No live radio, video or GTX result.")
            elif pulse:
                print("Pulse tools and startup files verified. No live radio, video or GTX result.")
            elif retry:
                print("Retry tools and startup files verified. No live radio, video or GTX result.")
            elif signal:
                print("Signal tools and startup files verified. No live radio, video or GTX result.")
            elif carry:
                print("Carry tools and startup files verified. No live radio, video or GTX result.")
            elif wave:
                print("Wave tools and startup files verified. No live radio, video or GTX result.")
            elif near:
                print("Near tools and startup files verified. No live radio, video or GTX result.")
            elif send:
                print("Send tools and startup files verified. No live radio, video or GTX result.")
            elif burst:
                print("Burst tools and startup files verified. No live radio, video or GTX result.")
            elif reply:
                print("Reply tools and startup files verified. No live radio, video or GTX result.")
            elif flow:
                print("Flow tools and startup files verified. No live radio, video or GTX result.")
            elif join:
                print("Join tools and startup files verified. Peer startup disabled after stalls. No live result.")
            elif wake:
                print("Wake tools and startup files verified. No live radio, video or GTX result.")
            elif start:
                print("Start inputs verified. This is not a live Wi-Fi or Bluetooth result.")
            elif mesh:
                print("Mesh inputs verified. Previous blackout reported; not a boot recommendation.")
            elif relay:
                print("Relay inputs verified: configfile /relay.cfg with no second hotkey. Recheck devices after login.")
            else:
                print(f"{name} archived inputs verified. Desktop stalls reported. Do not retry peer startup.")
        elif inputs_checked:
            print(f"{name} media and trial helpers passed. Current system or route checks failed. "
                  "Stay on this boot; hardware trials are blocked.")
        else:
            print(f"{name} inputs not confirmed. Stay on this boot. Daily startup has no {name} requirement.")
    print("No boot selection, firmware start, camera capture or connection test. GTX, AWDL and IR are not daily features.")
    return 0 if passed else 77
