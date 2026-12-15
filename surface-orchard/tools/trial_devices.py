"""Observe devices or make one bounded request on a qualified, attended trial."""
import argparse
import fcntl
import os
from pathlib import Path
import re
import subprocess
import time

from check_restart import route_present
from orchard_postboot import (DUAL_VIDEO, GUARDED_REVISIONS, LAB_PASSIVE, LAB_PREVIEW, PATTERN_REVISIONS, ROOT, SCENE_ATTACHED,
                              gate_state, marvell_interface, registry, report)
from verify_recovery import digest

RADIO = Path("/Library/Application Support/SurfaceOrchard/Radio")
TOOL = RADIO/"marvell_fwupload"
IMAGE = RADIO/"pcie8897_uapsta.bin"
ATTACH = ROOT/"build/attach-station-v6"
SCAN_ATTACH = ROOT/"build/attach-station-v7"
JOIN_ATTACH = ROOT/"build/attach-station-v8"
PERSONAL_ATTACH = ROOT/"build/attach-station-v9"
CHANNEL_ATTACH = ROOT/"build/attach-station-v10"
SESSION_ATTACH = ROOT/"build/attach-station-v11"
RECOVERY_ATTACH = ROOT/"build/attach-station-v12"
GUARD = ROOT/"build/ir-guard/ir-guard"
IR_PATTERN = ROOT/"build/ir-trial/ir-pattern"
IR_STILL = ROOT/"build/ir-preview/ir-still"
IR = ROOT/"build/device-video/ir-id"
IR_STEPS = ("ir-pulse","ir-standby","ir-pattern","ir-still")
PATTERN_ARMED = "awaiting local request"
PATTERN_OK = "OV7251 vertical bars verified"
PINS = {
    IR_STILL:"5854debe5f4c6a4b2647dac271e8c5ece85017038a0127109e164b97ee45c239",
    RECOVERY_ATTACH:"9fd2f5ff58eef6bb00a4248cf81f525ea45fec0fa63e47b7ae8a70a9ec5861d2",
    SESSION_ATTACH:"1ba8ac8460e073e3ff455dc4f3a645c90c242b44d598c25ed572fb0a45e62052",
    IR_PATTERN:"f07e84b264d71291efd417e6381e65365a96f3032be6f21f28a456adf7cca2fd",
    CHANNEL_ATTACH:"ba520109415e1cd8b95bbafddb0a79bd7631d384cb122347345a6868920523e4",
    PERSONAL_ATTACH:"2d16bb900f1c463a598c530fecf639cbeda1cdae65cf5d216cf8882379b13fc1",
    JOIN_ATTACH:"b6834745c3f5be95fc213c465765e6b74e320f8545e89bd6570109a7b088bcf2",
    SCAN_ATTACH:"3d35b4cbe6b56342d6644176fece7361b5c84fd791fdb076e1d154c2451e52ce",
    GUARD:"921ea85e8dff89eae7f3a5839cf41c5009343bbc644ad0addfc502edd92c2046",
    ATTACH:"c08dd2099d41cf463c5e883543b33e6a90cedaefe44533e9531336dc4731e78c",
    IR:"6db344b1b0dce6ad601ce30461fdbf0003758c13829357c9afdd1b43bae89fc6",
    TOOL:"3db123a9f6a8d32aa0554b0e7846821c58a491a227db2368fe0b4f12e70fa043",
    IMAGE:"cf4f51f41bd7ef4d7fe65fb76b8a2a0897bc70a0742bc4aea13d93b03fffd03a",
}

CAMERAS = {
    2: {"CAMF": (b"INT33BE\0", 0x36)},
    3: {"CAMR": (b"INT347A\0", 0x10), "CAM3": (b"INT347E\0", 0x60)},
}


