"""Identity and state of the combined test. No I/O or hardware requests."""
from hashlib import sha256
import re
import time

CAMERA = "art.lazying.driver.OrchardFrontVideo"
GPU = "art.lazying.driver.OrchardGP106Qualification"
WIFI = "brainworks.driver.MarvellW8897"
# ABI families, not permission to initiate a hardware request.
LINES_PROFILES = ("flow.cfg", "reply.cfg", "burst.cfg", "send.cfg", "near.cfg", "wave.cfg", "carry.cfg", "signal.cfg", "retry.cfg", "pulse.cfg", "receipt.cfg")
HANDOFF_PROFILES = ("wake.cfg", "join.cfg", *LINES_PROFILES)
PAIRED_PROFILES = ("mesh.cfg", "start.cfg", *HANDOFF_PROFILES)
BIND_PROFILES = ("relay.cfg", *PAIRED_PROFILES)
DESKTOP_VARIANTS = ("visit.cfg", "steady.cfg", *BIND_PROFILES)
DESKTOP_MARKERS = {name: "auto_" + name.removesuffix(".cfg") for name in DESKTOP_VARIANTS}
CAMERA_UUID = "965CB1C5-C0B1-3D67-8D93-701104783C96"
STATION_VIDEO_UUID = "98E03FA3-D311-3763-B816-57DB95C856BA"
STATION_KEYS = ("cio2-expired-seal","station-video")
WIFI_UUID = "54B1B995-0124-3862-A536-57116EE3BF52"
BOARD_GPU_UUID = "9638CDEB-FC8B-3737-998C-1D1A406D7611"
PATH_GPU_UUID = "C7AC51E5-89A6-33CF-8DC2-2F0AF5200660"
DRAIN_GPU_UUID = "06B22C2F-ED3A-3743-848D-0AD733C387E7"
LEASE_GPU_UUID = "EF80866D-103E-3201-8301-F04B9420DA9F"
LEASE_CAMERA_UUID = "78E61957-EF20-392A-AD08-BBBF287C2DA9"
LEASE_WIFI_UUID = "6A553C01-5C40-3766-B6F3-586E715B28A9"
PMU_GPU_UUID = "CE2F8E74-F679-314C-AAE7-874855CFD709"
PMU_CAMERA_UUID = "CCF7FACA-7C8D-3D53-B091-10AD37DEA07E"
PMU_WIFI_UUID = "1660D6A4-E3C0-305D-8FBE-8746418F7C7D"
AUDIT_GPU_UUID = "37FEFC73-E204-31BE-ADF5-CC57C5A88E3C"
AUDIT_CAMERA_UUID = "62379B92-B367-3952-B2B8-7F2A79BD5A80"
AUDIT_WIFI_UUID = "1CCA3F5F-28F9-3FD4-A1C0-3F72A1E2DC09"
HANDOFF_WIFI_UUID = "521A2F57-6252-3ADA-B92C-5AA5C0985059"
PACE_GPU_UUID = "0D93402B-6489-38EA-BDF8-E09EC9EBEB2F"
OWNER_GPU_UUID = "5A912466-D47C-30DE-9C6A-86C09B43E091"
OWNER_WIFI_UUID = "688DAC97-7533-3758-B684-2A6AE8708DDB"
MIRROR_GPU_UUID = "630E8DC1-4AE3-36D9-966B-8880CA9B91BE"
MIRROR_WIFI_UUID = "882E3B4E-FC83-3BD0-AB18-5B63B8B44199"
SPAN_GPU_UUID = "A0129DB0-ABF7-32D7-998E-1B5967D12AAA"
SPAN_WIFI_UUID = "4898E418-A009-3AC9-B65E-CCD1B9CD3938"
PROOF_GPU_UUID = "75E8C558-311A-3C4B-ACF0-D98BCB111483"
PROOF_WIFI_UUID = "662B6196-1873-30B2-BCFF-512DC8070398"
STEP_GPU_UUID = "31EE31BF-9F44-3E0C-B7F6-A43E5695C16E"
STEP_WIFI_UUID = "3006EB83-6B99-3DF1-9980-720DF77B84D9"
BRIDGE_GPU_UUID = "9AE011E5-2D04-3632-9715-5851DC71BD4A"
BRIDGE_WIFI_UUID = "1A697C56-D357-3B5D-A44C-56D6A5404264"
DOCK_GPU_UUID = "01C594DF-438D-3FD0-9759-78DC979387DD"
DOCK_CAMERA_UUID = "17FF7587-FECA-3FDB-8079-425DA75D4FB5"
DOCK_WIFI_UUID = "A4CA2075-A7C1-3F6E-8911-278FCAA4F81F"
ONE_GPU_UUID = "C1FD74E3-B093-3F68-B647-226A8006B44A"
ONE_WIFI_UUID = "E129C607-3299-3954-BD60-E6752FE76A9D"
ONE_STATION_UUID = "6BD453B5-FFDF-38BE-BC05-3A0B828A97C7"
BOARD_CAMERA_UUID = "5450CC83-D72E-3C48-ACB8-29CC284D1DBA"
BOARD_WIFI_UUID = "2E466262-783A-3EDA-A2F0-FE442B88B161"
RECEIPT_UUID = "3B615436-0153-30E1-B071-C36CD7108B0D"
ROLE_UUID = "DC6435F6-FC0C-380E-83DB-2362EE36A09C"
ROLE_KEYS = ("station-roles",)
ROLE_RESULT = "OrchardStationRoleResult"
TYPING_UUID = "E95922D4-AD9A-3F39-AAAC-7D622531AB53"
BOARD_KEYS = ("gp106-board-trial",)
PATH_KEYS = ("gp106-path-trial",)
DRAIN_KEYS = ("gp106-drain-trial",)
LEASE_KEYS = ("gp106-lease-trial",)
PMU_KEYS = ("gp106-host-trial","gp106-sizing-trial","gp106-pmu-trial")
AUDIT_KEYS = ("gp106-audit-trial",)
AUDIT_FAULT = ("OrchardBoardStep","OrchardBoardFault","OrchardBoardTransaction","OrchardBoardCleanup")
PMU_FIELDS = ("OrchardInitBlocks","OrchardCombinedBlocks","OrchardPmuResult")
BOARD_FIELDS = ("OrchardBoardVersion","OrchardBoardImages","OrchardBoardPreOS")
BOARD_UNAVAILABLE = ("shadowed-and-released","no-header-and-released","unrecognized-and-released")
LAYOUT_REFUSALS = ("image-range","image-chain","pci-identity","duplicate-record","duplicate-image",
                   "bit-checksum","image-checksum","bit-missing","bit-format","init-regions",
                   "falcon-table","descriptor","no-devinit","dmem-origin","interface",
                   "primary-offset","version","placement")
