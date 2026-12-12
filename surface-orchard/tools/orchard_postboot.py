"""Observe trials without hardware commands; optionally open the idle viewer once after reboot."""
import argparse
import datetime
import json
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile
import time
from uuid import UUID

ROOT = Path(__file__).resolve().parents[1]
LABEL = "art.lazying.surface-orchard.trial-observer"
SCAN_UUID = "858EAD68-CA1F-37AD-880B-770E1636FDD7"
NATIVE_UUID = "98A29D6C-5DE2-3413-82A5-40EC6997B469"
THREADED_UUID = "8E5EFA30-35A7-308F-9521-6984E761F71B"
BINDING_UUID = "770A797A-50BD-3CF3-9695-878C52CFCCDD"
NORMAL_UUID = "8C830D72-379C-3812-9B3A-9B0B2D24F733"
VIEWER = Path("/Applications/Orchard Camera.app")
SCENE_ATTACHED = "attached; capture not tested"
DUAL_VIDEO = "front and rear video trial"
DUAL_UUID = "7D4645E7-A8F8-3ED7-A649-345469FB6241"
DEVICES_CAMERA_UUID = "E28089BE-288E-3DF9-99D1-8B9575D7BDBF"
sys.path.insert(0, str(ROOT / "gpu"))


def run(*args):
    return subprocess.run(args, capture_output=True, timeout=18, check=True).stdout


def registry(kind, name, depth=None):
    args = ["/usr/sbin/ioreg", "-a", "-l", "-r", "-p", "IOService", kind, name]
    if depth:
        args.extend(["-d", str(depth)])
    data = run(*args)
    return plistlib.loads(data) if data.strip() else []


def gpu_state(nodes):
    if len(nodes) != 1:
        return "not uniquely attached"
    state = nodes[0].get("OrchardIdentityState", "unknown")
    boot0 = nodes[0].get("OrchardBoot0")
    if state == "GP106-identified" and not (type(boot0) is int and (boot0 >> 20 & 511) == 0x136):
        return "unconfirmed BOOT0"
    return state


def aperture_devices(roots, bdf):
    if bdf != b"0000:02:00.0":
        return []
    devices = []
    todo = list(roots)
    while todo:
        node = todo.pop()
        below = node.get("IORegistryEntryChildren", [])
        todo.extend(below)
        if (node.get("IOObjectClass") == "IOPCIDevice" and node.get("pcidebug") == "2:0:0"
                and node.get("orchard,gp106-aperture-trial") == b"\1" and
                all(node.get(k) == v.to_bytes(4,"little") for k,v in (
                    ("vendor-id",0x10de), ("device-id",0x1c20), ("subsystem-vendor-id",0x1414), ("subsystem-id",0x24)))):
            devices.append(node)
    return devices


def aperture_state(roots, bdf):
    out = {"state":"not attached", "silicon_verified":False}
    devices = aperture_devices(roots, bdf)
    if len(devices) > 1:
        return out | {"state":"ambiguous attachment"}
    children = [c for dev in devices for c in dev.get("IORegistryEntryChildren", [])
                if c.get("IOObjectClass") == "OrchardGP106Aperture"]
    if len(children) != 1:
        return out if not children else out | {"state":"ambiguous attachment"}
    node, = children
    state = node.get("OrchardApertureState")
    if state not in ("GP106-identified","pci-config-unavailable","power-capability-unavailable","not-in-D0",
                     "not-quiescent","provider-busy","state-changed-on-open","BAR0-not-confirmed",
                     "state-changed-before-read","decode-already-acquired-elsewhere","decode-not-confirmed",
                     "unexpected-hardware-id","restore-not-confirmed"):
        return out | {"state":"unrecognized probe result"}
    def integer(key, maximum):
        val = node.get(key)
        return val if type(val) is int and 0 <= val <= maximum else None
    cmd = integer("OrchardPCICommand", 0xfffe)
    power = integer("OrchardPCIDState", 3)
    boot = integer("OrchardBoot0", 0xfffffffe)
    changed, restored = (node.get(k) for k in ("OrchardDecodeEnableIssued","OrchardDecodeRestored"))
    valid = (state == "GP106-identified" and power == 0 and cmd is not None and boot is not None and
             (boot >> 20 & 511) == 0x136 and
             ((changed is True and restored is True and cmd in (0,0x400)) or
              (changed is False and restored is False and bool(cmd & 2))))
    return {"state":state if state != "GP106-identified" or valid else "inconsistent probe evidence",
            "pci_command":cmd,"pci_d_state":power,"boot0":f"0x{boot:08x}" if boot is not None else None,
            "decode_enable_issued":changed if type(changed) is bool else None,
            "decode_restored":restored if type(restored) is bool else None,"silicon_verified":valid}