def camera_bus(bus, nodes):
    """Check the exact Surface controller tree without opening either camera bus."""
    if bus not in CAMERAS or not isinstance(nodes, list) or len(nodes) != 1:
        return False
    root = nodes[0]
    if (not isinstance(root, dict) or root.get("IOObjectClass") != "IOPCIDevice" or
            root.get("IORegistryEntryName") != f"I2C{bus}" or
            root.get("acpi-path") != f"IOACPIPlane:/_SB/PCI0@0/I2C{bus}@15000{bus}" or
            root.get("vendor-id") != (0x8086).to_bytes(4, "little") or
            root.get("device-id") != (0x9d60 + bus).to_bytes(4, "little")):
        return False
    for layer in ("VoodooI2CPCIController", "VoodooI2CControllerNub", "VoodooI2CControllerDriver"):
        children = root.get("IORegistryEntryChildren")
        if not isinstance(children, list) or len(children) != 1:
            return False
        root = children[0]
        if not isinstance(root, dict) or root.get("IOObjectClass") != layer:
            return False
    nubs = root.get("IORegistryEntryChildren")
    expected = CAMERAS[bus]
    if not isinstance(nubs, list) or len(nubs) != 2 * len(expected):
        return False
    pending = set(expected)
    for nub in nubs:
        if (not isinstance(nub, dict) or nub.get("IOObjectClass") != "VoodooI2CDeviceNub" or
                type(nub.get("_STA")) is not int or nub["_STA"] != 15):
            return False
        if nub.get("compatible") == b"INT3472\0" and "i2cAddress" not in nub:
            continue
        name = nub.get("IORegistryEntryName")
        if not isinstance(name, str) or name not in pending:
            return False
        compatible, address = expected[name]
        if nub.get("compatible") != compatible or any(
                type(nub.get(key)) is not int or nub[key] != value
                for key, value in (("i2cAddress", address), ("addrWidth", 7), ("sclHz", 400000))):
            return False
        pending.remove(name)
    return not pending


def camera_wiring():
    for bus, expected in CAMERAS.items():
        if not camera_bus(bus, registry("-n", f"I2C{bus}", 5)):
            print(f"I2C{bus} camera wiring not confirmed. No sensor identity inferred.")
            return False
        print(f"I2C{bus} camera endpoints:", ", ".join(expected), "(bus registration only)")
    gpio = registry("-c", "VoodooGPIOSunrisePointLP", 1)
    return (len(gpio) == 1 and isinstance(gpio[0], dict) and
            gpio[0].get("IOObjectClass") == "VoodooGPIOSunrisePointLP")


def ready(data):
    cam=data.get("front_camera_trial") or {}
    if (data.get("macos_build")!="24G720" or data.get("ac_power") is not True or
            data.get("legacy_camera_kext_loaded") is not False or
            cam.get("front_scene")!=SCENE_ATTACHED or cam.get("scene_build")!=DUAL_VIDEO or
            any(cam.get(k) not in ("idle","stream stopped") for k in ("driver_status","rear_capture"))):
        raise ValueError("Require both idle color cameras and the recorded macOS build on AC")
    return cam


def idle_controller(card, native):
    return (isinstance(card,dict) and card.get("IOObjectClass")=="MarvellW8897Controller" and
            card.get("CFBundleIdentifier")=="brainworks.driver.MarvellW8897" and
            card.get("IOPCIPrimaryMatch")=="0x2b3811ab" and
            (card.get("OrchardNativeController") is True if native else "OrchardNativeController" not in card) and
            "OrchardNoticeError" not in card and "OrchardStationStopped" not in card and
            card.get("MarvellAutoStart") is False and card.get("MarvellBringupStage")=="unsupported" and
            card.get("MarvellBringupReason")=="no-grounded-reset-semantic" and
            "MarvellFirmwareBands" not in card and "OrchardNativePort" not in card and
            all(card.get(k)=="indexed-resource" for k in ("MarvellBAR0MapStatus","MarvellBAR2MapStatus")))