LEGACY = "art.lazying.driver.OrchardCamera"
LEGACY_UUID = "AFCE4921-251A-3343-95FF-1F4694AFD502"
WAIT = "waiting-for-local-request"
MAPPED = "host-checked-and-released"
RELEASED = "host-span-checked-and-released"
GPU_KEYS = ("gp106-memory-trial", "gp106-manual-trial")
CAMERA_KEYS = ("front-scene-trial", "passive-preview", "cio2-mapped")
RADIO_KEYS = ("native-wifi-trial", "station-mapped", "station-clock", "fusion")
IDS = ("vendor-id", "device-id", "subsystem-vendor-id", "subsystem-id", "revision-id", "class-code")
IDLE = ("idle", "idle", "locked", "locked")
WHITE = "white indicator GPIO cycled"
STANDBY = "OV7251 standby; SC_REG5 zero"
BARS = "OV7251 vertical bars verified"
EXPOSED = "passive exposure stopped"
ARMED = (WHITE,STANDBY,BARS,"armed")


def require(ok, message):
    if not ok:
        raise ValueError(message)


def marks(keys):
    return {"orchard,"+k: b"\1" for k in keys}


def private_station(loaded):
    # Selector only. drivers() must still verify every module in the triple.
    return any(WIFI in line and ONE_STATION_UUID in line.upper() for line in loaded.splitlines())


def drivers(loaded, inventory_uuid, *, legacy_absent=False, station_video=False, board=False,
            receipt=False, paths=False, roles=False, drain=False, lease=False, pmu=False, audit=False,
            handoff=False, pace=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False, one=False):
    camera = STATION_VIDEO_UUID if station_video else CAMERA_UUID
    radio = BOARD_WIFI_UUID if board else WIFI_UUID
    if board:
        require(station_video, "Board reader requires the station video release")
    # One uses its own firmware clock, not the station rx-v1 survey.
    require(not one or not receipt, "Unexpected standalone clock on peer build")
    if receipt or one:
        require(board, "Receipt survey requires the board build")
        rows=[line for line in loaded.splitlines() if "com.xavier.BigSurfaceHIDDriver" in line]
        require(len(rows)==1 and re.search(r"\bcom\.xavier\.BigSurfaceHIDDriver\s+\(1\.0\.0\)\s+"+
                TYPING_UUID+r"\b",rows[0],re.I), "Missing or ambiguous typing trial")
        radio=RECEIPT_UUID
    require(not paths or receipt or one, "Engine report requires the combined receipt or peer build")
    if roles:
        require(paths, "Role survey requires the combined engine reader")
        radio=ROLE_UUID
    require(not drain or roles, "Power window requires the combined role build")
    gpu = BOARD_GPU_UUID if board else inventory_uuid
    if paths:
        gpu=DRAIN_GPU_UUID if drain else PATH_GPU_UUID
    if board:
        camera=BOARD_CAMERA_UUID
    if lease:
        require(drain and LEASE_CAMERA_UUID and LEASE_WIFI_UUID, "Missing power-aware lease companions")
        gpu,camera,radio=LEASE_GPU_UUID,LEASE_CAMERA_UUID,LEASE_WIFI_UUID
    if pmu:
        require(lease,"PMU survey requires the direct mapper")
        gpu,camera,radio=PMU_GPU_UUID,PMU_CAMERA_UUID,PMU_WIFI_UUID
    if audit:
        require(pmu and AUDIT_CAMERA_UUID and AUDIT_WIFI_UUID, "Missing audit companions")
        gpu,camera,radio=AUDIT_GPU_UUID,AUDIT_CAMERA_UUID,AUDIT_WIFI_UUID
    if handoff:
        require(audit and handoff is True, "Handoff requires the board audit")
        radio=HANDOFF_WIFI_UUID
    if pace:
        require(handoff and pace is True, "Pass timing requires the retained station")
        gpu=PACE_GPU_UUID
    if owner:
        require(pace and owner is True, "Station ownership requires the timed GPU")
        gpu,radio=OWNER_GPU_UUID,OWNER_WIFI_UUID
    if mirror:
        require(owner and mirror is True, "Mirror requires station ownership")
        gpu,radio=MIRROR_GPU_UUID,MIRROR_WIFI_UUID
    if span:
        require(mirror and span is True, "Physical BAR profile requires full-window checks")
        gpu,radio=SPAN_GPU_UUID,SPAN_WIFI_UUID
    if proof:
        require(span and proof is True, "Startup review requires physical station BARs")
        gpu,radio=PROOF_GPU_UUID,PROOF_WIFI_UUID
    if step:
        require(proof and step is True, "Paired defaults require startup review")
        gpu,radio=STEP_GPU_UUID,STEP_WIFI_UUID
    if bridge:
        require(step and bridge is True, "Antenna plan requires paired defaults")
        gpu,radio=BRIDGE_GPU_UUID,BRIDGE_WIFI_UUID
    if dock:
        require(bridge and dock is True, "Dock requires paired radio and board review")
        gpu,camera,radio=DOCK_GPU_UUID,DOCK_CAMERA_UUID,DOCK_WIFI_UUID
    if one:
        require(dock and one is True, "One requires paired roles and the reviewed cameras")
        gpu,radio=ONE_GPU_UUID,ONE_STATION_UUID if private_station(loaded) else ONE_WIFI_UUID
    wanted = {GPU: ("0.1.0",gpu),
              WIFI: ("1.0.0",radio),
              CAMERA: ("0.1.0",camera)}
    found = set()
    for line in loaded.splitlines():
        if "art.lazying.driver.Orchard" not in line and "brainworks.driver.Marvell" not in line:
            continue
        m = re.search(r"\b((?:art\.lazying\.driver\.Orchard|brainworks\.driver\.Marvell)\w+)"
                      r"\s+\(([^)]+)\)\s+([\da-fA-F-]{36})\b", line)
        # The AuxKC can load this exact older module even if the marked
        # CIO2 device matched only FrontVideo. Never accept a service or client.
        if m and m[1]==LEGACY and legacy_absent is True:
            require(re.fullmatch(r"\s*\d+\s+0\s+(?:0x[0-9a-fA-F]+\s+){3}",line[:m.start()]),
                    "Legacy module is referenced or cannot be identified")
            wanted[LEGACY]=("0.1.0",LEGACY_UUID)
        require(m and m[1] not in found and wanted.get(m[1]) == (m[2],m[3].upper()),
                "Unexpected or duplicate trial driver")
        found.add(m[1])
    require(found == wanted.keys(), "Need all three pinned fusion drivers")
    return LEGACY in found


