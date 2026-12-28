"""Observe trials without hardware commands; optionally open the idle viewer once after reboot."""
import argparse
import datetime
from hashlib import sha256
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

from camera_runtime import (DEVICES_CAMERA_UUID, DUAL_UUID, DUAL_VIDEO, PREVIEW_MARKER, SCENE_ATTACHED, VIEWER,
                            front_scene, legacy_loaded, registry, run, scene_build, scene_status)

ROOT = Path(__file__).resolve().parents[1]
LABEL = "art.lazying.surface-orchard.trial-observer"
SCAN_UUID = "858EAD68-CA1F-37AD-880B-770E1636FDD7"
NATIVE_UUID = "98A29D6C-5DE2-3413-82A5-40EC6997B469"
THREADED_UUID = "8E5EFA30-35A7-308F-9521-6984E761F71B"
BINDING_2_UUID = "770A797A-50BD-3CF3-9695-878C52CFCCDD"
BINDING_3_UUID = "8E44602C-C6F6-31AF-88F2-2002BCF086A5"
BINDING_4_UUID = "3F988B3D-C6B9-3082-ACD2-02D81CF9A67C"
BINDING_5_UUID = "4837A751-737A-377D-AC5D-90686BF07382"
BINDING_UUID = "9E810F10-D9C7-3BA9-AE54-2D0026A182F2"
SCAN_BINDING_UUID = "E5F60EDA-7A02-34CA-BD4A-91EC5EB23D85"
JOIN_BINDING_UUID = "605D4A0F-7CA4-3647-8EAC-F6E7B8B13CB9"
PERSONAL_BINDING_UUID = "094BE1F2-FDD4-37B7-815A-F7DFF02BF9C3"
CHANNEL_BINDING_UUID = "68FD9E77-3DFD-39E3-BE4B-A4AEB8245DD6"
SESSION_BINDING_UUID = "F916B2E0-7DDA-3178-AF2B-E7209C9626AD"
RECOVERY_BINDING_UUID = "7FEA1299-5FCF-3D86-8D5E-4526459C9CB3"
STATION_REVISIONS = {BINDING_UUID:"binding-6", SCAN_BINDING_UUID:"binding-7",
                     JOIN_BINDING_UUID:"binding-8", PERSONAL_BINDING_UUID:"binding-9",
                     CHANNEL_BINDING_UUID:"binding-10", SESSION_BINDING_UUID:"binding-11",
                     RECOVERY_BINDING_UUID:"binding-12"}
PATTERN_REVISIONS = frozenset(("binding-11","binding-12"))
GUARDED_REVISIONS = frozenset(("binding-7", "binding-8", "binding-9", "binding-10", *PATTERN_REVISIONS))
NORMAL_UUID = "8C830D72-379C-3812-9B3A-9B0B2D24F733"
LAB_MARKER = "orchard,lab-trial"
LAB_PASSIVE = "station + IR standby + passive GTX 1060"
LAB_PREVIEW = "station + one passive IR still + passive GTX 1060"
MANUAL = "OrchardGP106Qualification"
MANUAL_UUID = "039C3028-A99D-30C1-9FCC-F01C52F38D48"
CAPACITY_UUID = "63461224-0746-34F0-ACD2-A3A146BF0D81"
INVENTORY_UUID = "0400A2A7-7F8F-3489-AABF-A7D53B5C4ABB"
COMPUTE_REVISIONS = {MANUAL_UUID:"physical-v2", CAPACITY_UUID:"capacity-v1", INVENTORY_UUID:"inventory-v1"}
RETIRED_UUID = "AFCCCD76-E317-3F53-8ABD-77CF3524AB0C"
RADIO_MAP_UUID = "3711A18F-1AF3-3B4E-B50F-A56D9BA61D4B"
sys.path.insert(0, str(ROOT / "gpu"))


