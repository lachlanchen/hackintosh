"""Check Surface Orchard devices or update the camera app or menu. No boot changes."""
import argparse
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile
from zipfile import BadZipFile

import audio_status
import camera_archive as release
import camera_setup as camera
import graphics_health
import surface_orchard
import update_menu


def panel(restore=False):
    """Check the current panel and optionally refresh it once in the login session."""
    if os.geteuid() == 0:
        raise ValueError("Run the panel check as the logged-in desktop user, without sudo.")
    if restore and graphics_health.report():
        print("No display mode request. Do not repeat the cycle.")
        return 77
    with tempfile.TemporaryDirectory(prefix="orchard-panel-") as folder:
        helper = Path(folder)/"panel-mode"
        source = Path(__file__).resolve().with_name("panel_mode.c")
        subprocess.run(["/usr/bin/xcrun", "clang", "-Wall", "-Wextra", "-Werror", source,
                        "-framework", "CoreGraphics", "-framework", "CoreFoundation", "-o", helper],
                       check=True, timeout=45)
        if subprocess.run([helper], timeout=15).returncode:
            print("No single awake Surface panel in the tested Retina mode. No display change.")
            return 77
        if not restore:
            return 0
        print("Refreshing once. Remote video may blink briefly.", flush=True)
        # The child rechecks the mode before switching and owns restoration.
        # Do not kill it mid-cycle, retry a failure or persist any sleep policy.
        if subprocess.run(["/usr/bin/caffeinate", "-di", helper, "--cycle"]).returncode:
            print("Refresh or restoration not confirmed. Do not repeat the cycle.")
            return 1
        print("Original mode restored in macOS. Check the physical panel.")
        return 0