def no_legacy_service(registry):
    return all(registry("-c",kind,1)==[] for kind in ("OrchardCamera","OrchardCameraUserClient"))


def receipt_cover(registry):
    from typing_status import CLASS, status
    require(status(registry("-c",CLASS,1))[0]==0, "The trial keyboard did not confirm typing protection")


UNKNOWN_PROFILE = "Combined trial"


def profile_name(data):
    """Name only a confirmed combined observation, never the mounted volume."""
    flag=data.get("station_video",False)
    phase=data.get("fusion_trial")
    if (phase not in ("waiting","manual") or type(flag) is not bool or
            (phase=="waiting" and data.get("fusion_next")!="identify")):
        return UNKNOWN_PROFILE
    if "fusion_pmu" in data and (data["fusion_pmu"] is not True or "fusion_lease" not in data):
        return UNKNOWN_PROFILE
    if "fusion_audit" in data and (data["fusion_audit"] is not True or "fusion_pmu" not in data):
        return UNKNOWN_PROFILE
    if "fusion_handoff" in data and (data["fusion_handoff"] is not True or "fusion_audit" not in data):
        return UNKNOWN_PROFILE
    if "fusion_pace" in data and (data["fusion_pace"] is not True or "fusion_handoff" not in data):
        return UNKNOWN_PROFILE
    if "fusion_owner" in data and (data["fusion_owner"] is not True or "fusion_pace" not in data):
        return UNKNOWN_PROFILE
    if "fusion_private_station" in data and (data["fusion_private_station"] is not True or
                                             data.get("fusion_one") is not True):
        return UNKNOWN_PROFILE
    if ("fusion_one" in data or "fusion_peer" in data) and (
            data.get("fusion_one") is not True or data.get("fusion_peer") is not True or
            "fusion_dock" not in data):
        return UNKNOWN_PROFILE
    if "fusion_dock" in data and (data["fusion_dock"] is not True or "fusion_bridge" not in data):
        return UNKNOWN_PROFILE
    if "fusion_bridge" in data and (data["fusion_bridge"] is not True or "fusion_step" not in data):
        return UNKNOWN_PROFILE
    if "fusion_step" in data and (data["fusion_step"] is not True or "fusion_proof" not in data):
        return UNKNOWN_PROFILE
    if "fusion_proof" in data and (data["fusion_proof"] is not True or "fusion_span" not in data):
        return UNKNOWN_PROFILE
    if "fusion_span" in data and (data["fusion_span"] is not True or "fusion_mirror" not in data):
        return UNKNOWN_PROFILE
    if "fusion_mirror" in data and (data["fusion_mirror"] is not True or "fusion_owner" not in data):
        return UNKNOWN_PROFILE
    if "fusion_station_only" in data and (data["fusion_station_only"] is not True or
            not data.get("fusion_audit") or phase!="manual" or data.get("fusion_next") in
            ("identify","map-and-release","inspect-engines","inspect-board")):
        return UNKNOWN_PROFILE
    if "fusion_lease" in data:
        clock_ok=("fusion_receipt" not in data if data.get("fusion_one") else data.get("fusion_receipt") is True)
        if flag and clock_ok and all(data.get("fusion_"+k) is True for k in ("board","paths","roles","drain","lease")):
            if data.get("fusion_audit"):
                if data.get("fusion_owner"):
                    if data.get("fusion_span"):
                        if data.get("fusion_step"):
                            if data.get("fusion_dock"):
                                return "one.cfg" if data.get("fusion_one") else "dock.cfg"
                            return "bridge.cfg" if data.get("fusion_bridge") else "step.cfg"
                        return "proof.cfg" if data.get("fusion_proof") else "span.cfg"
                    return "mirror.cfg" if data.get("fusion_mirror") else "owner.cfg"
                if data.get("fusion_pace"):
                    return "pace.cfg"
                return "link.cfg" if data.get("fusion_handoff") else "audit.cfg"
            return "next.cfg" if data.get("fusion_pmu") else "go.cfg"
        return UNKNOWN_PROFILE
    return "all.cfg" if flag else "fusion.cfg"


def automatic_profile(data):
    if "auto_station_family" in data:
        return "private channel observer"
    variants = [name for name, key in DESKTOP_MARKERS.items() if key in data]
    if "auto_late" in data or variants:
        keys = ("auto_peer", "auto_ready", "auto_share", "auto_wireless", "auto_home36",
                "auto_map", "auto_policy", "auto_passive", "auto_late")
        if len(variants) > 1 or not all(data.get(key) is True for key in keys):
            return "private channel observer"
        if not variants:
            return "run.cfg"
        name, = variants
        return name if data[DESKTOP_MARKERS[name]] is True else "private channel observer"
    if "auto_share" in data or "auto_ready" in data or "auto_peer" in data:
        keys = ("auto_share", "auto_wireless", "auto_home36", "auto_map", "auto_policy", "auto_passive")
        if not all(data.get(k) is True for k in keys):
            return "private channel observer"
        if "auto_peer" in data:
            return ("peer.cfg" if data["auto_peer"] is True and data.get("auto_ready") is True
                    else "private channel observer")
        if "auto_ready" in data:
            return "ready.cfg" if data["auto_ready"] is True else "private channel observer"
        return "share.cfg"
    if "auto_home36" in data or "auto_wireless" in data:
        if all(data.get(k) is True for k in ("auto_home36", "auto_map", "auto_policy", "auto_passive")):
            if "auto_wireless" in data:
                return "wifi.cfg" if data["auto_wireless"] is True else "private channel observer"
            return "home.cfg"
        return "private channel observer"
    if data.get("auto_map") is True:
        if data.get("auto_policy") is True and data.get("auto_passive") is True:
            return "clock.cfg"
        return "private channel observer"
    if data.get("auto_policy") is True and data.get("auto_passive") is True:
        return "sync.cfg"
    return "plus.cfg" if data.get("auto_passive") is True else "auto.cfg"


def station_label(data):
    """A loaded binary can identify a family before it can authorize a request."""
    family = data.get("auto_station_family")
    if family == "mesh.cfg":
        return "Mesh/HCI drivers"
    if family == "run.cfg" or family in DESKTOP_VARIANTS:
        return family + " driver"
    return automatic_profile(data)


