"""Surface Orchard diagnostics and guarded front-camera repair. No automatic mount or reboot."""
import argparse
from pathlib import Path
import platform
import plistlib
import re
import subprocess
import sys
import tempfile

from camera_runtime import PASSIVE_RELEASES
from front_camera_identity import IDENTIFIER
from normal_camera_warmup import DUAL_RELEASES, STREAM_RELEASES
from orchard_postboot import report, COMPUTE_REVISIONS, DUAL_VIDEO, LAB_PREVIEW, SCENE_ATTACHED, VIEWER


def active_extension(lines):
    builds = []
    for line in lines:
        fields = line.split()
        if (len(fields) < 7 or fields[:2] != ["*", "*"] or fields[3] != IDENTIFIER
                or fields[-2:] != ["[activated", "enabled]"]):
            continue
        build = re.fullmatch(r"\([^/]+/([0-9.]+)\)", fields[4])
        if not build:
            return None
        builds.append(build[1])
    return builds[0] if len(builds) == 1 else None


def describe_fusion_camera(data, version, active):
    from fusion_state import camera_status
    print(camera_status(data))
    if version == active and version in PASSIVE_RELEASES:
        print(f"Viewer and active camera extension: build {version}. No stream tested.")
    else:
        print("Matching viewer and active extension not confirmed. Expected build:", " or ".join(PASSIVE_RELEASES))
    if not data.get("station_video") and data.get("fusion_trial") != "auto":
        print("Use ordinary macOS for front and rear video.")


def color_release(data):
    from fusion_state import automatic_profile, profile_name
    if data.get("fusion_trial") == "auto":
        identity = data.get("auto_camera")
        if (data.get("macos_build") == "24G720" and data.get("boot_session") and
                data.get("auto_video") in ("rgb-on-demand", "rgb-ready") and
                type(identity) is int and 0 < identity < 1 << 64 and "fusion_next" not in data):
            return data["boot_session"], automatic_profile(data), identity
        return None
    name = profile_name(data)
    station = data.get("fusion_station")
    if (name in ("dock.cfg","one.cfg") and data.get("macos_build")=="24G720"
            and data.get("fusion_trial")=="manual" and data.get("fusion_next")=="measure-clock"
            and data.get("station_video") is True and data.get("color_ready") is True
            and data.get("boot_session") and type(station) is int and station>0
            and data.get("marvell_interface_published") is True
            and data.get("marvell_controller_attached") is True and "fusion_gpio_fault" not in data):
        return data["boot_session"],name,station
    return None


def check_cameras(data, version, active):
    if "fusion_trial" in data:
        describe_fusion_camera(data, version, active)
        release = color_release(data)
        if version!=active or version not in PASSIVE_RELEASES or not release:
            return 77
        # Only inspect published formats and controls, never request a stream.
        status = formats(version, "sealed")
        if color_release(report())!=release:
            print("Color release changed during format check.")
            return 77
        return status
    camera = data.get("front_camera_trial") or {}
    scene = camera.get("scene_build")
    still = "infrared_preview" in camera
    if (data.get("macos_build") != "24G720" or data.get("legacy_camera_kext_loaded") is not False
            or (still and (data.get("lab_trial")!=LAB_PREVIEW or version not in PASSIVE_RELEASES or scene!=DUAL_VIDEO))
            or (not still and data.get("lab_trial")==LAB_PREVIEW)
            or camera.get("front_scene") != SCENE_ATTACHED or version != active
            or version not in STREAM_RELEASES or (scene == DUAL_VIDEO and version not in DUAL_RELEASES)
            or scene not in ("continuous video trial", "unbinned video trial",
                             "packed video and rear bars trial", DUAL_VIDEO)):
        print("No qualified continuous driver and matching camera extension on this boot.")
        return 77
    return formats(version, "infrared" if still else ("dual" if scene == DUAL_VIDEO else "front"))