def station_phase(data, roots, controllers):
    """Cross-check the asynchronous matching flag against the exact RP01 PCI subtree."""
    from check_airdrop import port_identity
    if (data.get("marvell_build") != "native-binding-trial" or len(roots) != 1 or
            not isinstance(roots[0], dict) or len(controllers) > 1):
        return None
    radio, = roots
    fields = {"vendor-id":0x11ab, "device-id":0x2b38, "subsystem-vendor-id":7, "subsystem-id":0x45e}
    children = radio.get("IORegistryEntryChildren")
    if (radio.get("IOObjectClass") != "IOPCIDevice" or radio.get("pcidebug") != "1:0:0" or
            radio.get("acpi-path") != "IOACPIPlane:/_SB/PCI0@0/RP01@1c0000/PXSX@0" or
            radio.get("orchard,native-wifi-trial") != b"\1" or
            any(radio.get(k) != v.to_bytes(4,"little") for k,v in fields.items()) or
            not isinstance(children,list) or not all(isinstance(c,dict) for c in children)):
        return None
    gate = gate_state([c for c in children if c.get("IOObjectClass") == "OrchardNativeGate"],
                      data.get("native_revision","binding-6"))
    cards = [c for c in children if c.get("IOObjectClass") == "MarvellW8897Controller"]
    if (gate != data.get("native_gate") or len(cards) != len(controllers) or
            data.get("marvell_controller_attached") is not bool(cards)):
        return None
    published = data.get("marvell_interface_published")
    if not cards:
        if gate == "waiting" and "orchard,native-wifi-ready" not in radio and published is False:
            return "waiting; no controller"
        return None
    ident = cards[0].get("IORegistryEntryID")
    if (gate != "matching" or radio.get("orchard,native-wifi-ready") != b"\1" or
            type(ident) is not int or ident <= 0 or not isinstance(controllers[0], dict) or
            controllers[0].get("IORegistryEntryID") != ident):
        return None
    if published is False and all(idle_controller(c, True) for c in (cards[0], controllers[0])):
        return "controller attached; firmware bands absent"
    if (published is True and marvell_interface(cards) and marvell_interface(controllers) and
            port_identity(cards) and port_identity(cards) == port_identity(controllers)):
        return "station and port registered; traffic not tested"
    return None


def station_snapshot(data):
    controllers = registry("-c", "MarvellW8897Controller", 2)
    roots = registry("-k", "orchard,native-wifi-trial", 3)
    phase = station_phase(data, roots, controllers)
    if not phase:
        raise ValueError("Marvell gate and PCI controller do not confirm a stable stage. Do not retry startup.")
    print("Station:", phase)
    return controllers