def wifi_status(data):
    """Distinguish independent startup from a manual handoff. Neither proves connectivity."""
    if data.get("fusion_trial") == "auto":
        # A binary UUID alone cannot distinguish a codeless USB variant.
        label = station_label(data)
        if label in ("start.cfg", "start.cfg driver"):
            label = "Start family drivers (Start/Combo/Twin/Port/Host)"
        if data.get("marvell_interface_published") is True and data.get("fusion_station"):
            return label + ": native station published. Link and traffic need separate checks."
        step = data.get("auto_start_check")
        return (label + ": AC station startup: " + str(data.get("auto_radio", "unconfirmed"))
                + (f" ({step})" if step else ""))
    if data.get("fusion_trial")=="stopped":
        return "Stopped for this boot. No radio or GPU requests."
    if (data.get("fusion_trial")=="unconfirmed" and data.get("fusion_gpio_fault") in ("front","rear")
            and data.get("marvell_interface_published") is True):
        return "Marvell port published; camera GPIO check failed. No radio request or traffic test."
    step=data.get("fusion_next")
    name=profile_name(data)
    label=name+": "
    if name==UNKNOWN_PROFILE or not isinstance(step,str) or not step:
        return label+"device state unconfirmed. No radio request."
    if name in ("audit.cfg","link.cfg","pace.cfg","owner.cfg","mirror.cfg","span.cfg","proof.cfg","step.cfg","bridge.cfg","dock.cfg","one.cfg") and step=="identify" and data.get("fusion_trial")=="waiting":
        return label+"Wi-Fi off. Choose station-only before any GTX check to skip GPU access this boot."
    if step in ("identify","map-and-release","inspect-engines","inspect-board"):
        return label+"built-in Wi-Fi waiting for GTX checks. Normal macOS starts Wi-Fi automatically."
    if step in ("map-camera","seal-camera","seal-expired","ir-pulse","ir-standby","ir-pattern","ir-still"):
        return label+"built-in Wi-Fi off until the camera phase is closed."
    if step in ("map-radio","attach","start"):
        return label+"radio not started. Manual phase: "+step+"."
    if step=="measure-clock":
        return label+"station published. Link and traffic need separate checks."
    return label+"unknown phase. No radio request."


def camera_status(data):
    """Describe the gated transport, never offer it as a normal video source."""
    if data.get("fusion_trial") == "auto":
        if (data.get("macos_build") == "24G720" and data.get("auto_video") in ("rgb-ready", "rgb-on-demand")
                and type(data.get("auto_camera")) is int and 0 < data["auto_camera"] < 1 << 64):
            policy = "Passive IR requires local approval." if data.get("auto_passive") is True else "IR locked."
            return "Auto: front and rear color video on demand, independent of Wi-Fi. " + policy
        return "Auto: independent camera driver not confirmed."
    step = data.get("fusion_next")
    if data.get("fusion_trial")=="stopped":
        return "Camera testing stopped for this boot."
    fault=data.get("fusion_gpio_fault")
    if data.get("fusion_trial")=="unconfirmed" and fault in ("front","rear"):
        return fault.capitalize()+" camera GPIO check failed before streaming. Device tests paused."
    name=profile_name(data)
    label=name+": "
    if data.get("macos_build") == "24G720" and name!=UNKNOWN_PROFILE:
        if (data.get("fusion_trial") == "waiting" and step == "identify") or (
                data.get("fusion_trial") == "manual" and step in ("map-and-release", "inspect-engines", "inspect-board")):
            return label+"mapped camera driver present. Camera and IR locked during GTX checks."
        if data.get("fusion_trial") == "manual" and isinstance(step, str):
            if step in ("map-radio", "attach", "start", "measure-clock"):
                if data.get("station_video") is True:
                    if step=="measure-clock" and data.get("color_ready") is True:
                        return label+"Color stream access enabled. IR sealed. No camera opened."
                    return label+"Camera sealed during station startup; color handoff not confirmed."
                return label+"camera sealed until next boot. No video or IR preview."
            detail = {
                "map-camera": "camera memory not checked; sensors locked",
                "ir-pulse": "camera memory released; IR idle",
                "ir-standby": "white indicator cycle reported; physical check required",
                "ir-pattern": "OV7251 standby reported; no pattern yet",
                "ir-still": "OV7251 pattern verified; no passive image confirmed",
                "seal-camera": "passive exposure stopped; image quality not verified",
                "seal-expired": "unused IR approval expired; camera closure not confirmed",
            }.get(step)
            if detail:
                return label+detail+". No continuous IR video."
    return label+"camera state unconfirmed. Do not open a preview."


def role_note(result,initial=None):
    require(type(result) is int and result in (1,2), "Unconfirmed firmware role readback")
    if initial is not None:
        require(type(initial) is int and initial in (1,2) and result==1,"Inconsistent radio address history")
        if initial==2:
            return "Firmware addresses: shared at startup, distinct after readback. No AWDL or AirDrop proof."
    detail="distinct at startup" if result==1 else "shared at startup; no separate peer identity"
    return "Firmware addresses: "+detail+". No AWDL or AirDrop proof."


def roles_match(enabled, result, card, *, dock=False, initial=None):
    if dock is True:
        if (type(initial) is not int or initial not in (1,2) or result!=1 or
                type(card.get("OrchardInitialRoles")) is not int or card["OrchardInitialRoles"]!=initial):
            return False
    elif dock is not False or initial is not None or "OrchardInitialRoles" in card:
        return False
    if enabled is False:
        return result is None and ROLE_RESULT not in card
    return (enabled is True and type(result) is int and result in (1,2) and
            type(card.get(ROLE_RESULT)) is int and card[ROLE_RESULT]==result)


def station_matches(data, nodes):
    """Only for read-only station reports; not authority for a login or firmware action."""
    ident=data.get("fusion_station")
    if ("fusion_initial_roles" in data) != (data.get("fusion_dock") is True):
        return False
    automatic = (data.get("fusion_trial")=="auto" and data.get("macos_build")=="24G720" and
                 "fusion_next" not in data and data.get("auto_radio")=="initializing" and
                 data.get("fusion_roles") is True and data.get("fusion_dock") is True and
                 len(nodes)==1 and isinstance(nodes[0],dict) and
                 nodes[0].get("CFBundleIdentifier")==WIFI and
                 "OrchardNoticeError" not in nodes[0] and "OrchardStationStopped" not in nodes[0] and
                 nodes[0].get("OrchardBootPolicy")=="independent-ac-v1" and
                 nodes[0].get("OrchardBootStage")=="initializing")
    return ((automatic or (data.get("fusion_trial")=="manual" and data.get("fusion_next")=="measure-clock")) and
            data.get("marvell_interface_published") is True and type(ident) is int and
            0<ident<1<<64 and len(nodes)==1 and isinstance(nodes[0],dict) and
            type(nodes[0].get("IORegistryEntryID")) is int and nodes[0]["IORegistryEntryID"]==ident and
            nodes[0].get("IOPCIUseDeviceMapper") is True and
            nodes[0].get("OrchardStationMapper")=="device-v1" and
            roles_match(data.get("fusion_roles",False),data.get("fusion_role_result"),nodes[0],
                        dock=data.get("fusion_dock",False),initial=data.get("fusion_initial_roles")))