def formats(version, mode):
    camera_dir = Path(__file__).resolve().parents[1]/"camera"
    with tempfile.TemporaryDirectory() as tmp:
        program = Path(tmp)/"camera-formats"
        controls = (["-DORCHARD_CONTROL_TEST", camera_dir/"viewer/CameraQuality.swift"]
                    if int(version) >= 6 else [])
        if int(version) >= 7:
            controls.append("-DORCHARD_MIRROR_TEST")
        if int(version) >= 8:
            controls.append("-DORCHARD_FRONT_MIRROR")
        subprocess.run(["/usr/bin/xcrun", "swiftc", "-swift-version", "5", "-parse-as-library",
                        *controls,
                        camera_dir/"viewer/FirstVideoFrame.swift", camera_dir/"tools/PublishedVideo.swift",
                        "-o", program], check=True, timeout=90)
        return subprocess.run([program, mode], timeout=20).returncode


def mesh_label():
    # HCI deliberately shares all executable UUIDs with Mesh. The codeless
    # personality can be identified only once the USB device has appeared.
    from camera_runtime import registry
    from surface_bluetooth import selection
    try:
        if selection(registry("-c", "AppleUSBHostPort", 2)) == "selected":
            return "hci.cfg (Mesh drivers, HS06 rule matched)"
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
        pass
    return "Mesh drivers (mesh.cfg or hci.cfg; HS06 rule not confirmed)"


def start_label():
    from camera_runtime import registry
    from surface_bluetooth import selection
    try:
        match = selection(registry("-c", "AppleUSBHostPort", 2))
        if match == "host":
            return "host.cfg (Start drivers, internal Marvell with USB host alias; verify both views)"
        if match == "port":
            return "port.cfg (Start drivers, HS06 generic USB trial; check legacy compatibility separately)"
        if match == "twin":
            return "twin.cfg (Start drivers, HS06 host rule matched; check legacy label separately)"
        if match == "composite":
            return "combo.cfg (Start drivers, HS06 composite rule matched)"
        if match == "selected":
            return "start.cfg (HS06 rule matched)"
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
        pass
    return "Start drivers (start.cfg, combo.cfg, twin.cfg, port.cfg or host.cfg; HS06 rule not confirmed)"