def request(data,action,controllers):
    if data.get("marvell_build") == "native-width-blocked":
        raise ValueError("Retired binding-5 has a command status ABI mismatch. No request.")
    cam=ready(data)
    lab = data.get("lab_trial") is not None
    revision=data.get("native_revision","binding-6")
    guarded=revision in GUARDED_REVISIONS
    session=revision in PATTERN_REVISIONS
    preview=data.get("lab_trial")==LAB_PREVIEW
    if preview!=("infrared_preview" in cam) or (preview and revision!="binding-12"):
        raise ValueError("Incorrect passive preview and station pairing")
    if action=="ir-still" and not preview:
        raise ValueError("One still requires the separate preview boot")
    if session!=("infrared_pattern" in cam) or (session and not lab):
        raise ValueError("Mismatched IR pattern and station builds")
    if data.get("marvell_build")=="native-binding-trial":
        if ((revision!="binding-6" and not guarded) or guarded!=("infrared_light" in cam)
                or (guarded and not lab)):
            raise ValueError("Wrong radio and camera pairing. No request.")
    allowed_ir=("idle","OV7251 ID 0x7750 in standby")
    if guarded:
        state=(cam.get("infrared_light"),cam.get("infrared_id"))
        passed=("white indicator GPIO cycled","OV7251 standby; SC_REG5 zero")
        if state not in (("idle","idle"),passed,("white indicator GPIO cycled","idle")):
            raise ValueError("Uncertain indicator or sensor state. Stop and inspect the camera.")
        if action=="ir-pulse" and state!=("idle","idle"):
            raise ValueError("Indicator test already attempted")
        if action=="ir-standby" and state!=("white indicator GPIO cycled","idle"):
            raise ValueError("Need the completed white indicator test first")
        if action not in ("ir-pulse","ir-standby") and state not in (("idle","idle"),passed):
            raise ValueError("Finish the indicator check before another experiment")
        if session:
            pattern=cam["infrared_pattern"]
            if action=="ir-pattern":
                if state!=passed or pattern!=PATTERN_ARMED:
                    raise ValueError("Need fresh guarded standby on this boot. Never retry a pattern.")
            elif (state==passed and pattern not in (PATTERN_OK,"expired")) or (state!=passed and pattern!="locked"):
                raise ValueError("Incomplete or failed IR pattern. Do not start another experiment.")
            if preview:
                still=cam["infrared_preview"]
                if action=="ir-still":
                    if state!=passed or pattern!=PATTERN_OK or still!="tested":
                        raise ValueError("Need an unused verified pattern and local confirmation")
                elif pattern==PATTERN_OK:
                    if still!="passive exposure stopped":
                        raise ValueError("Passive exposure pending or uncertain. Do not start the radio.")
                elif still!="locked":
                    raise ValueError("Unexpected passive preview status")
        allowed_ir=("idle",passed[1])
    if lab and (data["lab_trial"] not in (LAB_PASSIVE,LAB_PREVIEW) or data.get("marvell_build") != "native-binding-trial" or
                data.get("intel_accelerator_attached") is not True or data.get("gtx_pci") != "0000:02:00.0" or
                data.get("gpu_aperture") != {"state":"not attached", "silicon_verified":False} or
                cam.get("infrared_id") not in allowed_ir or
                data.get("marvell_interface_published") is not False or
                data.get("marvell_controller_attached") is not bool(controllers)):
        raise ValueError("Inconsistent lab boot or incomplete trial. No device request.")
    if action in IR_STEPS:
        if not guarded or not lab or data.get("native_gate")!="waiting" or controllers!=[]:
            raise ValueError("Guard checks need the idle lab with no radio attached")
        if action=="ir-still":
            return [IR_STILL,"--allow-still"]
        if action=="ir-pattern":
            if not session:
                raise ValueError("This camera has no pattern trial")
            return [IR_PATTERN,"--bars"]
        return [GUARD,"--pulse" if action=="ir-pulse" else "--standby"]
    if action=="infrared":
        if guarded:
            raise ValueError("Legacy IR action disabled on the guarded camera")
        if (cam.get("infrared_id")!="idle" or controllers != [] or
                (data.get("native_gate")!="waiting" if lab else data.get("marvell_build")!="native-attach-blocked")):
            raise ValueError("IR ID not available on this profile or already checked")
        return [IR,"--probe"]
    if data.get("marvell_build") in ("native-station-trial","native-attach-blocked"):
        raise ValueError("Retired Marvell build: attach caused a kernel panic. No radio request.")
    native = data.get("marvell_build")=="native-binding-trial"
    daily = (data.get("marvell_build")=="scan-list-trial" and action=="start-daily" and
             data.get("native_gate") is None and data.get("marvell_controller_attached") is True and
             cam.get("front_field")=="full")
    if (not (native or daily) or ("infrared_id" in cam and not lab) or data.get("marvell_interface_published") is not False):
        raise ValueError("Not an idle matching Wi-Fi trial")
    if native and action=="attach" and data.get("native_gate")=="waiting" and controllers==[]:
        helpers={"binding-6":ATTACH,"binding-7":SCAN_ATTACH,"binding-8":JOIN_ATTACH,
                 "binding-9":PERSONAL_ATTACH,"binding-10":CHANNEL_ATTACH,"binding-11":SESSION_ATTACH,
                 "binding-12":RECOVERY_ATTACH}
        return [helpers[revision],"--attach"]
    if (daily or (native and action=="start" and data.get("native_gate")=="matching")) and len(controllers)==1:
        if idle_controller(controllers[0], native):
            return [TOOL,"--start-core",IMAGE]
    raise ValueError("No eligible request in this state. Do not retry an incomplete startup.")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action",nargs="?",choices=("status","infrared",*IR_STEPS,"attach","start","start-daily"),default="status")
    action=parser.parse_args().action
    if os.getuid()==0:
        raise SystemExit("Use the login account. Only the selected helper may run as administrator.")
    if action == "status":
        return observe_or_request(action)
    # Serialize through the final observation, before either caller reads the gate.
    with Path(__file__).open("rb") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise ValueError("Another trial request is running. Inspect status only.") from None
        return observe_or_request(action)