def device(node, bdf, ids, keys, kind, bundle):
    require(isinstance(node,dict) and node.get("IOObjectClass") == "IOPCIDevice" and
            node.get("pcidebug") == bdf and
            all(node.get(k)==v.to_bytes(4,"little") for k,v in zip(IDS,ids)) and
            {k:v for k,v in node.items() if k.startswith("orchard,")} == marks(keys),
            "Wrong endpoint or marker for "+kind)
    children = [c for c in node["IORegistryEntryChildren"] if c.get("IOObjectClass")==kind]
    require(len(children)==1 and children[0].get("CFBundleIdentifier")==bundle, "Missing or duplicate "+kind)
    return children[0]


def extension_review(row, value):
    """Only categorical evidence from a rejected multi-bank NVIDIA image."""
    require(row.get("bridge") is True and row.get("extension_kind")==0x9c and
            row.get("board")=="unrecognized-and-released" and type(value) is int and
            0<value<0x2000 and (value&0xc0) and value&3!=3 and value&0x1800!=0x1000,
            "Unexpected extension review")
    # Different from the non-primary device unless also classed 'other'.
    require((value&0xc)==0xc or value&0x200, "Inconsistent bank identity")
    require((value&0xff)!=0x9c or value&0x600, "No conflicting bank")
    require(not (value&0x100 and (value&0xff)==0x80 and not value&0x400),
            "Zero trailer cannot be a conflict")
    if row.get("layout_refusal") in ("extension-version-match","extension-unverified"):
        require(value&0x800 and bool(value&0x1000)==(row["layout_refusal"]=="extension-version-match"),
                "Inconsistent version evidence")
    return value


def board_stage(node, phase):
    """Match QualificationReport.h: only a clear DEVINIT marker admits a board check."""
    status=node["OrchardBoardState"]
    if phase=="released" and node["OrchardCapacityState"]=="init-needed-and-released":
        if status=="layout-checked-and-released":
            version,count,preos=(node.get(k) for k in BOARD_FIELDS)
            require(type(version) is int and 0<version<0xffffffff and
                    type(count) is int and 0<count<=8 and type(preos) is bool, "Partial board layout")
        else:
            require(not any(k in node for k in BOARD_FIELDS) and status in (WAIT,*BOARD_UNAVAILABLE),
                    "Unconfirmed board reader release")
        return "inspect-board" if status==WAIT else "released"
    expected="not-applicable" if phase=="released" else "awaiting-inventory"
    require(status==expected and not any(k in node for k in BOARD_FIELDS), "Unexpected board report")
    return phase


def pmu_report(node):
    """Interpret the compact summaries in BootLimits.h and PmuReport.h, not raw registers."""
    def number(key):
        value=node.get(key)
        require(type(value) is int and 0<value<1<<32,"Missing or invalid "+key)
        return value

    init=number("OrchardInitBlocks")
    i,d=init>>16,init&65535
    require(2<=i<=256 and 1<=d<=256,"Invalid DEVINIT requirements")
    if node["OrchardBoardPreOS"] is True:
        both=number("OrchardCombinedBlocks")
        require(i<=both>>16<=256 and d<=both&65535<=256,"Invalid combined requirements")
        i,d=both>>16,both&65535
    else:
        require(node["OrchardBoardPreOS"] is False and "OrchardCombinedBlocks" not in node,
                "Unexpected PRE_OS requirements")
    word=number("OrchardPmuResult")
    state,imem,dmem=word>>28,(word>>16)&511,word&511
    require(not word&0x0e00fe00,"Unexpected PMU bits")
    if state in (1,2):
        require(not (imem or dmem),"Unexpected sizes on reset or occupied PMU")
        return "reset" if state==1 else "occupied"
    fits=imem>=i and dmem>=d
    require(imem and dmem and state==(4 if fits else 3),"Contradictory PMU result")
    return "fits" if fits else "insufficient"


TRAILER_FIELDS = ("OrchardTrailerInit","OrchardTrailerCombined","OrchardTrailerPower")


def trailer_report(row, values):
    """Sizing only: no image approval, even if the memory would fit."""
    require(row.get("dock") is True and row.get("board")=="unrecognized-and-released" and
            row.get("layout_refusal")=="extension-version-match" and
            row.get("extension_kind")==0x9c and row.get("extension_review")==0x1b90 and
            type(values) in (tuple,list) and len(values)==3 and
            all(type(n) is int for n in values), "Unexpected trailer estimate")
    init,both,power=values
    node={"OrchardInitBlocks":init,"OrchardBoardPreOS":bool(both),"OrchardPmuResult":power}
    if both:
        node["OrchardCombinedBlocks"]=both
    return pmu_report(node)


def stage_gpu(ports, bdf, node, *, board=False, pmu=False, audit=False):
    from orchard_postboot import aperture_state
    from check_gpu import verified_inventory, SUCCESS
    status = aperture_state(ports,bdf)
    size = node["OrchardCapacityState"]
    memory = node["OrchardTrainingMemoryState"]
    values = ("OrchardCopyMask","OrchardUnsharedMask","OrchardVRAMMiB","OrchardAddressableMiB")
    retired=audit and status["state"]=="unused-and-retired"
    if status["state"]==WAIT or retired:
        require(size=="awaiting-memory" and memory=="awaiting-identity" and
                not any(k in node for k in (*values,"OrchardTrainingMemoryStatus","OrchardBAR0Check",
                    "OrchardPCICommand","OrchardPCIDState","OrchardBoot0","OrchardDecodeEnableIssued",
                    "OrchardDecodeRestored")), "GTX identity already attempted")
        return "retired" if retired else "identify"
    require(status["silicon_verified"] and node.get("OrchardBAR0Check")=="physical-confirmed",
            "GTX PCI state or identity not confirmed")
    if memory==WAIT:
        require(size=="awaiting-memory" and "OrchardTrainingMemoryStatus" not in node and
                not any(k in node for k in values), "Partial GTX mapping")
        return "map-and-release"
    code = node.get("OrchardTrainingMemoryStatus")
    require(memory==SUCCESS and type(code) is int and code==0, "GTX memory not released")
    if size==WAIT:
        require(not any(k in node for k in values), "Partial inventory")
        return "inspect-engines"
    require(verified_inventory(node,board=board,pmu=pmu,audit=audit), "GTX inventory not released")
    return "released"