def main(argv=None):
    p = argparse.ArgumentParser(prog="./orchard", description=__doc__)
    commands = p.add_subparsers(dest="action")
    checks = {"doctor": [], "cameras": ["--check-cameras"], "startup": ["--check-startup"],
              "gpu": ["--check-gpu"], "airdrop": ["--check-airdrop"]}
    call = commands.add_parser("camera-call", allow_abbrev=False,
                               help="check recent Orchard video status and local faults without opening the camera")
    call.add_argument("--minutes", default=3, type=int, metavar="N", help="1 to 60, default 3")
    commands.add_parser("graphics", allow_abbrev=False,
                        help="observe live Intel graphics errors without using the GPU")
    restart = commands.add_parser("after-restart", allow_abbrev=False,
                                  help="read-only check after returning from Disk Utility to the daily boot")
    restart.add_argument("--prepare", action="store_true",
                         help="record only a private boot fingerprint before maintenance; do not restart")
    restart.add_argument("--checkpoint", metavar="NAME",
                         help="use a separate write-once plain boot record; repeat the same name after restart")
    for action in checks:
        cmd = commands.add_parser(action, allow_abbrev=False, help=f"read-only {action} checks")
        if action == "gpu":
            cmd.add_argument("--help-query-gpu", action="store_true", help="show supported registry fields")
            cmd.add_argument("--query-gpu", metavar="FIELDS",
                             help="cached PCI fields only, comma separated; no NVML or GPU commands")
            cmd.add_argument("--format", metavar="csv[,noheader][,nounits]")
    mounts = commands.add_parser("recovery-mounts", allow_abbrev=False,
                                 help="verify the original Surface recovery devices (read-only by default)")
    mode = mounts.add_mutually_exclusive_group()
    mode.add_argument("--remember", action="store_true",
                      help="pin both identities locally after full recovery verification")
    mode.add_argument("--separate", action="store_true",
                      help="foreground only: separate previously pinned Ubuntu mounts, then verify")
    review = commands.add_parser("gpu-review", allow_abbrev=False,
                                 help="compare a saved 576 KiB GP106 window offline, without USB or GPU access")
    review.add_argument("image", type=Path, metavar="PRIVATE_ROM")
    review.add_argument("--cached-power", action="store_true",
                        help="also compare the released controller sample on this boot; no GPU request")
    rom = commands.add_parser("gpu-rom", allow_abbrev=False, help="inspect the optional Peer USB result")
    rom.add_argument("--usb", type=Path, metavar="MOUNT", required=True)
    slot = rom.add_mutually_exclusive_group()
    slot.add_argument("--provision", action="store_true", help="create one blank data slot on the verified Kingston")
    slot.add_argument("--save", action="store_true", help="copy a complete USB result into private/ without flashing")
    slot.add_argument("--board", action="store_true", help="archived capture profile only, not used by Relay")
    status = commands.add_parser("gpu-state", allow_abbrev=False, help="read a cached Relay power-controller result")
    status.add_argument("--observe", action="store_true", help="attended one-time GTX status read, no ROM or execution")
    status.add_argument("--usb", type=Path, metavar="MOUNT", help="verified Kingston for --observe")
    status.add_argument("--local", action="store_true", help="confirm --observe at the desktop instead of typing")
    peer = commands.add_parser("peer-start", allow_abbrev=False,
                               help="check the desktop peer worker without starting it")
    peer.add_argument("--usb", type=Path, metavar="MOUNT", help="verified Kingston for --start")
    peer.add_argument("--start", action="store_true", help="one attended peer startup after Wi-Fi has joined")
    peer.add_argument("--local", action="store_true", help="confirm --start at the desktop instead of typing")
    peer.add_argument("--finder", action="store_true",
                      help="with --start, open Finder AirDrop once after the station offers a peer interface")
    results = commands.add_parser("results", allow_abbrev=False, help="read the last local GPU and station result")
    results.add_argument("--capture-stopped", action="store_true",
                         help="save a stopped paired startup rejection from cached driver properties")
    defaults = commands.add_parser("check-defaults", allow_abbrev=False,
                                   help="verify installed daily services independently of the running profile")
    defaults.add_argument("--usb", type=Path, metavar="MOUNT",
                          help="also check Kingston boot files, menus and automatic profiles")
    profile = defaults.add_mutually_exclusive_group()
    for trial in ("run", "visit", "steady", "relay", "mesh", "wake", "join", "flow", "reply", "burst", "send", "near", "wave", "carry", "signal", "retry", "pulse", "receipt"):
        profile.add_argument("--" + trial, action="store_true",
                             help=f"with --usb, verify {trial.title()} media and local peer, GTX and passive IR tools")
    defaults.add_argument("--efi", type=Path, metavar="MOUNT",
                          help="also check an already mounted, read-only internal EFI")
    base = commands.add_parser("daily-base", allow_abbrev=False,
                               help="verify the private 24G720 normal-boot reference, not the boot disk")
    action = base.add_mutually_exclusive_group()
    action.add_argument("--prepare", action="store_true",
                        help="if missing, reconstruct the reference once from this machine's saved inputs")
    action.add_argument("--rehearse", action="store_true",
                        help="read the verified Kingston kit and test rollback on a disposable private copy")
    action.add_argument("--compare",type=Path,metavar="OC",
                        help="check a proposed OpenCore folder against the recorded automatic startup profiles")
    action.add_argument("--new",metavar="NAME",
                        help="create private internal, work.cfg and native.cfg copies; no installation")
    action.add_argument("--new-guarded",metavar="NAME",
                        help="include the tested USB input build in a private internal candidate; no installation")
    commands.add_parser("audio", help="Bluetooth and audio output counts without peer identifiers")
    infrared = commands.add_parser("infrared", allow_abbrev=False,
                                   help="check independent passive camera access without taking an image")
    still = infrared.add_mutually_exclusive_group()
    still.add_argument("--prepare-still", action="store_true",
                       help="attended indicator, standby and test bars, then local one-still approval")
    still.add_argument("--view-still", action="store_true",
                       help="prepare one still with local approval and open Orchard Camera; no automatic capture")
    still.add_argument("--local-still", action="store_true",
                       help="use on-screen indicator and consent checks; click Still in Orchard Camera")
    continuity = commands.add_parser("continuity", allow_abbrev=False,
                                     help="check local Handoff, Bluetooth and peer Wi-Fi without sharing")
    continuity.add_argument("--events", action="store_true",
                            help="check Bluetooth and peer startup; with --handoff, count recent local clipboard offers instead of peer startup")
    continuity.add_argument("--handoff", action="store_true",
                            help="check local Handoff listeners independently of the AirDrop interface")
    share = commands.add_parser("share-test", allow_abbrev=False,
                                help="manually confirm a generated item on a second Apple device")
    share.add_argument("method", choices=("airdrop", "clipboard"),
                       help="open the native chooser or confirm replacing the clipboard")
    receipt = share.add_mutually_exclusive_group()
    receipt.add_argument("--round-trip", action="store_true",
                         help="AirDrop only: send one test file and check for its exact return in Downloads")
    receipt.add_argument("--return-word", action="store_true",
                         help="clipboard only: confirm copying locally, then paste back one word in a dialog")
    bt = commands.add_parser("bluetooth", allow_abbrev=False, help="inspect Marvell USB and Bluetooth service launches")
    mode=bt.add_mutually_exclusive_group()
    mode.add_argument("--seconds",type=int,default=0,help="optional comparison window, up to 120 seconds")
    mode.add_argument("--controller",action="store_true",help="check the internal USB match and Bluetooth power")
    mode.add_argument("--health", action="store_true", help="verify Apple's Bluetooth service and inspect current boot crash counts")
    display = commands.add_parser("panel", allow_abbrev=False, help="check internal panel recovery modes")
    display.add_argument("--restore", action="store_true", help="briefly refresh a black panel once after wake")
    wifi = commands.add_parser("wifi", help="check native Marvell registration and Apple Wi-Fi without scanning or joining")
    wifi.add_argument("--review-service", action="store_true",
                      help="compare saved fields with Apple's unsaved Wi-Fi service defaults")
    link = commands.add_parser("wifi-link", help="check an existing native Wi-Fi connection without joining")
    link_mode = link.add_mutually_exclusive_group()
    link_mode.add_argument("--https", action="store_true", help="also test Apple HTTPS through the connected Marvell port")
    link_mode.add_argument("--watch", action="store_true", help="watch one Apple menu selection for 60 seconds without sending traffic")
    link.add_argument("--sustain", action="store_true",
                      help="with --https, sample the same station join six times over two minutes")
    scan = commands.add_parser("wifi-scan", allow_abbrev=False,
                               help="count Apple Wi-Fi results without printing network names or joining")
    operation = scan.add_mutually_exclusive_group()
    scan.set_defaults(mode="--scan")
    for option, description in (("--cached", "read the CoreWLAN cache only"),
                                ("--watch", "observe Apple cache notifications for 10 seconds without scanning"),
                                ("--target", "prompt in Terminal for one network name")):
        operation.add_argument(option, dest="mode", action="store_const", const=option, help=description)
    commands.add_parser("battery", help="check published charge, capacity and dual-pack coverage")
    pressure = commands.add_parser("pressure", help="check system file headroom without admin access")
    pressure.add_argument("--seconds", type=int, help="sample 10 times per second for 1 to 30 seconds")
    thermal = commands.add_parser("thermal", help="sample CPU frequency and protection flags (admin, read-only)")
    thermal.add_argument("--seconds", type=int, default=5, choices=range(1,16), metavar="1..15")
    commands.add_parser("typing", help="check the Type Cover layout and driver guard without input capture")
    commands.add_parser("touch", help="check touchscreen client ownership and next-login policy without input capture")
    optics = commands.add_parser("optics", help="estimate camera coverage from qualified local Windows profiles")
    optics.add_argument("windows", type=Path, help="already mounted Windows volume")
    commands.add_parser("install-menu", help="build, test and stage an existing Orchard menu for next login")
    station = commands.add_parser("verify-station", help="verify a locally built native Wi-Fi trial without loading it")
    station.add_argument("bundle", type=Path)
    build = station.add_mutually_exclusive_group()
    build.add_argument("--join", action="store_true", help="verify the exact binding-8 trial")
    build.add_argument("--personal", action="store_true", help="verify the exact binding-9 trial")
    build.add_argument("--channel", action="store_true", help="verify the exact binding-10 trial")
    build.add_argument("--session", action="store_true", help="verify the exact binding-11 trial")
    build.add_argument("--recovery", action="store_true", help="verify the exact binding-12 Wi-Fi trial")
    build.add_argument("--toggle", action="store_true", help="verify the offline binding-13 power candidate")
    build.add_argument("--compact", action="store_true", help="verify the offline binding-14 stack candidate")
    build.add_argument("--buffer", action="store_true", help="verify the offline binding-15 packet candidate")
    build.add_argument("--mapped", action="store_true", help="verify the isolated binding-16 device-mapper candidate")
    build.add_argument("--clock", action="store_true", help="verify the isolated binding-17 station clock candidate")
    commands.add_parser("check-station-boot", help="verify the mounted Kingston station trial without starting it")
    for mode, label in (("native", "native.cfg"), ("normal", "normal station")):
        native = commands.add_parser("check-" + mode + "-boot", allow_abbrev=False,
                                     help=f"inspect {label} startup, radio, Bluetooth and IPv4 without joining")
        traffic = native.add_mutually_exclusive_group()
        traffic.add_argument("--sustain", action="store_true",
                             help="six Wi-Fi-bound Apple HTTPS requests in two minutes, en1 default required")
        if mode == "normal":
            traffic.add_argument("--sustain-direct", action="store_true",
                                 help="same six requests with built-in Wi-Fi already the default; no route changes")
    compute = commands.add_parser("check-compute-boot",allow_abbrev=False,
                                  help="check a fresh compute.cfg or pair.cfg boot without a device request")
    commands.add_parser("check-preview-boot", help="verify the locked preview.cfg still trial without taking a picture")
    commands.add_parser("check-fusion-boot", help="inspect one.cfg or an earlier combined boot without a device test")
    devices = commands.add_parser("devices", allow_abbrev=False, help="One or Dock foreground handoff (read only by default)",
                                  description="Only at the Surface with work saved, Camera closed, lights off, AC, "
                                  "recovery USB and independent adapter attached. Watch for a display failure. "
                                  "Both actions give up remaining GPU and IR checks for this boot.")
    handoff_mode = devices.add_mutually_exclusive_group()
    handoff_mode.add_argument("--skip-gtx", dest="choice", action="store_const", const="skip",
                         help="retire unused GTX, seal unused IR, start station firmware and check camera handoff")
    handoff_mode.add_argument("--finish", dest="choice", action="store_const", const="finish",
                         help="after verified GTX release, seal unused IR and start the remaining station steps")
    handoff = commands.add_parser("handoff", allow_abbrev=False,
                                  help="attended One, Dock, Bridge, Step or Proof: power published Wi-Fi or release color cameras",
                                  description="One request after successful manual station startup. "
                                  "Use wifi only if off. One and Dock can release cameras offline. Never starts firmware.")
    handoff.add_argument("device", choices=("wifi", "cameras"))
    lab = commands.add_parser("check-lab-boot", allow_abbrev=False,
                              help="check the optional station, IR ID and passive GTX trial")
    revision = lab.add_mutually_exclusive_group()
    revision.add_argument("--require-scan", action="store_true",
                          help="check the running scan-capable lab, without scanning or checking the USB")
    revision.add_argument("--require-join", action="store_true",
                          help="check the running binding-8 lab only, without joining or checking the USB")
    revision.add_argument("--require-personal", action="store_true",
                          help="check the running binding-9 lab only, without joining or checking the USB")
    revision.add_argument("--require-channel", action="store_true",
                          help="check the running binding-10 lab only, without joining or checking the USB")
    revision.add_argument("--require-session", action="store_true",
                          help="check the running binding-11 and IR pattern pair without starting either device")
    revision.add_argument("--require-recovery", action="store_true",
                          help="check the running binding-12 Wi-Fi trial without starting it")
    gpu = commands.add_parser("verify-gpu",allow_abbrev=False,
                              help="check a GP106 trial kext without installing or starting it")
    for sub in (compute,gpu):
        mode = sub.add_mutually_exclusive_group()
        mode.add_argument("--capacity",action="store_true",help="require the capacity-v1 driver")
        mode.add_argument("--inventory", action="store_true",
                          help=("require the inventory-v1 and radio mapper pair from login"
                                if sub is compute else "require the inventory-v1 driver"))
        if sub is gpu:
            mode.add_argument("--board", action="store_true",
                              help="validate the separate board-v1 build offline only")
            mode.add_argument("--paths", action="store_true",
                              help="validate the separate domains-v1 build offline only")
            mode.add_argument("--drain", action="store_true",
                              help="validate the separate power-aware domains-v2 build offline only")
            mode.add_argument("--lease", action="store_true",
                              help="validate the direct mapper lifetime build offline only")
            mode.add_argument("--host-survey", action="store_true",
                              help="verify the direct copy page survey build offline only")
            mode.add_argument("--sizing", action="store_true",
                              help="verify the PMU layout and copy page survey build offline only")
            mode.add_argument("--pmu", action="store_true",
                              help="verify the separate PMU size reader offline only")
            mode.add_argument("--audit", action="store_true",
                              help="verify the diagnostic board and PMU reader offline only")
            mode.add_argument("--pace", action="store_true",
                              help="verify the two-pass board timing build offline only")
            mode.add_argument("--owner", action="store_true",
                              help="verify the directory-aware board reader offline only")
            mode.add_argument("--mirror", action="store_true",
                              help="verify the full-window board reader offline only")
            mode.add_argument("--bridge", action="store_true", help="check the GP106 extension review")
            mode.add_argument("--step", action="store_true", help="check the GP106 data-bank reader")
            mode.add_argument("--proof", action="store_true",
                              help="verify the extension evidence reader offline only")
            mode.add_argument("--span", action="store_true",
                              help="verify the shared EFI board reader offline only")
    gpu.add_argument("bundle", type=Path)
    video = commands.add_parser("check-video-boot", help="compare Kingston video.cfg and current drivers")
    video.add_argument("kingston", type=Path)
    video.add_argument("installed_ubuntu", type=Path)
    commands.add_parser("review-normal-video", help="rehearse the dual-camera change in a private temporary copy only")
    commands.add_parser("review-normal-native", help="rehearse the dual camera and native station on temporary copies")
    cover = commands.add_parser("review-typing", allow_abbrev=False,
                                help="compare the pinned Type Cover builds and rehearse on a private copy")
    cover.add_argument("work", type=Path, help="build/typecover directory made with --compare")
    for action, description in (
        ("verify-camera", "verify a notarized camera ZIP without checking local drivers"),
        ("install-camera", "install or update the camera app; use --check to test readiness only"),
    ):
        cmd = commands.add_parser(action, help=description, description=description)
        cmd.add_argument("archive", type=Path, nargs="?",
                         help=f"{release.NAME} (default: build/releases, then Downloads)")
        if action == "install-camera":
            cmd.add_argument("--independent", action="store_true",
                             help="verify the recorded idle independent camera before a build 14 to 15 upgrade")
            cmd.add_argument("--check", action="store_true",
                             help="check the archive, idle driver and installation prerequisites without installing")
    args = p.parse_args(argv)
    if args.action == "after-restart":
        from after_restart import check
        return check(prepare=args.prepare, checkpoint=args.checkpoint)
    if args.action == "graphics":
        return graphics_health.report()
    if args.action == "camera-call":
        if not 1 <= args.minutes <= 60:
            p.error("Use --minutes from 1 to 60")
        from camera_call import report
        return report(args.minutes)
    if args.action == "gpu" and (args.help_query_gpu or args.query_gpu is not None or args.format is not None):
        from check_gpu import PCI_FIELDS, query_pci
        if args.help_query_gpu:
            if args.query_gpu is not None or args.format is not None:
                p.error("Use --help-query-gpu by itself")
            print("Orchard: cached macOS PCI fields only. No NVML or CUDA access.")
            print("\n".join(PCI_FIELDS))
            return 0
        return query_pci(args.query_gpu, args.format)
    if args.action == "results":
        from fusion_results import show
        return show(args.capture_stopped)
    if args.action == "recovery-mounts":
        if args.remember or args.separate:
            from recovery_separate import run
            return run(remember=args.remember)
        from recovery_mounts import check
        return check()
    if args.action == "gpu-review":
        from check_gp106_vbios import review_window
        if args.cached_power:
            from gp106_released import snapshot
            return review_window(args.image, sample=snapshot)
        return review_window(args.image)
    if args.action == "gpu-state":
        if args.observe != (args.usb is not None) or (args.local and not args.observe):
            p.error("Use gpu-state alone or --observe --usb MOUNT [--local]")
        from gp106_board_copy import power_status
        return power_status(args.usb, local=args.local)
    if args.action == "gpu-rom":
        from gp106_capture import run
        return run(args.usb, provision=args.provision, save=args.save, board=args.board)
    if args.action == "peer-start":
        if args.start != (args.usb is not None) or (args.local and not args.start):
            p.error("Use peer-start alone or --start --usb MOUNT [--local]")
        from peer_start import run
        return run(args.usb, start=args.start, finder=args.finder, local=args.local)
    if args.action == "check-defaults":
        from check_defaults import check
        if (args.run or args.visit or args.steady or args.relay or args.mesh or args.wake or args.join or args.flow or args.reply or args.burst or args.send or args.near or args.wave or args.carry or args.signal or args.retry or args.pulse or args.receipt) and args.usb is None:
            p.error("Desktop profile checks need --usb MOUNT")
        if args.receipt:
            return check(args.efi, usb=args.usb, receipt=True)
        if args.pulse:
            return check(args.efi, usb=args.usb, pulse=True)
        if args.retry:
            return check(args.efi, usb=args.usb, retry=True)
        if args.signal:
            return check(args.efi, usb=args.usb, signal=True)
        if args.carry:
            return check(args.efi, usb=args.usb, carry=True)
        if args.wave:
            return check(args.efi, usb=args.usb, wave=True)
        if args.near:
            return check(args.efi, usb=args.usb, near=True)
        if args.send:
            return check(args.efi, usb=args.usb, send=True)
        if args.burst:
            return check(args.efi, usb=args.usb, burst=True)
        if args.reply:
            return check(args.efi, usb=args.usb, reply=True)
        if args.flow:
            return check(args.efi, usb=args.usb, flow=True)
        if args.join:
            return check(args.efi, usb=args.usb, join=True)
        if args.wake:
            return check(args.efi, usb=args.usb, wake=True)
        if args.mesh:
            return check(args.efi, usb=args.usb, mesh=True)
        if args.relay:
            return check(args.efi, usb=args.usb, relay=True)
        if args.steady:
            return check(args.efi, usb=args.usb, steady=True)
        if args.visit:
            return check(args.efi, usb=args.usb, visit=True)
        return check(args.efi, usb=args.usb, run=args.run)
    if args.action == "daily-base":
        if args.new is not None or args.new_guarded is not None:
            from daily_base import working_copy
            if args.new_guarded is not None:
                return working_copy(args.new_guarded, guarded=True)
            return working_copy(args.new)
        if args.compare:
            from daily_features import audit
            return audit(args.compare)
        from daily_base import run
        return run(prepare=args.prepare, rehearse=args.rehearse)
    if args.action == "review-typing":
        from review_typecover import review
        return review(args.work.absolute())
    if args.action == "review-normal-native":
        from review_normal_video import review
        review(with_station=True)
        return 0
    if args.action == "review-normal-video":
        from review_normal_video import review
        review()
        return 0
    if args.action == "verify-station":
        from stage_station import verify_build
        rev = next((n for n, selected in ((17,args.clock), (16,args.mapped), (15,args.buffer),
                                         (14,args.compact), (13,args.toggle), (12,args.recovery), (11,args.session),
                                          (10,args.channel), (9,args.personal), (8,args.join)) if selected), 7)
        verify_build(args.bundle.absolute(), revision=rev)
        return 0
    if args.action == "verify-gpu":
        from gp106_imports import verify
        verify(args.bundle.absolute(), capacity=args.capacity, survey=args.inventory,
               board=args.board, paths=args.paths, drain=args.drain, lease=args.lease,
               host_survey=args.host_survey, sizing=args.sizing, pmu=args.pmu, audit=args.audit, pace=args.pace,
               owner=args.owner,mirror=args.mirror,span=args.span,proof=args.proof,step=args.step,bridge=args.bridge)
        return 0
    if args.action == "check-station-boot":
        from stage_station import check_boot
        return check_boot()
    if args.action in ("check-native-boot", "check-normal-boot"):
        from check_native_startup import check
        direct = getattr(args, "sustain_direct", False)
        return check(sustain=args.sustain or direct, normal=args.action == "check-normal-boot", direct=direct)
    if args.action == "check-compute-boot":
        from check_gpu import check_compute_boot
        return check_compute_boot(capacity=args.capacity,survey=args.inventory)
    if args.action == "check-preview-boot":
        from stage_preview import check_boot
        return check_boot()
    if args.action == "check-fusion-boot":
        from trial_fusion import check
        return check()
    if args.action == "devices":
        from fusion_daily import run
        return run(args.choice)
    if args.action == "handoff":
        from trial_fusion import handoff
        return handoff(args.device)
    if args.action == "check-lab-boot":
        from stage_lab import check_boot
        return check_boot(require_scan=args.require_scan, require_join=args.require_join,
                          require_personal=args.require_personal, require_channel=args.require_channel,
                          require_session=args.require_session, require_recovery=args.require_recovery)
    if args.action == "wifi":
        from check_airdrop import observe
        return observe(station_only=True, review_service=args.review_service)
    if args.action == "wifi-link":
        from check_station import connection, watch_join
        if args.watch and not args.sustain:
            return watch_join()
        return connection(https=args.https, sustain=args.sustain)
    if args.action == "wifi-scan":
        from check_airdrop import corewlan_scan
        return corewlan_scan(args.mode)
    if args.action == "audio":
        audio_status.observe()
        return 0
    if args.action == "infrared":
        from independent_infrared import run
        if args.local_still:
            return run(prepare=True, viewer=True, local=True)
        return run(prepare=args.prepare_still or args.view_still, viewer=args.view_still)
    if args.action == "continuity":
        from check_continuity import observe
        return observe(events=args.events,handoff_only=args.handoff)
    if args.action == "share-test":
        from share_test import run
        return run(args.method, paired=args.round_trip, return_word=args.return_word)
    if args.action == "bluetooth":
        if args.health:
            from bluetooth_health import check
            boot = subprocess.check_output(["/usr/sbin/sysctl", "-n", "kern.bootsessionuuid"], text=True, timeout=5)
            return 0 if check(boot.strip()) else 77
        from check_bluetooth import controller, observe
        return controller() if args.controller else observe(args.seconds)
    if args.action == "panel":
        return panel(args.restore)
    if args.action == "battery":
        from battery_status import check
        return check()
    if args.action == "pressure":
        from check_stall import file_pressure, pressure_window
        return file_pressure() if args.seconds is None else pressure_window(args.seconds)
    if args.action == "thermal":
        from check_stall import observe
        return observe(args.seconds)
    if args.action == "typing":
        from typing_status import check
        return check()
    if args.action == "touch":
        from touch_status import check
        return check()
    if args.action == "optics":
        from camera_calibration import compare
        return compare(args.windows)
    if args.action == "install-menu":
        update_menu.build_and_stage()
        return 0
    if args.action == "check-video-boot":
        return surface_orchard.main(["--check-video-boot", str(args.kingston), str(args.installed_ubuntu)])
    if args.action is None or args.action in checks:
        return surface_orchard.main(checks[args.action or "doctor"])
    local = Path(__file__).resolve().parents[1]/"build"/"releases"/release.NAME
    package = args.archive or (local if local.exists() else Path.home()/"Downloads"/release.NAME)
    preflight = args.action == "install-camera" and args.check
    if args.action == "install-camera" and args.independent:
        camera.install_camera(package, not preflight, preflight=preflight, independent=True)
    else:
        camera.install_camera(package, args.action == "install-camera" and not preflight, preflight=preflight)
    if args.action == "install-camera" and not preflight:
        print("Check published cameras with ./orchard cameras.")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError, BadZipFile, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        raise SystemExit("Surface Orchard: " + str(exc))