def radio_map_state(devices, loaded):
    """Describe the manual mapping client, not a Wi-Fi station or a request gate."""
    bundle = "art.lazying.driver.OrchardRadioQualification"
    lines = [line for line in loaded.splitlines() if bundle in line]
    if not devices and not lines:
        return None
    if (len(lines) != 1 or len(devices) != 1 or
            not re.search(r"\b"+re.escape(bundle)+r"\s+\(0\.1\.0\)\s+"+RADIO_MAP_UUID+r"\b", lines[0], re.I)):
        return "unconfirmed"
    pci, = devices
    children = [c for c in pci.get("IORegistryEntryChildren", [])
                if c.get("IOObjectClass") == "OrchardRadioQualification"]
    if (len(children) != 1 or pci.get("IOObjectClass") != "IOPCIDevice" or
            pci.get("orchard,8897-map-trial") != b"\1" or pci.get("pcidebug") != "1:0:0" or
            "IOPCIUseDeviceMapper" in pci or
            any(pci.get(k) != v.to_bytes(4, "little") for k, v in (
                ("vendor-id", 0x11ab), ("device-id", 0x2b38), ("subsystem-vendor-id", 7),
                ("subsystem-id", 0x045e), ("revision-id", 0), ("class-code", 0x020000)))):
        return "unconfirmed"
    service, = children
    if (service.get("CFBundleIdentifier") != bundle or
            service.get("OrchardRadioMapPolicy") != "host-only-v1" or
            service.get("IOPCIUseDeviceMapper") is not True):
        return "unconfirmed"
    state = service.get("OrchardRadioMapState")
    if state == "host-span-checked-and-released":
        return "released"
    if (state == "waiting-for-local-request" and pci.get("iommu-selection") == bytes(4)
            and "iommu-parent" not in pci):
        return "waiting"
    return "unconfirmed"


def radio_map_snapshot(devices, loaded):
    """Keep the boot-local PCI and mapper-service lifetime, not a device identifier."""
    state = radio_map_state(devices, loaded)
    if state != "waiting":
        return state, None
    pci, = devices
    children = pci["IORegistryEntryChildren"]
    if (len(children) != 1 or any(key in pci for key in
            ("orchard,native-wifi-ready", "orchard,station-mapped", "orchard,station-start",
             "orchard,normal-station", "orchard,native-wifi-trial"))):
        return "unconfirmed", None
    ids = [entry.get("IORegistryEntryID") for entry in (pci, children[0])]
    if ids[0] == ids[1] or not all(type(n) is int and 0 < n < 1 << 64 for n in ids):
        return "unconfirmed", None
    return state, sha256(b"".join(n.to_bytes(8, "little") for n in ids)).hexdigest()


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
                and (node.get("orchard,gp106-aperture-trial") == b"\1" or
                     node.get("orchard,gp106-manual-trial") == b"\1") and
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
                if c.get("IOObjectClass") in ("OrchardGP106Aperture", "OrchardGP106Qualification")]
    if len(children) != 1:
        return out if not children else out | {"state":"ambiguous attachment"}
    node, = children
    device, = devices
    manual = node.get("IOObjectClass") == "OrchardGP106Qualification"
    if (("orchard,gp106-manual-trial" in device) != manual or
            ("orchard,gp106-aperture-trial" in device) == manual or
            (manual and ("orchard,gp106-id-trial" in device or
                         device.get("orchard,gp106-memory-trial") != b"\1"))):
        return out | {"state":"inconsistent trial markers"}
    state = node.get("OrchardApertureState")
    if (manual and state=="unused-and-retired" and device.get("orchard,gp106-audit-trial")==b"\1" and
            node.get("OrchardAperturePolicy")=="board-audit-v1"):
        return out | {"state":state}
    if manual and state in ("checking", "waiting-for-local-request", "final-state-not-confirmed"):
        return out | {"state":state}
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
    if manual:
        valid = valid and boot == 0x136000a1 and changed is True and restored is True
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


def gate_state(gates, revision="binding-6"):
    if len(gates)!=1 or not isinstance(gates[0],dict):
        return "absent or ambiguous"
    gate=gates[0]
    if (gate.get("IOObjectClass")!="OrchardNativeGate" or
            gate.get("CFBundleIdentifier")!="brainworks.driver.MarvellW8897" or
            revision not in STATION_REVISIONS.values() or gate.get("OrchardNativeRevision")!=revision):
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


def recorded_gtx(ports, bdf):
    """Return only the exact Microsoft GP106 at the previously observed address."""
    if bdf != b"0000:02:00.0" or len(ports) != 1:
        return None
    candidates = []
    pending = list(ports)
    while pending:
        node = pending.pop()
        pending.extend(node.get("IORegistryEntryChildren", []))
        if node.get("IOObjectClass") == "IOPCIDevice" and node.get("pcidebug") == "2:0:0":
            candidates.append(node)
    fields = {"vendor-id": 0x10de, "device-id": 0x1c20, "subsystem-vendor-id": 0x1414,
              "subsystem-id": 0x24, "revision-id": 0xa1, "class-code": 0x030200}
    if len(candidates) != 1 or any(candidates[0].get(k) != v.to_bytes(4, "little") for k,v in fields.items()):
        return None
    return candidates[0]