def camera_gpio_fault(nodes):
    """Bounded explanation only; never make a failed trial eligible for requests."""
    if len(nodes)!=1:
        return None
    try:
        cam=device(nodes[0],"0:20:3",(0x8086,0x9d32,0x8086,0x7270,1,0x048000),
                   CAMERA_KEYS+STATION_KEYS,"OrchardFrontVideo",CAMERA)
        if cam.get("OrchardCameraMapState")!="rgb-ready":
            return None
        common=("GPIO provider unavailable","GPIO resource mismatch","GPIO page unavailable",
                "GPIO page protection","GPIO page mismatch","GPIO resource changed","GPIO provider changed")
        for side,legacy in (("front","GPIO not idle"),("rear","rear GPIO not idle")):
            pins=tuple(side+" "+pin+" not idle" for pin in ("reset","clock","indicator"))
            if cam.get(side.capitalize()+"CaptureStatus") in (legacy,*common,*pins):
                return side
    except (KeyError,ValueError,TypeError,AttributeError):
        pass
    return None


def check_camera(cam, *, audit=False, passive=False):
    numbers = {"FrontSceneABI":1,"RearSceneABI":1,"InfraredPreviewABI":1,
               "RearContinuousRate":24,"FrontContinuousRate":24,"FrontSceneWarmup":3,"FrontBurstCount":4}
    require(all(type(cam.get(k)) is int and cam[k]==v for k,v in numbers.items()) and
            all(cam.get(k) is True for k in ("IOPCIUseDeviceMapper","FrontNativeField","FrontPackedField"))
            and cam.get("FrontField")=="full" and
            all(cam.get(k) in ("idle","stream stopped") for k in ("FrontCaptureStatus","RearCaptureStatus")),
            "Busy or mismatched camera")
    ir = tuple(cam["Infrared"+key+"Status"] for key in ("Light","ID","Pattern","Preview"))
    if "InfraredPreviewDeadlineUS" in cam or ir[-1]=="armed":
        until=cam.get("InfraredPreviewDeadlineUS")
        allowed = (passive and not audit and cam.get("OrchardInfraredPolicy")=="passive-once-v1" and
                   cam.get("OrchardBootPolicy")=="independent-video-v1" and cam["OrchardCameraMapState"]=="rgb-ready")
        require((allowed or (not passive and audit and cam["OrchardCameraMapState"]==MAPPED)) and ir==ARMED and
                type(until) is int and 0<until<1<<64, "Unconfirmed IR approval")
    return ir


def uptime_us():
    # Same clock as ir-still. Python's monotonic epoch can be process-relative.
    try:
        return time.clock_gettime_ns(time.CLOCK_UPTIME_RAW)//1000
    except (AttributeError,OSError,ValueError) as exc:
        raise ValueError("Raw uptime unavailable; cannot confirm IR expiry") from exc


def trial(loaded, ports, bdf, cameras, radios, *, legacy_absent=False):
    result,card=_matched(loaded,ports,bdf,cameras,radios,legacy_absent=legacy_absent)
    if card is not None and ROLE_RESULT in card:
        value=card[ROLE_RESULT]
        require(result.get("roles") and type(value) is int and value in (1,2), "Unexpected role readback")
        result["role_result"]=value
        if result.get("dock"):
            initial=card.get("OrchardInitialRoles")
            require(value==1 and type(initial) is int and initial in (1,2),
                    "Missing paired station address confirmation")
            result["initial_roles"]=initial
    if card is not None and "OrchardInitialRoles" in card:
        require("initial_roles" in result,"Unexpected initial station address report")
    if card is not None:
        key="OrchardPeerFirmwareBit15"
        if result.get("one") and "role_result" in result:
            hint=card.get(key)
            require(type(hint) is int and hint in (0,1,2),"Missing peer capability report")
            result["peer_hint"]=hint
        else:
            require(key not in card,"Unexpected peer capability report")
    return result


def rejected_station(loaded, ports, bdf, cameras, radios, *, legacy_absent=False):
    """Postmortem only. Never return a row usable by next_steps."""
    row,card=_matched(loaded,ports,bdf,cameras,radios,legacy_absent=legacy_absent)
    require(row.get("span") and row.get("roles") and row["gpu"] in ("released","retired") and
            row["camera"]=="sealed" and row["radio"]==RELEASED and card is not None and
            card.get("IOPCIUseDeviceMapper") is True and card.get("OrchardStationMapper")=="device-v1" and
            card.get("OrchardNativeController") is True and "OrchardNativePort" not in card and
            type(card.get(ROLE_RESULT)) is int and card[ROLE_RESULT]==3,
            "No terminal station rejection")
    report={k:row[k] for k in ("generation","controller","one","footprint","dock","trailer","bridge","step","proof","board","layout","layout_refusal",
                               "extension_kind","extension_review","pmu_result","mapper_check") if k in row}
    if "OrchardStartupBoundary" in card:
        require(row.get("proof"),"Unexpected startup boundary")
        report["boundary"]=card["OrchardStartupBoundary"]
    return report