def observe_or_request(action):
    data=report()
    if data.get("lab_trial") is not None:
        print("Lab:", data["lab_trial"])
        print("GTX PCI:", data["gtx_pci"], "(visibility only, no compute test)")
    print("Camera build:",data["front_camera_trial"].get("scene_build","unknown"))
    print("IR identification:",data["front_camera_trial"].get("infrared_id","not available"))
    if "infrared_light" in data["front_camera_trial"]:
        print("Indicator readback:",data["front_camera_trial"]["infrared_light"])
    if "infrared_pattern" in data["front_camera_trial"]:
        print("IR test pattern:",data["front_camera_trial"]["infrared_pattern"])
    if "infrared_preview" in data["front_camera_trial"]:
        print("IR passive still:",data["front_camera_trial"]["infrared_preview"])
    print("Radio:",data["marvell_build"],"gate:",data["native_gate"] or "absent")
    if data["marvell_build"]=="native-attach-blocked":
        print("Do not attach: the original devices.cfg radio caused a startup panic.")
    if data["marvell_build"] == "native-width-blocked":
        print("Retired binding-5: avoid further requests. Check the updated lab profile.")
    print("Controller:",data["marvell_controller_attached"],"port:",data["marvell_interface_published"])
    if (action in ("status", "infrared") or data.get("lab_trial") is not None) and not camera_wiring():
        print("Cannot confirm the camera controllers. No hardware request.")
        return 77
    native = data["marvell_build"] == "native-binding-trial"
    controllers = station_snapshot(data) if native else None
    if action=="status":
        return 77 if data.get("lab_trial") not in (None, LAB_PASSIVE, LAB_PREVIEW) else 0
    if registry("-k","orchard,normal-station",1) or registry("-k","orchard,station-start",1):
        raise ValueError("Manual requests are disabled on automatic station boots")
    if data.get("lab_trial")==LAB_PREVIEW and action in IR_STEPS:
        from camera_runtime import verify_stream_release
        verify_stream_release(("11",))
        current=report()
        if (current.get("marvell_bluetooth_usb") is not False
                or current.get("lab_trial")!=LAB_PREVIEW or current["boot_session"]!=data["boot_session"]
                or current["front_camera_trial"]!=data["front_camera_trial"] or not camera_wiring()):
            raise ValueError("Preview checks require no automatic startup and no active radio")
        data,controllers=current,station_snapshot(current)
    args=request(data,action,controllers if native else registry("-c","MarvellW8897Controller",1))
    if not route_present() or registry("-c","OrchardFrontVideoClient",1):
        raise ValueError("Require an independent en1 default route and no open camera clients")
    for path in (p for p in args if isinstance(p,Path)):
        if path.is_symlink() or digest(path)!=PINS[path]:
            raise ValueError("Unexpected helper or firmware")
    admin=["/usr/bin/sudo","-n","--"]
    if action in ("start","start-daily"):
        result=subprocess.check_output([*admin,TOOL,"--status"],text=True,timeout=10)
        if not re.fullmatch(r"registered=0 initComplete=0 initStatus=\d+ hwSpecStatus=\d+ "
                            r"lastEvent=0x[0-9a-fA-F]+ eventCount=0\s*",result):
            raise ValueError("Firmware is already registered or initial state unknown")
    subprocess.run([*admin,*args],check=True,timeout=90)
    if action not in ("infrared",*IR_STEPS):
        end=time.monotonic()+15
        while time.monotonic()<end:
            nodes=registry("-c","MarvellW8897Controller",2)
            if completed(action,nodes):
                if native:
                    station_snapshot(report())
                print("Observed", "controller" if action=="attach" else "firmware and network port",
                      "(not an Apple menu or traffic test).")
                return 0
            time.sleep(0.5)
        raise ValueError("No confirmed completion. Inspect status; do not issue the request again.")
    return 0


def completed(action,nodes):
    if not nodes:
        return False
    if (len(nodes)!=1 or not isinstance(nodes[0],dict) or
            "OrchardNoticeError" in nodes[0] or "OrchardStationStopped" in nodes[0]):
        raise ValueError("Ambiguous or stopped controller. Do not repeat the request.")
    if action=="start-daily":
        return ("OrchardNativeController" not in nodes[0] and "OrchardNativePort" not in nodes[0]
                and marvell_interface(nodes))
    if nodes[0].get("OrchardNativeController") is not True:
        return False
    return ((action=="attach" and idle_controller(nodes[0], True)) or
            (action=="start" and marvell_interface(nodes)))


if __name__=="__main__":
    try:
        raise SystemExit(main())
    except (ValueError,OSError,subprocess.SubprocessError) as error:
        raise SystemExit("Stopped: "+str(error))