def describe(data, version, awdl, active=None):
    camera = data.get("front_camera_trial") or {}
    scene = camera.get("scene_build")
    print("macOS build:", data.get("macos_build","unknown"))
    if "fusion_trial" in data:
        from fusion_state import UNKNOWN_PROFILE, station_label, profile_name, wifi_status
        label=station_label(data) if data["fusion_trial"] == "auto" else profile_name(data)
        if data["fusion_trial"] == "auto":
            if label in ("start.cfg", "start.cfg driver"):
                label = start_label()
            print("Automatic boot:", mesh_label() if label == "mesh.cfg" else label)
        else:
            print("Combined boot:",label,data["fusion_trial"])
        print(wifi_status(data))
        describe_fusion_camera(data, version, active)
        if data["fusion_trial"] == "auto":
            print("GTX qualification driver loaded:", data.get("auto_gtx_loaded") is True,
                  "No GPU command at startup.")
        elif label!=UNKNOWN_PROFILE:
            print("Manual GPU inventory, gated video and mapped station. Run ./orchard check-fusion-boot.")
        print("Station port:",data.get("marvell_interface_published"),"Bluetooth USB:",data.get("marvell_bluetooth_usb"))
        print("awdl0 present:",awdl,"No AirDrop or CUDA completion inferred.")
        return
    compute = data.get("compute_trial")
    if compute in ("retired", *COMPUTE_REVISIONS.values()):
        mapper = data.get("radio_map_trial")
        if compute == "inventory-v1" and mapper in ("waiting", "released"):
            print("Paired profile (pair.cfg):", compute)
            print("Marvell host mapping:", mapper, "(not Wi-Fi)")
        elif mapper is not None:
            print("Compute profile:", compute, "Radio mapping unconfirmed. Stop before any request.")
        else:
            print("Compute profile (compute.cfg):", compute)
        print("Marvell Wi-Fi, combo Bluetooth and dual video are omitted for the GPU mapper test.")
        if data.get("compute_camera_clients"):
            print("Camera client open. Stop before any GPU request.")
        elif data.get("legacy_camera_kext_loaded") and data.get("compute_camera_clients") is False:
            print("Legacy camera driver loaded, no open camera client. This is not dual video.")
        print("For automatic Wi-Fi and dual cameras, boot ordinary macOS or native.cfg.")
        if compute == "retired":
            print("Retired GPU driver. Do not issue or repeat a request.")
        elif mapper in (None, "waiting") and data.get("gpu_aperture") == {"state":"waiting-for-local-request", "silicon_verified":False}:
            flag = {"capacity-v1":" --capacity","inventory-v1":" --inventory"}.get(compute,"")
            print(f"Use ./orchard check-compute-boot{flag} before testing. Do not repeat a request.")
        else:
            print("Not waiting for identification. Use ./orchard gpu for read-only results. Do not repeat a request.")
    print("Front camera:", scene or camera.get("front_scene","no scene transport"))
    print("Last capture:",camera.get("driver_status","not reported"))
    if scene == DUAL_VIDEO:
        print("Rear video:",camera.get("rear_capture","unconfirmed"))
        if "infrared_preview" in camera:
            print("Passive IR still:", camera["infrared_preview"], "(separate local approval, no IR stream)")
        elif "infrared_id" in camera:
            print("Infrared sensor:",camera["infrared_id"],"(identity only; no IR stream)")
        if version == active and active in DUAL_RELEASES:
            print("Rear transport: 800 x 600, target 24 fps. Only one camera can stream at a time.")
            print("Nominal rear sampling span: 3200 x 2400 (98.0% per axis); optical edges not measured.")
        else:
            print(f"Rear preview requires matched viewer and active extension build 5 through {DUAL_RELEASES[-1]}.")
    else:
        print("Rear identity:",camera.get("rear_id","no probe on this boot"))
    if "rear_pattern" in camera:
        print("Rear pattern:",camera["rear_pattern"],"(not scene video)")
    print("Viewer on disk:",version or "not installed")
    print("Active camera extension:", active or "not confirmed")
    if active and version and active != version:
        print("App and extension builds differ. Check Camera Extensions before changing boot files.")
    if camera.get("front_scene") != SCENE_ATTACHED and not compute:
        print("No live front camera confirmed. Check docs/CAMERA.md before changing any boot files.")
    elif scene=="original, first complete frame":
        print("Original black-frame candidate. Test the warmup USB profile before normal repair.")
    elif camera.get("driver_status")=="empty raw payload":
        print("Zero RAW data. Stop preview; do not promote this trial.")
    elif scene in ("continuous video trial","unbinned video trial","packed video and rear bars trial",DUAL_VIDEO):
        from camera_framing import WINDOWS, describe_window
        field=camera.get("front_field","unknown")
        print("Sensor window:",field)
        if field in WINDOWS:
            print(f"Requested sensor area: {describe_window(field)}; preview: 640 x 480")
            if camera.get("driver_status") != "streaming":
                print("Selected setting only. A stopped stream does not confirm a frame in this mode.")
        if scene=="continuous video trial" and field in ("wide","full"):
            print("Binned mode failed on the first trial. Stop preview before selecting standard.")
        if active in STREAM_RELEASES and active == version:
            print("Continuous mode available. Target: 24 fps. Check the viewer title for actual rate.")
        else:
            print(f"Continuous mode needs matching active camera extension 4 through {STREAM_RELEASES[-1]}.")
    elif scene=="four-frame video trial":
        print("Sensor window:",camera.get("front_field","unknown"))
        if active=="1":
            print("The original extension cannot request frame groups.")
        elif active == "3" or active in STREAM_RELEASES:
            print("Frame groups available. Target: 8 fps. Check the viewer title for actual rate.")
    elif scene=="warmup, fourth complete frame":
        if active == "3" or active in STREAM_RELEASES:
            print("Single-frame mode. Target: 2 fps. Check the viewer title for actual rate.")
        else:
            print("Warmup active. Confirm a visible picture in Orchard Camera before promotion.")
    print("Marvell driver:",data.get("marvell_build","unknown"))
    if data.get("marvell_build")=="native-attach-blocked":
        print("Radio attach blocked: kernel panic in original USB trial. Do not start this build.")
    elif data.get("native_gate") is not None:
        print("Native Wi-Fi gate:",data["native_gate"])
    print("Marvell firmware and port:", "published (traffic not tested)"
          if data.get("marvell_interface_published") is True else "not confirmed")
    print("Bluetooth controller visible:",bool(data.get("marvell_bluetooth_usb")))
    print("Touch service running:",bool(data.get("touch_agent_running")))
    print("GTX PCI:",data.get("gtx_pci","unknown"),"(not a CUDA test)")
    print("AWDL interface:", "present, transfer not tested" if awdl else "absent")