def camera_trial():
    result = {}
    for name, key in (("OrchardFrontID", "sensor_id"), ("OrchardFrontFrame", "test_frame")):
        nodes = registry("-c", name, 1)
        if not nodes:
            continue
        if len(nodes) != 1 or nodes[0].get("CFBundleIdentifier") != "art.lazying.driver." + name:
            result[key] = "attachment not confirmed"
            continue
        state = nodes[0].get("ProbeResult")
        result[key] = state if isinstance(state, str) and 0 < len(state) <= 96 else "no driver result"
    return result


def frame_build(loaded):
    ids = re.findall(r"\bart\.lazying\.driver\.OrchardFrontFrame\s+\([^)]*\)\s+([\da-fA-F-]{36})\b",loaded)
    if len(ids) != 1: return "unknown or ambiguous test-pattern build"
    return {"A04018C9-C20F-337D-80CC-E8EFC03A7F55":"front-frame.cfg",
            "EFCC9F2E-005A-3B75-8601-D2AA4EE22126":"front-burst.cfg / batch.cfg (same camera binary)"
            }.get(ids[0].upper(),"unknown test-pattern build")


def front_scene(nodes, loaded):
    if not nodes and not loaded:
        return None
    if len(nodes) != 1 or not loaded:
        return "driver or trial marker missing or ambiguous"
    pci, = nodes
    if (pci.get("IOObjectClass") != "IOPCIDevice" or pci.get("pcidebug") != "0:20:3" or
            pci.get("orchard,front-scene-trial") != b"\1" or
            any(pci.get(k) != v.to_bytes(4,"little") for k,v in (("vendor-id",0x8086),("device-id",0x9d32)))):
        return "unconfirmed CIO2 identity"
    children = [c for c in pci.get("IORegistryEntryChildren",[]) if c.get("IOObjectClass") == "OrchardFrontVideo"]
    if (len(children) != 1 or children[0].get("CFBundleIdentifier") != "art.lazying.driver.OrchardFrontVideo"
            or type(children[0].get("FrontSceneABI")) is not int or children[0]["FrontSceneABI"] != 1):
        return "scene service not confirmed"
    return SCENE_ATTACHED