def compute_owner(ports, bdf, loaded):
    """Identify the isolated driver even after a request. Never authorize a request here."""
    names = [line for line in loaded.splitlines() if "art.lazying.driver.OrchardGP106" in line]
    if (len(names) != 1 or "brainworks.driver.MarvellW8897" in loaded or
            "art.lazying.driver.OrchardFront" in loaded):
        return None
    match = re.search(r"\bart\.lazying\.driver\." + MANUAL + r"\s+\(0\.1\.0\)\s+([\da-f-]{36})\b",
                      names[0], re.I)
    gpu = recorded_gtx(ports, bdf)
    if (not match or not gpu or gpu.get("orchard,gp106-manual-trial") != b"\1" or
            gpu.get("orchard,gp106-memory-trial") != b"\1" or "orchard,gp106-id-trial" in gpu or
            "orchard,gp106-aperture-trial" in gpu):
        return None
    services = [n for n in gpu.get("IORegistryEntryChildren", [])
                if str(n.get("IOObjectClass", "")).startswith("OrchardGP106")]
    if (len(services) != 1 or services[0].get("IOObjectClass") != MANUAL or
            services[0].get("CFBundleIdentifier") != "art.lazying.driver." + MANUAL):
        return None
    node = services[0]
    uuid = match.group(1).upper()
    policy = COMPUTE_REVISIONS.get(uuid)
    if policy and node.get("OrchardAperturePolicy") == policy:
        return policy, node
    if uuid == RETIRED_UUID and "OrchardAperturePolicy" not in node:
        return "retired", node
    return None


def gtx_generation(ports, bdf):
    """Per-boot IOKit lifetime, not a serial number or an authorization."""
    gpu = recorded_gtx(ports, bdf)
    if gpu is None:
        return None
    ids = [n.get("IORegistryEntryID") for n in (ports[0], gpu)]
    if ids[0] == ids[1] or not all(type(n) is int and 0 < n < 1 << 64 for n in ids):
        return None
    return sha256(b"".join(n.to_bytes(8,"little") for n in ids)).hexdigest()


def camera_clients_present():
    return any(registry("-c", key, 1) for key in ("OrchardCameraUserClient", "OrchardFrontVideoClient"))


def lab_state(nodes, loaded, ports, bdf, camera, uuid):
    """Identify the lab independently of volume names. No PCI or radio commands."""
    if not any(LAB_MARKER in n or PREVIEW_MARKER in n for n in nodes):
        return None
    preview = "infrared_preview" in camera
    if (len(nodes) != 1 or nodes[0].get(LAB_MARKER) != b"\1" or uuid not in STATION_REVISIONS or
            (PREVIEW_MARKER in nodes[0]) != preview or
            (preview and (nodes[0][PREVIEW_MARKER] != b"\1" or uuid != RECOVERY_BINDING_UUID)) or
            (STATION_REVISIONS[uuid] in GUARDED_REVISIONS) != ("infrared_light" in camera) or
            (STATION_REVISIONS[uuid] in PATTERN_REVISIONS) != ("infrared_pattern" in camera) or
            camera.get("front_scene") != SCENE_ATTACHED or camera.get("scene_build") != DUAL_VIDEO or
            "infrared_id" not in camera or "art.lazying.driver.OrchardGP106" in loaded):
        return "unexpected driver set"
    gpu = recorded_gtx(ports, bdf)
    if gpu is None:
        return "GTX not confirmed under RP05"
    if any(k.startswith("orchard,gp106-") for k in gpu):
        return "unexpected GPU probe"
    args = run("/usr/sbin/sysctl", "-n", "kern.bootargs").split()
    if [v for v in args if v.startswith(b"dart=")] != [b"dart=0"] or registry("-c", "IOMapper", 1):
        return "unexpected mapper state"
    return LAB_PREVIEW if preview else LAB_PASSIVE