def _matched(loaded, ports, bdf, cameras, radios, *, legacy_absent):
    from orchard_postboot import INVENTORY_UUID, recorded_gtx
    from check_gpu import aperture_policy, path_summary, verified_inventory
    require(len(cameras)==len(radios)==1, "Require the combined camera and radio")
    station_video = "orchard,station-video" in cameras[0]
    gpu = recorded_gtx(ports,bdf)
    board = isinstance(gpu,dict) and "orchard,gp106-board-trial" in gpu
    paths = isinstance(gpu,dict) and "orchard,gp106-path-trial" in gpu
    drain = isinstance(gpu,dict) and "orchard,gp106-drain-trial" in gpu
    lease = isinstance(gpu,dict) and "orchard,gp106-lease-trial" in gpu
    pmu = isinstance(gpu,dict) and "orchard,gp106-pmu-trial" in gpu
    audit = isinstance(gpu,dict) and "orchard,gp106-audit-trial" in gpu
    gpu_keys = GPU_KEYS+(BOARD_KEYS if board else ())+(PATH_KEYS if paths else ())+(DRAIN_KEYS if drain else ())
    if lease:
        gpu_keys+=LEASE_KEYS
    if pmu:
        gpu_keys+=PMU_KEYS
    if audit:
        gpu_keys+=AUDIT_KEYS
    g = device(gpu,"2:0:0",(0x10de,0x1c20,0x1414,0x24,0xa1,0x030200),
               gpu_keys,"OrchardGP106Qualification",GPU)
    policy=aperture_policy(board,pmu,audit)
    pace="OrchardBoardBudget" in g
    require(not pace or g["OrchardBoardBudget"]=="two-passes-v1", "Unknown board timing")
    require(policy and g.get("OrchardAperturePolicy")==policy and not set(AUDIT_FAULT) & g.keys() and
            (board or not any(k.startswith("OrchardBoard") for k in g)), "Wrong GPU policy or report")
    c,w = cameras[0],radios[0]
    cam = device(c,"0:20:3",(0x8086,0x9d32,0x8086,0x7270,1,0x048000),
               CAMERA_KEYS+(STATION_KEYS if station_video else ()),"OrchardFrontVideo",CAMERA)
    attached = "orchard,native-wifi-ready" in w
    roles = "orchard,station-roles" in w
    one=g.get("OrchardLayoutPolicy")=="one-v9"
    keys = RADIO_KEYS+(ROLE_KEYS if roles else ())+(("peer-home",) if one else ())
    if attached:
        keys+=("native-wifi-ready",)
    gate = device(w,"1:0:0",(0x11ab,0x2b38,7,0x045e,0,0x020000),keys,"OrchardNativeGate",WIFI)
    receipt="OrchardStationReceipt" in gate
    require(not receipt or gate["OrchardStationReceipt"]=="rx-v1", "Unexpected receipt format")
    dock=one or g.get("OrchardLayoutPolicy")=="dock-v8"
    bridge=dock or g.get("OrchardLayoutPolicy")=="bridge-v7"
    step=bridge or g.get("OrchardLayoutPolicy")=="step-v6"
    proof=step or g.get("OrchardLayoutPolicy")=="proof-v5"
    role_version="local-v1" if dock else "readback-v4" if bridge else "readback-v3" if step else "readback-v2" if proof else "readback-v1"
    if one:
        role_version="peer-home-v1"
    require(("OrchardStationRoles" in gate)==roles and
            (not roles or gate["OrchardStationRoles"]==role_version) and ROLE_RESULT not in gate,
            "Unexpected station role policy")
    handoff="OrchardRadioHandoff" in gate
    owner="OrchardLayoutPolicy" in g
    span=proof or g.get("OrchardLayoutPolicy")=="span-v4"
    mirror=span or g.get("OrchardLayoutPolicy")=="mirror-v3"
    require(not owner or mirror or g["OrchardLayoutPolicy"]=="directory-v2", "Unknown layout reader")
    policy="span-v4" if span else "selection-v3" if mirror else "owner-v2" if owner else "lease-v1"
    require(not handoff or gate["OrchardRadioHandoff"]==policy, "Unknown mapper handoff")
    passive=drivers(loaded, INVENTORY_UUID, legacy_absent=legacy_absent, station_video=station_video,
                    board=board, receipt=receipt, paths=paths, roles=roles, drain=drain, lease=lease,
                    pmu=pmu,audit=audit,handoff=handoff,pace=pace,owner=owner,mirror=mirror,span=span,proof=proof,step=step,bridge=bridge,dock=dock,one=one)
    engine_paths=path_summary(g,paths=paths,drain=drain,pmu=pmu,audit=audit)
    require(gate.get("OrchardNativeRevision")=="binding-18" and gate.get("IOPCIUseDeviceMapper") is True and
            gate.get("OrchardNativeState")==("matching" if attached else "waiting") and
            "OrchardClassMismatch" not in gate, "Unexpected fusion gate")
    cm,wm = cam["OrchardCameraMapState"],gate["OrchardRadioMapState"]
    for node,state in ((c,cm),(w,wm)):
        if state==WAIT:
            require(node.get("iommu-selection")==bytes(4) and not {"iommu-parent","IOPCIUseDeviceMapper"} &
                    node.keys(), "Preexisting camera or radio mapping")
    require(len(c["IORegistryEntryChildren"])==1 and
            len(w["IORegistryEntryChildren"])==1+int(attached), "Competing camera or radio driver")
    ids = [n["IORegistryEntryID"] for n in (ports[0],gpu,g,c,cam,w,gate)]
    require(all(type(v) is int and 0<v<1<<64 for v in ids) and len(set(ids))==len(ids),
            "Invalid driver lifetimes")
    tag = sha256(b"".join(v.to_bytes(8,"little") for v in ids)).hexdigest()
    result = {"generation":tag,"passive_legacy":passive,"gpu":stage_gpu(ports,bdf,g,board=board,pmu=pmu,audit=audit),
              "inventory":g["OrchardCapacityState"],"camera":cm,"ir":check_camera(cam,audit=audit and station_video),
              "radio":wm,"attached":attached}
    if result["ir"]==ARMED:
        result["ir_deadline"]=cam["InfraredPreviewDeadlineUS"]
    if station_video:
        result["station_video"]=True
    if receipt:
        result["receipt"]=True
    if roles:
        result["roles"]=True
    if drain:
        result["drain"]=True
    if lease:
        require(g.get("OrchardDomainPolicy")==("direct-survey-v1" if pmu else "direct-retain-v1"),
                "Wrong mapper lifetime policy")
        if result["gpu"] in ("identify","map-and-release","retired"):
            require("OrchardMapperCheck" not in g, "Premature mapper report")
        else:
            require(g.get("OrchardMapperCheck") in ("registered","private"), "Unconfirmed device mapper")
            result["mapper_check"]=g["OrchardMapperCheck"]
        result["lease"]=True
    else:
        require(not {"OrchardDomainPolicy","OrchardMapperCheck"} & g.keys(), "Unexpected mapper report")
    if pmu:
        result["pmu"]=True
    if audit:
        result["audit"]=True
    if handoff:
        result["handoff"]=True
    if pace:
        result["pace"]=True
    if owner:
        result["owner"]=True
    if mirror:
        result["mirror"]=True
    if span:
        result["span"]=True
    if proof:
        result["proof"]=True
    if step:
        result["step"]=True
    if bridge:
        result["bridge"]=True
    if dock:
        result["dock"]=True
    if one:
        result["one"]=True
        if private_station(loaded):
            result["private_station"]=True
    refusal=owner and g.get("OrchardBoardState")=="unrecognized-and-released"
    require(("OrchardLayoutRefusal" in g)==refusal, "Unexpected layout refusal state")
    if "OrchardExtensionKind" in g:
        kind=g["OrchardExtensionKind"]
        require(proof and refusal and type(kind) is int and 64<=kind<=255 and
                kind&3!=3 and kind&63!=0x15, "Unexpected extension evidence")
        result["extension_kind"]=kind
    if refusal:
        reasons=LAYOUT_REFUSALS
        if mirror:
            reasons=tuple(r for r in reasons if r!="duplicate-image")+("conflicting-primary","conflicting-extension")
        if span:
            reasons=tuple(r for r in reasons if r!="pci-identity")+(
                "primary-device","primary-class","efi-list","efi-device","efi-class",
                "extension-device","extension-class","aux-device","aux-class")
        if "extension_kind" in result:
            reasons+=("extension-unverified",)
        if step and result.get("extension_kind")==0x9c:
            reasons+=("extension-version-match",) if bridge else ("extension-chain","extension-version-match")
        require(g["OrchardLayoutRefusal"] in reasons, "Unknown board layout check")
        result["layout_refusal"]=g["OrchardLayoutRefusal"]
    if pmu and "mapper_check" in result:
        require(g.get("OrchardHostMapping")=="twelve-direct-and-released","Incomplete host survey")
    else:
        require("OrchardHostMapping" not in g,"Unexpected host survey")
    if paths:
        result["paths"]=True
        if engine_paths is not None:
            result["engine_paths"]=engine_paths
    if board:
        result["gpu"]=board_stage(g,result["gpu"])
        result["board"]=g["OrchardBoardState"]
        if result["board"]=="layout-checked-and-released":
            result["layout"]=tuple(g[k] for k in BOARD_FIELDS)
    if "OrchardExtensionReview" in g:
        result["extension_review"]=extension_review(result,g["OrchardExtensionReview"])
    if any(k in g for k in TRAILER_FIELDS):
        result["trailer"]=tuple(g.get(k) for k in TRAILER_FIELDS)
        result["trailer_status"]=trailer_report(result,result["trailer"])
    import board_footprint
    if any(k in g for k in board_footprint.FIELDS+(board_footprint.FINGERPRINT,)):
        board_footprint.fingerprint(g)
        require("OrchardPmuGeometry" not in g or type(g["OrchardPmuGeometry"]) is int,
                "Invalid raw PMU reading")
        result["footprint"]=board_footprint.validate(result,tuple(g.get(k) for k in board_footprint.FIELDS))
    elif result.get("one") and result.get("extension_review")==0x1b90 and result.get("layout_refusal")=="extension-version-match":
        raise ValueError("Missing independent footprint")
    if pmu and "layout" in result:
        result["pmu_result"]=pmu_report(g)
    else:
        require(not any(k in g for k in PMU_FIELDS), "Unexpected PMU summary")
    if result["gpu"] == "released":
        result["inventory_result"] = verified_inventory(g,board=board,pmu=pmu,audit=audit)
    if attached:
        if owner:
            require(w.get("IOPCIUseDeviceMapper") is True and "iommu-parent" in w,
                    "Missing station owner mapper")
        if mirror:
            require(w.get("iommu-selection",bytes(4)) in (bytes(4),bytes.fromhex("11 00 00 00")),
                    "Unexpected live station selection")
        siblings = [n for n in w["IORegistryEntryChildren"] if n.get("IOObjectClass")=="MarvellW8897Controller"]
        require(len(siblings)==1 and siblings[0].get("CFBundleIdentifier")==WIFI,
                "Missing or competing controller")
        identity = siblings[0].get("IORegistryEntryID")
        require(type(identity) is int and 0<identity<1<<64 and identity not in ids,
                "Invalid controller lifetime")
        result["controller"]=identity
        return result,siblings[0]
    return result,None