def scene_build(nodes, loaded):
    """After front_scene verifies the binding, distinguish approved USB builds."""
    driver = next(c for c in nodes[0]["IORegistryEntryChildren"]
                  if c.get("IOObjectClass") == "OrchardFrontVideo")
    ids = re.findall(r"\bart\.lazying\.driver\.OrchardFrontVideo\s+\([^)]*\)\s+([\da-fA-F-]{36})\b", loaded)
    if len(ids) == 1:
        uuid = ids[0].upper()
        # Do not classify a partial scene interface as a known calibration build.
        if uuid in (DUAL_UUID, DEVICES_CAMERA_UUID) or any(k in driver for k in
                ("RearSceneABI", "RearContinuousRate", "RearCaptureStatus", "InfraredIDStatus")):
            numbers = {"RearSceneABI":1, "RearContinuousRate":24, "FrontContinuousRate":24,
                       "FrontSceneWarmup":3, "FrontBurstCount":4}
            ir = driver.get("InfraredIDStatus")
            verified = ((uuid == DUAL_UUID and "InfraredIDStatus" not in driver) or
                        (uuid == DEVICES_CAMERA_UUID and isinstance(ir, str) and 0 < len(ir) <= 96))
            if (verified and all(type(driver.get(k)) is int and driver[k] == n for k,n in numbers.items())
                    and driver.get("FrontPackedField") is True and driver.get("FrontNativeField") is True
                    and "RearPatternStatus" not in driver and "RearIDStatus" not in driver
                    and driver.get("FrontField") in ("full", "wide", "standard")
                    and all(isinstance(driver.get(k),str) and 0 < len(driver[k]) <= 96
                            for k in ("FrontCaptureStatus", "RearCaptureStatus"))):
                return {"scene_build":DUAL_VIDEO, "driver_status":driver["FrontCaptureStatus"],
                        "rear_capture":driver["RearCaptureStatus"], "front_field":driver["FrontField"],
                        **({"infrared_id":ir} if ir else {})}
            return {"scene_build":"unknown or inconsistent"}
        if uuid == "73AB5213-A3DB-3931-8F28-66DDE59188FB" and "FrontSceneWarmup" not in driver:
            return {"scene_build":"original, first complete frame"}
        def status(key):
            value = driver.get(key)
            return value if isinstance(value,str) and 0 < len(value) <= 96 else "unavailable"
        if driver.get("FrontSceneWarmup") == 3:
            info = {"scene_build":"warmup, fourth complete frame", "driver_status":status("FrontCaptureStatus")}
            if ("FrontPackedField" in driver or "RearPatternStatus" in driver or
                    uuid=="2A54B276-7D3B-3659-9E05-35F0C3D373B1"):
                if (uuid=="2A54B276-7D3B-3659-9E05-35F0C3D373B1" and
                        driver.get("FrontPackedField") is True and driver.get("FrontNativeField") is True and
                        "RearIDStatus" in driver and "RearPatternStatus" in driver and
                        driver.get("FrontContinuousRate")==24 and driver.get("FrontBurstCount")==4 and
                        driver.get("FrontField") in ("full","wide","standard")):
                    return info | {"scene_build":"packed video and rear bars trial",
                                   "rear_id":status("RearIDStatus"), "rear_pattern":status("RearPatternStatus"),
                                   "front_field":status("FrontField")}
                return {"scene_build":"unknown or inconsistent"}
            native = uuid=="C14EA850-1C34-3AC5-942A-0D1E05895ACD" and driver.get("FrontNativeField") is True
            initial = uuid=="4989D642-1E83-37B3-AF6D-7C3FF1922B4C" and "FrontNativeField" not in driver
            if ((native or initial) and "RearIDStatus" in driver and
                    driver.get("FrontContinuousRate")==24 and driver.get("FrontBurstCount")==4 and
                    driver.get("FrontField") in ("full","wide","standard")):
                return info | {"scene_build":"unbinned video trial" if native else "continuous video trial",
                               "rear_id":status("RearIDStatus"),
                               "front_field":status("FrontField")}
            if uuid == "3B31F4E4-9879-3DA1-B5D3-3ADE2E6E1D24" and "RearIDStatus" not in driver:
                return info
            if (uuid == "EF9F4FB6-88D6-3B60-B832-8ECC5CA1B730" and "RearIDStatus" in driver and
                    driver.get("FrontBurstCount")==4 and driver.get("FrontField") in ("wide","standard")):
                return info | {"scene_build":"four-frame video trial", "rear_id":status("RearIDStatus"),
                               "front_field":status("FrontField")}
            if uuid == "0EFA643C-8C92-3226-891F-C54C6B94619C" and "RearIDStatus" in driver:
                return info | {"rear_id":status("RearIDStatus")}
    return {"scene_build":"unknown or inconsistent"}


def gate_state(gates):
    if len(gates)!=1 or not isinstance(gates[0],dict):
        return "absent or ambiguous"
    gate=gates[0]
    if (gate.get("IOObjectClass")!="OrchardNativeGate" or
            gate.get("CFBundleIdentifier")!="brainworks.driver.MarvellW8897" or
            gate.get("OrchardNativeRevision")!="binding-2"):
        return "unverified"
    if "OrchardClassMismatch" in gate:
        name=gate["OrchardClassMismatch"]
        return "incompatible: "+name if isinstance(name,str) and re.fullmatch(r"IO[A-Za-z0-9]{3,44}",name) else "incompatible"
    value=gate.get("OrchardNativeState")
    return value if value in ("waiting","matching") else "unverified"


def marvell_interface(controllers):
    # Firmware publishes its bands before mlanCoreReady attaches the Ethernet
    # child. Neither an unrelated network port nor a loaded kext is sufficient.
    if len(controllers) != 1 or not isinstance(controllers[0], dict):
        return False
    node = controllers[0]
    bands = node.get("MarvellFirmwareBands")
    children = node.get("IORegistryEntryChildren")
    if (node.get("IOObjectClass") != "MarvellW8897Controller" or type(bands) is not int or
            not 0 < bands <= 0xffff or not isinstance(children, list)):
        return False
    if "OrchardNativeController" in node or "OrchardNativePort" in node:
        from check_airdrop import interface
        return (node.get("OrchardNativePort") is True and interface(controllers) is not None and
                any(isinstance(c,dict) and c.get("IOObjectClass")=="OrchardPort" and
                    c.get("IOInterfaceType")==6 for c in children))
    ports = [c for c in children if isinstance(c, dict) and c.get("IOObjectClass") == "IOEthernetInterface"]
    if len(ports) != 1 or ports[0].get("IOInterfaceType") != 6:
        return False
    name = ports[0].get("BSD Name")
    return isinstance(name, str) and re.fullmatch(r"en[0-9]+", name) is not None