def report(only_trial=False, *, retry_inventory=False):
    from cuda_pascal import surface_endpoint, surface_ports
    import independent_devices as auto
    inventory = ("/usr/bin/kmutil", "showloaded", "--list-only")
    # A cold kmutil query on Twin exhausted both 18 s login windows.
    # Extend only the observer's second read, never a driver operation.
    loaded = (subprocess.check_output(inventory, stderr=subprocess.DEVNULL, timeout=45)
              if retry_inventory else run(*inventory)).decode()
    radio = re.findall(r"\bbrainworks\.driver\.MarvellW8897\s+\([^)]*\)\s+([0-9A-Fa-f-]{36})\b", loaded)
    uuid = radio[0].upper() if len(radio)==1 else ""
    plugin = None
    if not only_trial and uuid == RECOVERY_BINDING_UUID:
        from surface_bluetooth import plugin_loaded
        try:
            plugin = plugin_loaded(loaded)
        except ValueError:
            pass
    identity = registry("-c", "OrchardGP106Identity", 1)
    camera = camera_trial()
    if "test_frame" in camera: camera["matching_test_build"] = frame_build(loaded)
    nodes = registry("-k","orchard,front-scene-trial",2)
    camera.update(scene_status(nodes, loaded))
    if (only_trial and uuid not in (*auto.STATIONS,SCAN_UUID,NATIVE_UUID,THREADED_UUID,BINDING_2_UUID,BINDING_3_UUID,
                                    BINDING_4_UUID,BINDING_5_UUID,*STATION_REVISIONS)
            and not identity and not camera and
            not any("art.lazying.driver.OrchardGP106"+name in loaded
                    for name in ("Identity","Aperture","Qualification","MemoryTrial"))):
        return None
    roots = registry("-n", "RP05")
    bdf, note = surface_endpoint(roots)
    def running(suffix):
        proc = subprocess.run(["/bin/launchctl","print",f"gui/{os.getuid()}/art.lazying.surface-orchard.{suffix}"],
                              capture_output=True, timeout=6)
        return proc.returncode == 0 and b"state = running" in proc.stdout
    usb = registry("-c", "IOUSBHostDevice", 1)
    controllers = registry("-c", "MarvellW8897Controller", 2)
    compute = compute_owner(surface_ports(roots), bdf, loaded)
    radio_state, radio_generation = (None, None)
    if compute and compute[0] == "inventory-v1":
        radio_state, radio_generation = radio_map_snapshot(registry("-k", "orchard,8897-map-trial", 2), loaded)
    session = run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip()
    fusion = {}
    if uuid in auto.STATIONS or any("orchard,independent-video" in device for device in nodes):
        from fusion_state import no_legacy_service
        fusion = auto.observe(loaded, nodes, registry("-k", "orchard,fusion", 2), controllers)
        if not no_legacy_service(registry):
            fusion.pop("auto_camera", None)
            fusion.pop("auto_passive", None)
            fusion["auto_video"] = "conflict"
    elif any("orchard,cio2-mapped" in device for device in nodes):
        # Keep the old, mutually exclusive lab and compute checks intact.
        # The combined profile needs all newer UUIDs and a fresh idle snapshot.
        from fusion_state import trial, next_steps, no_legacy_service, require
        fusion["fusion_trial"] = "unconfirmed"
        try:
            require(no_legacy_service(registry),"Competing camera driver or client")
            row = trial(loaded, surface_ports(roots), bdf, nodes, registry("-k","orchard,fusion",2),
                        legacy_absent=True)
            steps = next_steps(row, controllers)
            fusion.update(fusion_trial="manual",fusion_next=steps[0])
            if "board" in row:
                fusion["fusion_board"]=True
            if row.get("receipt") or row.get("one"):
                from fusion_state import receipt_cover
                receipt_cover(registry)
            if row.get("receipt"):
                fusion["fusion_receipt"]=True
            if row.get("paths"):
                fusion["fusion_paths"]=True
            if row.get("roles"):
                fusion["fusion_roles"]=True
            if row.get("drain"):
                fusion["fusion_drain"]=True
            if row.get("lease"):
                fusion["fusion_lease"]=True
            if row.get("pmu"):
                fusion["fusion_pmu"]=True
            if row.get("audit"):
                fusion["fusion_audit"]=True
                if row["gpu"]=="retired":
                    fusion["fusion_station_only"]=True
            if row.get("handoff"):
                fusion["fusion_handoff"]=True
            if row.get("pace"):
                fusion["fusion_pace"]=True
            if row.get("owner"):
                fusion["fusion_owner"]=True
            if row.get("mirror"):
                fusion["fusion_mirror"]=True
            if row.get("span"):
                fusion["fusion_span"]=True
            if row.get("proof"):
                fusion["fusion_proof"]=True
            if row.get("step"):
                fusion["fusion_step"]=True
            if row.get("bridge"):
                fusion["fusion_bridge"]=True
            if row.get("dock"):
                fusion["fusion_dock"]=True
            if row.get("one"):
                fusion["fusion_one"]=True
                fusion["fusion_peer"]=True
                if row.get("private_station"):
                    fusion["fusion_private_station"]=True
            if row.get("station_video"):
                fusion.update(station_video=True,color_ready=row["camera"]=="rgb-ready")
            if row["attached"] and steps[0]=="measure-clock":
                # Descriptive only; never include a mapped trial in the startup allowlist.
                fusion["fusion_station"]=row["controller"]
                if row.get("roles"):
                    fusion["fusion_role_result"]=row["role_result"]
                    if row.get("dock"):
                        fusion["fusion_initial_roles"]=row["initial_roles"]
            initial=("identify","station-only") if row.get("audit") else ("identify",)
            if (steps == initial and no_legacy_service(registry) and not camera_clients_present() and
                    not any(n.get("idVendor")==0x1286 and n.get("idProduct")==0x204c for n in usb)):
                fusion.update(fusion_trial="waiting",fusion_generation=row["generation"],
                              fusion_passive_legacy=row["passive_legacy"])
        except (KeyError, ValueError, TypeError, AttributeError):
            fusion={"fusion_trial":"unconfirmed"}
            from fusion_state import camera_gpio_fault
            fault=camera_gpio_fault(nodes)
            if fault:
                fusion["fusion_gpio_fault"]=fault
        if not only_trial:
            from trial_fusion import stopped
            try:
                if stopped({"boot_session":session}):
                    fusion={"fusion_trial":"stopped"}
            except (OSError,TypeError,ValueError):
                fusion={"fusion_trial":"unconfirmed"}
    return {
        **fusion,
        "observed_utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "boot_session": session,
        "macos_build": run("/usr/bin/sw_vers", "-buildVersion").decode().strip(),
        "intel_accelerator_attached": bool(registry("-c", "IntelAccelerator", 1)),
        "gtx_pci": bdf.decode() if bdf else note, "gpu_identity": gpu_state(identity),
        "gtx_generation": gtx_generation(surface_ports(roots),bdf),
        "gpu_aperture":aperture_state(surface_ports(roots),bdf),
        "compute_trial":compute[0] if compute and not (camera or controllers or nodes) else None,
        "radio_map_trial":radio_state,
        "radio_map_generation":radio_generation,
        "compute_camera_clients":camera_clients_present() if compute else None,
        "lab_trial":lab_state(nodes, loaded, surface_ports(roots), bdf, camera, uuid),
        "front_camera_trial":camera,
        "legacy_camera_kext_loaded":legacy_loaded(loaded),
        "marvell_build": {**dict.fromkeys(auto.STATIONS, "native-independent"),
                           NORMAL_UUID:"normal-count-only",SCAN_UUID:"scan-list-trial",
                          NATIVE_UUID:"native-attach-blocked",
                          THREADED_UUID:"native-threaded-superseded",
                          BINDING_2_UUID:"native-binding-superseded",
                          BINDING_3_UUID:"native-binding-superseded",
                          BINDING_4_UUID:"native-binding-superseded",
                          BINDING_5_UUID:"native-width-blocked",
                          **dict.fromkeys(STATION_REVISIONS,"native-binding-trial")}.get(uuid,"absent or unknown"),
        "native_revision":STATION_REVISIONS.get(uuid),
        **({"bluetooth_plugin_loaded":plugin} if plugin is not None else {}),
        "native_gate":gate_state(registry("-c","OrchardNativeGate",1),STATION_REVISIONS[uuid])
                      if uuid in STATION_REVISIONS else None,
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
    if "fusion_trial" in result:
        result["viewer_handoff"] = "not opened: combined trial requires manual checks"
        return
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
        save_report(request.parent, failure)
        retry_inventory = False
        for attempt in (1,2):
            try:
                result = report(only_trial=not armed, retry_inventory=retry_inventory)
                if result is not None or attempt==2:
                    break
            except (subprocess.CalledProcessError,subprocess.TimeoutExpired) as e:
                if attempt == 2: raise
                retry_inventory = (isinstance(e, subprocess.TimeoutExpired) and isinstance(e.cmd, (list, tuple))
                                   and tuple(e.cmd) == ("/usr/bin/kmutil", "showloaded", "--list-only"))
            # Early login can precede driver enumeration. Retry an empty
            # inventory, never a failed hardware action or an invalid triple.
            time.sleep(3)
        if result is not None:
            if not isinstance(result, dict) or UUID(str(result.get("boot_session")))!=UUID(failure["boot_session"]):
                raise ValueError("Boot changed during login observation")
            result["observation_status"] = "complete"
            result["observation_attempts"] = attempt
            open_when_ready(request,result)
            save_report(request.parent,result)
        else:
            save_report(request.parent, dict(failure, observation_status="no-trial",
                                             observation_attempts=attempt))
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