def next_steps(row, controllers):
    """Determine which single manual request is admissible. Never perform it."""
    from trial_devices import idle_controller, completed
    require(isinstance(controllers,list) and len(controllers)==int(row["attached"]), "Controller changed")
    cam,radio,ir = row["camera"],row["radio"],row["ir"]
    require(("ir_deadline" in row)==(ir==ARMED), "Inconsistent IR deadline")
    ready=cam=="rgb-ready"
    if ready:
        require(row.get("station_video") is True and radio==RELEASED and controllers,
                "Station video requires a released radio and active controller")
    if cam!="sealed" and not ready:
        require(radio==WAIT and not controllers, "Radio must wait for camera release")
    retired=row["gpu"]=="retired"
    if retired:
        require(row.get("audit") is True and row.get("pmu") is True and
                row.get("inventory")=="awaiting-memory" and row.get("board")=="awaiting-inventory" and
                not {"inventory_result","mapper_check","pmu_result","engine_paths","layout"} & row.keys(),
                "GPU retirement is not an unused owner")
    if cam==WAIT:
        require(ir==IDLE, "Premature sensor access")
        if row["gpu"]=="identify" and row.get("audit") is True:
            return ("identify","station-only")
        return ("map-camera",) if retired or row["gpu"]=="released" else (row["gpu"],)
    require(retired or row["gpu"]=="released", "GTX still in use")
    if cam==MAPPED:
        if ir==ARMED:
            until=row["ir_deadline"]
            require(row.get("audit") is True and row.get("station_video") is True and
                    type(until) is int and 0<until<=uptime_us()<(1<<64)-1,
                    "IR approval not confirmed expired. No request.")
            return ("seal-expired",)
        if ir==IDLE:
            return "ir-pulse","seal-camera"
        if ir==(WHITE,"idle","locked","locked"):
            return ("ir-standby",)
        if ir==(WHITE,STANDBY,"awaiting local request","locked"):
            return ("ir-pattern",)
        if ir==(WHITE,STANDBY,BARS,"tested"):
            return "ir-still","seal-camera"
        if ir==(WHITE,STANDBY,BARS,EXPOSED):
            return ("seal-camera",)
        raise ValueError("Incomplete or failed IR check; inspect the camera locally")
    require((cam=="sealed" or ready) and ir in (IDLE,(WHITE,STANDBY,BARS,"expired"),(WHITE,STANDBY,BARS,EXPOSED)),
            "Camera not sealed")
    if radio==WAIT and not controllers:
        return ("map-radio",)
    require(radio==RELEASED, "Radio host buffers not released")
    if not controllers:
        return ("attach",)
    card = controllers[0]
    require(isinstance(card,dict) and card.get("IOObjectClass")=="MarvellW8897Controller" and
            card.get("CFBundleIdentifier")==WIFI and type(card.get("IORegistryEntryID")) is int and
            card["IORegistryEntryID"]==row.get("controller"), "Wrong controller")
    require(card.get("IOPCIUseDeviceMapper") is True and card.get("OrchardStationMapper")=="device-v1",
            "Unconfirmed station mapper")
    if idle_controller(card,True):
        require(not ready and ROLE_RESULT not in card and "role_result" not in row,
                "Station not started or unexpected role evidence")
        return ("start",)
    require(completed("start",controllers), "Radio startup not confirmed. Do not retry")
    if row.get("one"):
        hint=card.get("OrchardPeerFirmwareBit15")
        require(type(hint) is int and hint==row.get("peer_hint"), "Peer capability report changed")
    require(roles_match(row.get("roles",False),row.get("role_result"),card,
                        dock=row.get("dock",False),initial=row.get("initial_roles")),
            "Firmware role readback missing or changed. Do not retry")
    if row.get("station_video") is True and not ready:
        return "measure-clock","clock-status","resume-color"
    return "measure-clock","clock-status"