def report(only_trial=False):
    from cuda_pascal import surface_endpoint, surface_ports
    loaded = run("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    radio = re.findall(r"\bbrainworks\.driver\.MarvellW8897\s+\([^)]*\)\s+([0-9A-Fa-f-]{36})\b", loaded)
    uuid = radio[0].upper() if len(radio)==1 else ""
    identity = registry("-c", "OrchardGP106Identity", 1)
    camera = camera_trial()
    if "test_frame" in camera: camera["matching_test_build"] = frame_build(loaded)
    nodes = registry("-k","orchard,front-scene-trial",2)
    scene = front_scene(nodes, bool(re.search(r"\bart\.lazying\.driver\.OrchardFrontVideo\s+\(",loaded)))
    if scene is not None: camera["front_scene"] = scene
    if scene == SCENE_ATTACHED: camera.update(scene_build(nodes, loaded))
    if (only_trial and uuid not in (SCAN_UUID,NATIVE_UUID,THREADED_UUID,BINDING_UUID) and not identity and not camera and
            not any("art.lazying.driver.OrchardGP106"+name in loaded for name in ("Identity","Aperture"))):
        return None
    roots = registry("-n", "RP05")
    bdf, note = surface_endpoint(roots)
    def running(suffix):
        proc = subprocess.run(["/bin/launchctl","print",f"gui/{os.getuid()}/art.lazying.surface-orchard.{suffix}"],
                              capture_output=True, timeout=6)
        return proc.returncode == 0 and b"state = running" in proc.stdout
    usb = registry("-c", "IOUSBHostDevice", 1)
    controllers = registry("-c", "MarvellW8897Controller", 2)
    return {
        "observed_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "boot_session": run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip(),
        "macos_build": run("/usr/bin/sw_vers", "-buildVersion").decode().strip(),
        "intel_accelerator_attached": bool(registry("-c", "IntelAccelerator", 1)),
        "gtx_pci": bdf.decode() if bdf else note, "gpu_identity": gpu_state(identity),
        "gpu_aperture":aperture_state(surface_ports(roots),bdf),
        "front_camera_trial":camera,
        "legacy_camera_kext_loaded":bool(re.search(r"\bart\.lazying\.driver\.OrchardCamera\s+\(",loaded)),
        "marvell_build": {NORMAL_UUID:"normal-count-only",SCAN_UUID:"scan-list-trial",
                          NATIVE_UUID:"native-attach-blocked",
                          THREADED_UUID:"native-threaded-superseded",
                          BINDING_UUID:"native-binding-trial"}.get(uuid,"absent or unknown"),
        "native_gate":gate_state(registry("-c","OrchardNativeGate",1)) if uuid==BINDING_UUID else None,
        "marvell_controller_attached": len(controllers)==1,
        "marvell_interface_published": marvell_interface(controllers),
        "marvell_bluetooth_usb": any(n.get("idVendor")==0x1286 and n.get("idProduct")==0x204c for n in usb),
        "touch_agent_running": running("touch"), "orchard_menu_running": running("wifi-menu"),
        "ac_power": b"AC Power" in run("/usr/bin/pmset","-g","ps"),
        "not_tested_by_observer": ["physical display", "Wi-Fi scan/join/traffic", "Bluetooth audio",
            "touch input", "typing rejection", "system sleep/wake", "camera capture", "CUDA execution"]}


def install():
    if os.getuid() == 0:
        raise ValueError("Install only for the logged-in user")
    path = Path.home() / "Library/LaunchAgents" / (LABEL + ".plist")
    config = {"Label":LABEL, "ProgramArguments":[sys.executable, str(Path(__file__).resolve()), "--on-login"],
              "RunAtLoad":True, "ProcessType":"Background"}
    if path.exists():
        if path.is_symlink() or plistlib.loads(path.read_bytes()) != config:
            raise ValueError("Existing different observer; no overwrite")
    else:
        with path.open("xb") as f:
            plistlib.dump(config, f)
    print("Read-only trial observer installed for the next graphical login")