def main(argv=None):
    p=argparse.ArgumentParser(description=__doc__)
    actions=p.add_mutually_exclusive_group()
    actions.add_argument("--test",action="store_true",help="run camera fixtures without loading a driver")
    actions.add_argument("--check-startup", action="store_true", help="audit normal startup without mounting EFI or testing devices")
    actions.add_argument("--check-cameras", action="store_true", help="check AVFoundation video formats without opening a preview")
    actions.add_argument("--check-restart", type=Path, nargs=2, metavar=("KINGSTON", "INSTALLED_UBUNTU"),
                         help="inspect remote access and camera trial boot evidence; never restart")
    actions.add_argument("--check-video-boot", type=Path, nargs=2, metavar=("KINGSTON", "INSTALLED_UBUNTU"),
                         help="read back the dual camera and normal radio fallback; never restart")
    actions.add_argument("--check-gpu", action="store_true", help="inspect the GP106 memory trial without powering or probing the GPU")
    actions.add_argument("--check-gpu-firmware", type=Path, metavar="GP106_DIR",
                         help="compare the installed GP106 firmware set and memory layout offline")
    actions.add_argument("--check-airdrop", action="store_true", help="check local AirDrop prerequisites without sharing")
    actions.add_argument("--test-wifi-https", action="store_true",
                         help="send one IPv4 HTTPS test to Apple's success page via the Marvell port only")
    actions.add_argument("--check-framing", type=Path, metavar="WINDOWS_VOLUME",
                         help="compare the camera windows to recorded Windows pipeline dimensions")
    actions.add_argument("--set-field", choices=("standard", "wide", "full"),
                         help="change idle camera framing for this boot only (wider fields require a native USB trial)")
    actions.add_argument("--check-stall", type=int, metavar="SECONDS", help="sample CPU frequency and limit flags for 1-15 seconds")
    actions.add_argument("--preview",action="store_true",help="open the signed viewer idle")
    for flag in ("check-front","repair-front","rollback-front","enable-stream","restore-warmup"):
        actions.add_argument("--"+flag, type=Path, nargs=3,metavar=("ESP","KINGSTON","INSTALLED_UBUNTU"))
    args=p.parse_args(argv)
    if platform.system()!="Darwin" or platform.machine()!="x86_64":
        p.error("This project targets Intel macOS on Surface Book 2")
    if args.check_stall is not None:
        from check_stall import observe
        return observe(args.check_stall)
    if args.check_gpu:
        from check_gpu import observe
        return observe()
    if args.check_gpu_firmware:
        from check_gp106_firmware import observe
        return observe(args.check_gpu_firmware)
    if args.check_airdrop:
        from check_airdrop import observe
        return observe()
    if args.test_wifi_https:
        from check_station import verify
        return verify()
    if args.check_framing:
        from camera_framing import compare
        return compare(args.check_framing.resolve(strict=True))
    if args.test:
        script=Path(__file__).resolve().parents[1]/"scripts/build_camera.sh"
        return subprocess.run(["/bin/bash",script,"test"]).returncode
    for paths,action in ((args.check_front,"check"),(args.repair_front,"install"),(args.rollback_front,"rollback"),
                         (args.enable_stream,"stream"),(args.restore_warmup,"restore-warmup")):
        if paths:
            from normal_camera_warmup import run
            run(action,*(item.resolve(strict=True) for item in paths))
            return 0
    data=report()
    if args.set_field:
        from camera_framing import select
        return select(data, args.set_field)
    info=VIEWER/"Contents/Info.plist"
    version=plistlib.loads(info.read_bytes()).get("CFBundleVersion") if info.is_file() else None
    links=subprocess.check_output(["/sbin/ifconfig","-l"],text=True,timeout=10).split()
    try:
        lines=subprocess.check_output(["/usr/bin/systemextensionsctl","list"],text=True,timeout=10).splitlines()
    except (OSError,subprocess.SubprocessError):
        lines=[]
    active = active_extension(lines)
    if args.check_cameras:
        return check_cameras(data, version, active)
    describe(data,version,"awdl0" in links,active)
    if args.check_startup:
        import bluetooth_health
        import touch_status
        if "fusion_trial" in data:
            if data["fusion_trial"] == "auto":
                from check_defaults import check
                from check_airdrop import powered_controller, station_status
                from camera_runtime import registry as query
                from typing_status import check as typing
                inputs = check() == 0
                # The live boot snapshot must also pass, independently of
                # the next-login defaults. Avoid probing a failing daemon.
                healthy = inputs and bool(data.get("boot_session")) and bluetooth_health.check(data["boot_session"])
                station = station_status(data, query("-c", "MarvellW8897Controller", 6))
                bt = bool(powered_controller()) if healthy else None
                video = bool(color_release(data) and version == active and version in PASSIVE_RELEASES)
                print("Bluetooth powered:", bt if healthy else "not checked", "Color driver and extension present:", video)
                guard = typing() == 0
                touch = touch_status.check() == 0
                return 0 if healthy and station and bt and video and guard and touch else 77
            if data["fusion_trial"]=="stopped":
                from check_gpu import stopped_board
                detail=stopped_board(data)
                if detail:
                    print(detail)
                print("Automatic Wi-Fi and Bluetooth startup is disabled on this manual test boot.")
                print("For daily use, shut down, power on normally on AC and sign in promptly with Camera closed.")
                return 77
            print("Not a daily boot. Combined trials wait for attended device checks.")
            return 77
        if data.get("compute_trial") in ("retired", *COMPUTE_REVISIONS.values()):
            print("Daily startup checks do not apply to this boot.")
            return 77
        if data.get("marvell_build") == "native-binding-trial":
            from check_native_startup import profile_label, startup, startup_profile
            profile = startup_profile(data)
            if profile:
                print("Boot profile:", profile_label(profile, plugin=data.get("bluetooth_plugin_loaded")))
            healthy = bool(data.get("boot_session")) and bluetooth_health.check(data["boot_session"])
            touch = touch_status.check() == 0
            if not profile or version not in PASSIVE_RELEASES or active != version or not startup(normal=profile=="normal"):
                print("One or more startup checks failed. See individual results above.")
                return 77
            print(f"{profile.capitalize()} station and camera jobs verified. Use check-{profile}-boot for the link.")
            return 0 if healthy and touch else 77
        from check_startup import audit
        return audit(data, version, active, dual=data["front_camera_trial"].get("scene_build")==DUAL_VIDEO)
    if args.check_video_boot:
        from check_restart import video_profile
        return video_profile(data, version, active, *args.check_video_boot)
    if args.check_restart:
        from check_restart import audit
        return audit(data, version, active, *args.check_restart)
    if args.preview:
        from normal_front import EXT, verify, verify_release
        if data["front_camera_trial"].get("front_scene")!=SCENE_ATTACHED:
            raise ValueError("Front camera driver not attached")
        verify_release(EXT,verify(EXT))
        subprocess.run(["/usr/bin/open",VIEWER],check=True)
    return 0


if __name__=="__main__":
    try:
        sys.exit(main())
    except (ValueError,OSError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        print("Stopped:",exc,file=sys.stderr)
        sys.exit(1)