def arm_viewer(path):
    from front_camera_identity import IDENTIFIER, verify, verify_release
    ext = VIEWER/"Contents/Library/SystemExtensions"/(IDENTIFIER+".systemextension")
    verify_release(ext,verify(ext))
    session = str(UUID(run("/usr/sbin/sysctl","-n","kern.bootsessionuuid").decode().strip()))
    with tempfile.NamedTemporaryFile("w",dir=path.parent,delete=False) as f:
        f.write(session+"\n")
    os.replace(f.name,path)


def open_when_ready(path, result):
    try: armed = UUID(path.read_text().strip())
    except FileNotFoundError: return
    except (OSError,ValueError):
        result["viewer_handoff"] = "not opened: invalid next-boot request"
        return
    if armed == UUID(result["boot_session"]): return
    try: path.unlink()  # Consume even when this is another diagnostic boot.
    except FileNotFoundError: return
    camera = result["front_camera_trial"]
    if camera.get("front_scene") != SCENE_ATTACHED or "test_frame" in camera or "sensor_id" in camera:
        result["viewer_handoff"] = "not opened: live front-camera driver not confirmed"
        return
    from front_camera_identity import IDENTIFIER, verify, verify_release
    ext = VIEWER/"Contents/Library/SystemExtensions"/(IDENTIFIER+".systemextension")
    try:
        team = verify(ext)
        verify_release(ext,team)
        lines = run("/usr/bin/systemextensionsctl","list").decode().splitlines()
        if not any(l.split()[:4]==["*","*",team,IDENTIFIER] and l.endswith("[activated enabled]") for l in lines):
            result["viewer_handoff"] = "not opened: camera extension not enabled"
            return
        run("/usr/bin/open",str(VIEWER))
    except (ValueError,OSError,plistlib.InvalidFileException,subprocess.SubprocessError) as e:
        result["viewer_handoff"] = "not opened: release or launch check failed ("+type(e).__name__+")"
        return
    result["viewer_handoff"] = "opened Orchard Camera; Preview and capture not tested"


def save_report(folder, data):
    with tempfile.NamedTemporaryFile("w", dir=folder, delete=False) as f:
        json.dump(data, f, indent=2)
    os.replace(f.name, folder/"last-trial-login.json")


def login_check(request):
    # Login probes can fail before a driver or OS service is ready. Never leave
    # yesterday's successful report as the only evidence of today's attempt.
    failure = {"observed_utc":datetime.datetime.now(datetime.timezone.utc).isoformat(),
               "boot_session":None, "observation_status":"incomplete"}
    try:
        failure["boot_session"] = str(UUID(run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip())).upper()
        armed = request.exists()
        if armed:
            save_report(request.parent, failure)
        for attempt in (1,2):
            try:
                result = report(only_trial=not armed)
                break
            except (subprocess.CalledProcessError,subprocess.TimeoutExpired):
                if attempt == 2: raise
                time.sleep(3)
        if result is not None:
            result["observation_status"] = "complete"
            result["observation_attempts"] = attempt
            open_when_ready(request,result)
            save_report(request.parent,result)
        return 0
    except (OSError,ValueError,plistlib.InvalidFileException,subprocess.SubprocessError) as e:
        failure["observation_error"] = type(e).__name__
        if isinstance(e,(subprocess.CalledProcessError,subprocess.TimeoutExpired)) and isinstance(e.cmd,(tuple,list)):
            failure["failed_tool"] = Path(e.cmd[0]).name
        if isinstance(e,subprocess.CalledProcessError):
            failure["tool_exit"] = e.returncode
        if failure["boot_session"]:
            # Consume an older one-shot even on failure; never open on partial data.
            try:
                if UUID(request.read_text().strip()) != UUID(failure["boot_session"]):
                    request.unlink()
                    failure["viewer_handoff"] = "not opened: boot checks incomplete"
            except (FileNotFoundError,ValueError): pass
        save_report(request.parent,failure)
        return 1


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    group = p.add_mutually_exclusive_group()
    group.add_argument("--install-login-check", action="store_true")
    group.add_argument("--on-login", action="store_true")
    group.add_argument("--arm-viewer", action="store_true", help="open Orchard Camera once on the next boot only if the scene driver is ready")
    args = p.parse_args()
    request = ROOT/"private/open-viewer-next-boot"
    if args.install_login_check:
        install()
    elif args.arm_viewer:
        install()
        arm_viewer(request)
        print("Next-boot check armed; no camera access or automatic restart.")
    elif args.on_login:
        raise SystemExit(login_check(request))
    else:
        print(json.dumps(report(), indent=2))
