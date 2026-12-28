"""Read-only Surface Book 2 mapper audit. No PCI reads, power requests or CUDA calls."""
import csv
import json
import os
import re
import stat
import struct
import subprocess
import sys
from uuid import UUID

from orchard_postboot import (CAPACITY_UUID, COMPUTE_REVISIONS, INVENTORY_UUID, LAB_PASSIVE, LAB_PREVIEW,
                              MANUAL, MANUAL_UUID, ROOT, aperture_devices,
                              aperture_state, camera_clients_present, compute_owner,
                              gtx_generation, radio_map_snapshot, recorded_gtx, registry, run)
from cuda_pascal import surface_endpoint, surface_ports


READER = ROOT / "build/gpu-read-dmar"
SUCCESS = "training-memory-prepared-and-released"
MAPPER_CHECKS = ("not-requested","absent","unresolved","shared","wrong-class","inactive",
                 "wrong-page","registered","private","not-pinned")
BAR_CHECKS = ("not-attempted", "no-descriptor", "register", "descriptor-length", "descriptor-physical",
              "map-failed", "map-protection", "map-range", "map-physical", "owner-changed",
              "physical-confirmed", "unmap-failed")
FAILURES = {
    "checking", "waiting-for-local-request", "state-changed-during-map",
    "identity-not-confirmed", "device-not-quiescent", "provider-busy", "state-changed-on-open",
    "no-device-specific-mapper", "state-changed-before-map", "final-state-not-confirmed",
    "training-map-failed", "unmap-not-confirmed", "initial-image-check-failed", "power-interrupted",
}


def recorded_dmar(table):
    """Match this Surface's exact remapping topology, not just the include-all bit."""
    if (len(table) != 136 or table[:4] != b"DMAR" or sum(table) % 256
            or struct.unpack_from("<IB", table, 4) != (136, 1)
            or table[36:48] != bytes([38, 1]) + bytes(10)):
        return False
    # DMAR revision 1: two DRHDs followed by one RMRR, scopes at fixed offsets.
    def scope(at):
        return struct.unpack_from("<BBHBBBB", table, at)
    display = (1, 8, 0, 0, 0, 2, 0)  # endpoint on bus 0, device 2, function 0
    return (struct.unpack_from("<HHBBHQ", table, 48) == (0, 24, 0, 0, 0, 0xfed90000)
            and scope(64) == display
            and struct.unpack_from("<HHBBHQ", table, 72) == (0, 32, 1, 0, 0, 0xfed91000)
            and scope(88) == (3, 8, 0, 2, 0xf0, 31, 0)
            and scope(96) == (4, 8, 0, 0, 0, 31, 0)
            and struct.unpack_from("<HHHHQQ", table, 104) == (1, 32, 0, 0, 0x8d000000, 0x8f7fffff)
            and scope(128) == display)


def aperture_policy(board, pmu, audit):
    if audit and not pmu or pmu and not board:
        return None
    if pmu:
        return "board-audit-v1" if audit else "board-pmu-v1"
    return "board-v1" if board else "inventory-v1"


def manual_policy(gpu,node,board,*,pmu=False,audit=False):
    policy=node.get("OrchardAperturePolicy")
    from fusion_state import PMU_KEYS, AUDIT_KEYS, marks
    key="orchard,"+AUDIT_KEYS[0]
    if (key in gpu)!=audit or (audit and (not pmu or gpu[key]!=b"\1")):
        return False
    required=marks(PMU_KEYS)
    if pmu:
        return (board and policy==aperture_policy(board,pmu,audit) and
                node.get("OrchardDomainPolicy")=="direct-survey-v1" and
                gpu.get("orchard,gp106-board-trial")==gpu.get("orchard,gp106-lease-trial")==b"\1" and
                all(gpu.get(k)==v for k,v in required.items()))
    if required.keys() & gpu.keys():
        return False
    if board:
        return policy=="board-v1" and gpu.get("orchard,gp106-board-trial")==b"\1"
    return policy in COMPUTE_REVISIONS.values() and "orchard,gp106-board-trial" not in gpu


def memory_state(ports, bdf, aperture, *, board=False, pmu=False, audit=False):
    devices = aperture_devices(ports, bdf)
    if devices and (len(devices)!=1 or recorded_gtx(ports,bdf) is not devices[0]):
        return "GPU revision, class or ownership mismatch"
    if (len(devices) == 1 and devices[0].get("orchard,gp106-manual-trial") == b"\1" and
            aperture.get("state") in ("waiting-for-local-request", "checking")):
        return "awaiting identity"
    if audit and aperture.get("state")=="unused-and-retired":
        return "not requested (station-only marker)"
    if (not aperture["silicon_verified"] or aperture.get("decode_restored") is not True
            or aperture.get("boot0") != "0x136000a1" or len(devices) != 1):
        return "no verified GP106 with PCI decode restored"
    if devices[0].get("orchard,gp106-memory-trial") != b"\1":
        return "not selected"
    children = devices[0].get("IORegistryEntryChildren", [])
    if devices[0].get("orchard,gp106-manual-trial") == b"\1":
        trials = [node for node in children if node.get("IOObjectClass") == "OrchardGP106Qualification"]
        below = [child for owner in trials for child in owner.get("IORegistryEntryChildren", [])]
        if any(node.get("IOObjectClass") in ("OrchardGP106MemoryTrial", "OrchardGP106Identity")
               for node in children + below):
            return "mixed trial services"
    else:
        trials = [node for owner in children if owner.get("IOObjectClass") == "OrchardGP106Aperture"
                  for node in owner.get("IORegistryEntryChildren", [])
                  if node.get("IOObjectClass") == "OrchardGP106MemoryTrial"]
    if len(trials) != 1:
        return "missing or ambiguous attachment"
    if (devices[0].get("orchard,gp106-manual-trial") == b"\1" and
            (not manual_policy(devices[0],trials[0],board,pmu=pmu,audit=audit) or
             trials[0].get("OrchardBAR0Check") != "physical-confirmed")):
        return "physical BAR0 not confirmed"
    state = trials[0].get("OrchardTrainingMemoryState")
    code = trials[0].get("OrchardTrainingMemoryStatus")
    if isinstance(state, str) and state in FAILURES:
        return state
    if state == SUCCESS and type(code) is int and code == 0:
        if pmu and trials[0].get("OrchardHostMapping")!="twelve-direct-and-released":
            return "host survey unconfirmed"
        return SUCCESS
    return "unconfirmed result"


def _link_fields(value, *, capability=False):
    """Decode the common speed and width fields on this GP106 and RP05."""
    if type(value) is not int or not 0 <= value < (1 << (32 if capability else 16)):
        return None
    if not capability and value & 0x800:  # training in progress
        return None
    speed, width = value & 0xf, (value >> 4) & 0x3f
    widths = (1, 2, 4, 8, 16) if capability else (1, 2, 4)
    return (speed, width) if speed in (1, 2, 3) and width in widths else None


def link_status(value):
    fields = _link_fields(value)
    if not fields:
        return "not confirmed"
    speed, width = fields
    rate = {1: "2.5", 2: "5", 3: "8"}[speed]
    return f"{rate} GT/s x{width}"


PCI_FIELDS = ("name", "pci.bus_id", "pci.device_id", "pci.sub_device_id",
              "pcie.link.gen.current", "pcie.link.width.current", "pcie.link.gen.max", "pcie.link.width.max")


def pci_snapshot(*, exclude_trials=False):
    """One cached identity/link reading. Never share an Orchard trial with CUDA."""
    ports = surface_ports(registry("-n", "RP05"))
    bdf, _ = surface_endpoint(ports)
    epoch = gtx_generation(ports, bdf)
    if not epoch:
        return None
    gpu = recorded_gtx(ports, bdf)
    pending = list(ports)
    while pending:
        node = pending.pop()
        if node.get("IOObjectClass") == "IOPCIDevice" and node is not gpu and node is not ports[0]:
            return None
        if exclude_trials and (any(k.startswith("orchard,gp106-") for k in node)
                               or str(node.get("IOObjectClass")).startswith("OrchardGP106")
                               or node.get("CFBundleIdentifier") == "art.lazying.driver.OrchardGP106"):
            return None
        pending.extend(node.get("IORegistryEntryChildren", ()))
    # The upstream port is x4 even though the endpoint advertises x16.
    # Never report a current width from only one end of the connection.
    ends = (ports[0], gpu)
    status = tuple(_link_fields(n.get("IOPCIExpressLinkStatus")) for n in ends)
    limits = tuple(_link_fields(n.get("IOPCIExpressLinkCapabilities"), capability=True) for n in ends)
    if not all(status) or status[0] != status[1] or not all(limits):
        return None
    maximum = tuple(map(min, *limits))
    if maximum[1] > 4 or any(now > cap for now, cap in zip(status[0], maximum)):
        return None

    def combined(device, vendor):
        value = int.from_bytes(gpu[device], "little") << 16 | int.from_bytes(gpu[vendor], "little")
        return f"0x{value:08X}"

    values = ("NVIDIA GeForce GTX 1060", bdf.decode("ascii").zfill(16),
              combined("device-id", "vendor-id"), combined("subsystem-id", "subsystem-vendor-id"),
              *status[0], *maximum)
    return epoch, limits, dict(zip(PCI_FIELDS, values))


def query_pci(query, output):
    """CSV subset from two local IOKit snapshots. No NVML, firmware or CUDA request."""
    names = (query or "").split(",")
    options = (output or "").split(",")
    if len(set(names)) != len(names) or not set(names) <= set(PCI_FIELDS):
        raise ValueError("Select unique cached PCI fields: " + ", ".join(PCI_FIELDS))
    if (options[0] != "csv" or len(set(options)) != len(options) or
            not set(options[1:]) <= {"noheader", "nounits"}):
        raise ValueError("Use --format=csv with optional noheader,nounits")
    first = pci_snapshot()
    if first is None or first != pci_snapshot():
        print("No stable Microsoft GP106 and RP05 PCI link in macOS. No GPU command sent.", file=sys.stderr)
        return 77
    rows = csv.writer(sys.stdout, lineterminator="\n")
    if "noheader" not in options:
        rows.writerow(names)
    rows.writerow(first[2][name] for name in names)
    return 0


def memory_windows(payload):
    """Read the lengths only from the cached x86 IOPCI assigned-addresses."""
    unknown = "not confirmed"
    if not isinstance(payload, bytes) or not payload or len(payload) % 20 or len(payload) > 7 * 20:
        return unknown
    sizes = {}
    for flags, _, _, high, low in struct.iter_unpack("<5I", payload):
        kind = (flags >> 24) & 3
        register = flags & 0xff
        if (flags >> 8) & 0xffff != 0x0200:
            return unknown
        if kind == 1 or register == 0x30:  # I/O and expansion ROM are not memory BARs.
            continue
        if (kind not in (2, 3) or register not in (0x10, 0x14, 0x1c) or register in sizes or
                high or low < 1 << 20 or low & (low - 1)):
            return unknown
        sizes[register] = low >> 20
    if len(sizes) != 3:
        return unknown
    values = tuple(sizes[k] for k in sorted(sizes))
    note = "matches prior boot" if values == (16, 256, 32) else "differs from prior boot"
    return ", ".join(str(v) for v in values) + " MiB (" + note + "; not VRAM)"


def login_snapshot():
    """Use an owner-only local observation only to report or veto, never to enable."""
    try:
        path = ROOT/"private/last-trial-login.json"
        if path.resolve(strict=True) != path:
            return None
        with os.fdopen(os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK), "rb") as f:
            info = os.fstat(f.fileno())
            if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_mode & 0o077 or
                    info.st_size > 65536):
                return None
            row = json.loads(f.read(65537))
        if not isinstance(row, dict) or row.get("macos_build") != "24G720":
            return None
        tag = row.get("gtx_generation")
        if tag is not None and (not isinstance(tag, str) or not re.fullmatch("[0-9a-f]{64}",tag)):
            return None
        if (row.get("observation_status") == "complete" and
                row.get("gtx_pci") == "0000:02:00.0" and
                (tag or row.get("lab_trial") in (LAB_PASSIVE, LAB_PREVIEW)) and
                UUID(str(row.get("boot_session"))) ==
                UUID(run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip())):
            return row
    except (OSError, ValueError, RecursionError, subprocess.SubprocessError):
        pass
    return None


def verified_capacity(node):
    limit = node.get("OrchardAddressableMiB")
    nominal = node.get("OrchardVRAMMiB")
    if (node.get("OrchardAperturePolicy")=="capacity-v1" and
            node.get("OrchardCapacityState")=="size-confirmed-and-released" and
            type(nominal) is int and nominal==6144 and type(limit) is int and limit in (5760,6144)):
        return limit
    return None


def verified_inventory(node, *, board=False, pmu=False, audit=False):
    policy=aperture_policy(board,pmu,audit)
    if not policy or node.get("OrchardAperturePolicy")!=policy:
        return None
    state = node.get("OrchardCapacityState")
    keys = ("OrchardCopyMask","OrchardUnsharedMask","OrchardVRAMMiB","OrchardAddressableMiB")
    if state in ("init-needed-and-released","unknown-table-and-released") and not any(k in node for k in keys):
        return state,0,0,0
    present,unshared,nominal,limit = (node.get(k) for k in keys)
    if (state=="size-confirmed-and-released" and all(type(node.get(k)) is int for k in keys) and
            0<present<16 and 0<=unshared and not unshared & ~present and nominal==6144 and limit in (5760,6144)):
        return state,present,unshared,limit
    return None


def compute_policy(capacity,survey):
    if capacity and survey:
        raise ValueError("Select one compute profile")
    return "inventory-v1" if survey else "capacity-v1" if capacity else "physical-v2"


def waiting(ports, loaded, *, capacity=False, survey=False):
    """No inference from the USB name, the mapper count or the root-port link."""
    bdf,_ = surface_endpoint(ports)
    owner = compute_owner(ports,bdf,loaded)
    expected=compute_policy(capacity,survey)
    if not owner or owner[0]!=expected or aperture_state(ports,bdf)["state"]!="waiting-for-local-request":
        return None
    node = owner[1]
    if ("OrchardVRAMMiB" in node or "OrchardAddressableMiB" in node or
            "OrchardCopyMask" in node or "OrchardUnsharedMask" in node or
            ((capacity or survey) and node.get("OrchardCapacityState")!="awaiting-memory") or
            (not (capacity or survey) and "OrchardCapacityState" in node)):
        return None
    if ("OrchardBAR0Check" in node or
            node.get("OrchardTrainingMemoryState")!="awaiting-identity" or
            any(k in node for k in ("OrchardPCICommand","OrchardPCIDState","OrchardBoot0",
                "OrchardTrainingMemoryStatus","OrchardDecodeEnableIssued","OrchardDecodeRestored"))):
        return None
    return gtx_generation(ports,bdf)


def check_compute_boot(*, capacity=False, survey=False):
    """Initial read-only state only. Does not grant or submit GPU actions."""
    from check_restart import route_present
    from stage_native import NORMAL_START, START
    login = login_snapshot()
    if (not login or not login.get("gtx_generation") or
            login.get("compute_trial")!=compute_policy(capacity,survey) or
            login.get("gpu_aperture")!={"state":"waiting-for-local-request","silicon_verified":False} or
            login.get("intel_accelerator_attached") is not True or login.get("ac_power") is not True):
        print("No same-boot manual GTX login baseline. No GPU request.")
        return 77
    loaded = run("/usr/bin/kmutil","showloaded","--list-only").decode()
    def companion(current):
        return radio_map_snapshot(registry("-k", "orchard,8897-map-trial", 2), current)

    if survey:
        previous = login.get("radio_map_generation")
        if (login.get("radio_map_trial") != "waiting" or not previous or
                companion(loaded) != ("waiting", previous)):
            print("No matching paired radio mapper from login. No device request.")
            return 77
    first = waiting(surface_ports(registry("-n","RP05")),loaded,capacity=capacity,survey=survey)
    if (not first or first!=login["gtx_generation"] or
            any(registry("-k", key, 1) for key in (START, NORMAL_START, "orchard,native-wifi-trial",
                                                    "orchard,front-scene-trial")) or
            run("/usr/bin/sw_vers","-buildVersion").strip()!=b"24G720" or
            any(a.startswith(b"dart=") for a in run("/usr/sbin/sysctl","-n","kern.bootargs").split()) or
            not registry("-c","IOMapper",1) or not route_present() or
            not registry("-c","IntelAccelerator",1) or b"AC Power" not in run("/usr/bin/pmset","-g","ps") or
            not recorded_dmar(run(str(READER),"--dmar-stdout")) or camera_clients_present() or
            waiting(surface_ports(registry("-n","RP05")),loaded,capacity=capacity,survey=survey)!=first):
        print("Missing or changed GPU, boot policy, mapper, display, AC, fallback or camera in use. No request.")
        return 77
    if survey:
        current = run("/usr/bin/kmutil","showloaded","--list-only").decode()
        if (companion(current) != ("waiting", previous) or
                waiting(surface_ports(registry("-n","RP05")),current,survey=True) != first):
            print("Paired driver or controller changed. No device request.")
            return 77
        print("Paired radio mapper waiting, same controller and client as login. Not a Wi-Fi station.")
    print("Manual GP106 driver waiting, same PCI identities as login. No hardware request.")
    print("Mapper service present. Device mapping, physical display and recovery still require verification.")
    return 0


def path_summary(node, *, paths, drain=False, pmu=False, audit=False):
    """Validate optional domain evidence, never use it to authorize GPU work."""
    if (audit and not pmu) or (pmu and not (paths and drain)):
        raise ValueError("Missing PMU prerequisites")
    if drain:
        if not paths or node.get("OrchardPowerWindow")!="drain-v1":
            raise ValueError("Missing or revoked GPU power window")
    elif "OrchardPowerWindow" in node:
        raise ValueError("Unexpected GPU power window")
    if not paths:
        if "OrchardPathPolicy" in node or "OrchardEnginePaths" in node:
            raise ValueError("Unexpected GPU path fields")
        return None
    expected="domains-v2" if drain else "domains-v1"
    policy=aperture_policy(True,pmu,audit)
    if node.get("OrchardPathPolicy")!=expected or node.get("OrchardAperturePolicy")!=policy:
        raise ValueError("Different GPU path policy")
    state=node.get("OrchardCapacityState")
    if state in ("awaiting-memory","waiting-for-local-request","init-needed-and-released"):
        if "OrchardEnginePaths" in node:
            raise ValueError("Premature engine report")
        return None
    inventory=verified_inventory(node,board=True,pmu=pmu,audit=audit)
    word=node.get("OrchardEnginePaths")
    if not inventory or type(word) is not int or word>>24!=0xa1:
        raise ValueError("Missing or different engine report")
    present=inventory[1]
    known,powered,index,queues=((word>>i)&15 for i in (0,4,8,12))
    shared,gr=(word>>16)&63,(word>>22)&3
    if ((known|index)&~present or powered&~known or gr==2 or
            (present and not shared&16) or (not present and gr)):
        raise ValueError("Engine domains contradict the inventory")
    return known,powered,index,queues,shared,gr


def report_inventory(result, paths=None):
    state,present,unshared,limit=result
    if paths:
        known,powered,index,queues,shared,gr=paths
        if not shared&16:
            print("Framebuffer disabled. PCI restored; engine table and VRAM skipped. Do not retry.")
            return 77
        if present:
            graphics={0:"unknown",1:"off",3:"enabled"}[gr]
            print(f"CE masks: domain known {known:#x}, enabled {powered:#x}, index in range {index:#x}.")
            print(f"PBDMA enables {queues:#x}, shared path {shared:#x}/0x3f, GR domain {graphics}. No route test.")
    if state=="init-needed-and-released":
        print("Firmware marker clear. PCI restored. No engine table or VRAM read. Do not retry.")
        return 77
    if state=="unknown-table-and-released":
        print("Unrecognized engine table. PCI restored. No VRAM read. Do not retry.")
        return 77
    if state!="size-confirmed-and-released":
        return 77
    print(f"Firmware marker set. Copy mask {present:#x}, unshared lists {unshared:#x}. Not queue ownership.")
    print(f"Capacity: 6144 MiB nominal, {limit} MiB addressable. Not a free-memory measurement.")
    return 0


def board_note(row):
    """Describe an already validated, stable board observation. Never authorize a request."""
    if type(row.get("board")) is not str:
        return "Board reader: no observation."
    text="Board reader: "+row["board"]+". No firmware initialization."
    if row.get("gpu")=="released" and row["board"]=="unrecognized-and-released" and row.get("owner"):
        if "extension_kind" in row:
            kind=row["extension_kind"]
            signature=("", "PCIR", "NPDS", "RGIS")[kind>>6]
            vendor=("zero","NVIDIA","unset","other")[(kind>>4)&3]
            device=("zero","GP106","unset","other")[(kind>>2)&3]
            category=("zero","display","other")[kind&3]
            text+=f" Untrusted E0: {signature}, vendor {vendor}, device {device}, class {category}."
        if "extension_review" in row:
            review=row["extension_review"]
            later="trailer" if review&0x100 else "E0"
            relation="different" if review&0x200 else "same"
            bios="matches" if review&0x1000 else "differs" if review&0x800 else "not checked"
            text+=f" Conflicting {later}: category {review&255:#04x}, {relation} device ID."
            text+=f" Historical BIOS comparison: {bios}."
        if "trailer" in row:
            init,both,word=row["trailer"]
            need=both or init
            text+=f" Estimate only: {need>>16}/{need&65535} IMEM/DMEM blocks; PMU {row['trailer_status']}."
            if word>>28 in (3,4):
                text+=f" Observed {(word>>16)&511}/{word&511} blocks."
        if "footprint" in row:
            from board_footprint import describe
            text+=" "+describe(row)
        return text+" Layout check: "+row["layout_refusal"]+"."
    if row.get("gpu")!="released" or row["board"]!="layout-checked-and-released":
        return text
    # This Surface's Windows and Linux reports agree on the first
    # four bytes. QualificationReport.h deliberately omits the OEM byte.
    word,_,_=row["layout"]
    relation="agrees with" if word==0x86066200 else "differs from"
    return (text+f" BIOS word {word:08x} {relation} the recorded SB2 prefix 86066200. "
            "OEM byte not reported. This does not verify the image.")


def fusion_report(login, memory):
    # An isolated compute owner must never be inferred on a combined boot.
    from fusion_state import profile_name
    from trial_fusion import baseline, observe as combined, stopped
    try:
        baseline(login)
        if stopped(login):
            print("Stopped for this boot. No further GPU requests.")
            return 77
        row,steps = combined(login)
        if (row,steps) != combined(login) or login_snapshot() != login or stopped(login):
            raise ValueError("Fusion observation changed")
    except (KeyError, OSError, TypeError, ValueError, subprocess.SubprocessError):
        print("Combined state unconfirmed or changed. Do not issue a request.")
        return 77
    if row.get("audit") and row["gpu"]=="retired":
        print(profile_name(login)+": station only. GPU retired before identification. No NVIDIA execution.")
        return 77
    if row["gpu"] != "released":
        print(profile_name(login)+": pending GTX phase:", row["gpu"]+". See ./orchard check-fusion-boot.")
        return 77
    if memory != SUCCESS or not row.get("inventory_result"):
        print("Fusion memory and inventory reports disagree. Do not repeat a request.")
        return 77
    print(profile_name(login)+": training image released. GPU checks finished for this boot. No CUDA execution.")
    if row.get("board"):
        print(board_note(row))
    if row.get("pmu"):
        print("12 host pages released. PMU:",row.get("pmu_result","not observed")+". No GPU execution.")
    return report_inventory(row["inventory_result"],row.get("engine_paths"))


def audit_failure(first,last,*,audit=True):
    """Display a stable, bounded failure only. Never treat cleanup as an authorization."""
    from fusion_state import AUDIT_FAULT, BOARD_FIELDS, GPU, PMU_FIELDS
    labels=(
        ("not-entered","ownership","identity","inventory","shadow","power-controller",
         "rom-header","rom-read","rom-compare","release","power-guards","power-release",
         "final-check","marker-already-set","observed"),
        ("outside-window","clock-reversed","deadline","device-state","power-generation","mapping",
         "identity","marker-changed","marker-unreadable","shadow-changed","shadow-unreadable",
         "power-sample","empty-header","header-changed","extra-header","image-changed","unmap"),
        ("endpoint-not-idle","provider-busy","ownership-not-confirmed","decode-already-held",
         "restore-not-confirmed","size-not-confirmed","final-state-not-confirmed",
         "release-not-confirmed","owner-changed","incomplete"),
        ("not-observed","mapping-unconfirmed","pci-unconfirmed","owner-unconfirmed","postconditions-observed"))
    records=[]
    for device in (first,last):
        rows=device.get("IORegistryEntryChildren") if isinstance(device,dict) else None
        if not isinstance(rows,(list,tuple)) or not all(isinstance(n,dict) for n in rows):
            return None
        children=[n for n in rows if n.get("IOObjectClass")==MANUAL]
        if len(children)!=1:
            return None
        node=children[0]
        service=node.get("IORegistryEntryID")
        if (not manual_policy(device,node,True,pmu=True,audit=audit) or
                node.get("CFBundleIdentifier")!=GPU or type(service) is not int or not 0<service<1<<64 or
                node.get("OrchardBoardState")!="read-not-confirmed"):
            return None
        if not audit:
            if (any(k in node for k in (*AUDIT_FAULT,*BOARD_FIELDS,*PMU_FIELDS)) or
                    verified_inventory(node,board=True,pmu=True)!=("init-needed-and-released",0,0,0)):
                return None
            records.append((service,None))
            continue
        values=tuple(node.get(k) for k in AUDIT_FAULT)
        if len(values)!=len(labels) or any(type(v) is not str or v not in group for v,group in zip(values,labels)):
            return None
        records.append((service,values))
    if records[0]==records[1]:
        if not audit:
            return ("GTX board read and final release not confirmed. This driver cannot distinguish "
                    "access, validation and cleanup failures. Do not retry.")
        return "Board read stopped: step=%s fault=%s transaction=%s cleanup=%s. Do not retry." % records[0][1]
    return None


def stopped_board(data):
    """Describe an existing veto from registry properties only. Never clear it."""
    if data.get("fusion_trial")!="stopped" or data.get("macos_build")!="24G720":
        return None
    login=login_snapshot()
    if (not login or login.get("fusion_trial")!="waiting" or login.get("fusion_pmu") is not True or
            login.get("fusion_board") is not True or login.get("station_video") is not True or
            type(login.get("fusion_audit",False)) is not bool or
            not login.get("gtx_generation") or login["gtx_generation"]!=data.get("gtx_generation") or
            not login.get("boot_session") or login["boot_session"]!=data.get("boot_session")):
        return None
    def snapshot():
        ports=surface_ports(registry("-n","RP05"))
        bdf,_=surface_endpoint(ports)
        if gtx_generation(ports,bdf)==login["gtx_generation"]:
            return recorded_gtx(ports,bdf)
        return None
    try:
        return audit_failure(snapshot(),snapshot(),audit=login.get("fusion_audit",False))
    except (OSError,subprocess.SubprocessError,TypeError,AttributeError,ValueError,KeyError):
        return None


def observe():
    ports = surface_ports(registry("-n", "RP05"))
    bdf, note = surface_endpoint(ports)
    aperture = aperture_state(ports, bdf)
    login = login_snapshot()
    auto = bool(login and login.get("fusion_trial")=="auto" and login.get("auto_gtx_loaded") is True and
                login.get("macos_build")=="24G720")
    board = auto or bool(login and login.get("fusion_trial")=="waiting" and
                 login.get("station_video") is True and login.get("fusion_board") is True)
    pmu = auto or (board and login.get("fusion_pmu") is True)
    audit = auto or (pmu and login.get("fusion_audit") is True)
    memory = memory_state(ports, bdf, aperture,board=board,pmu=pmu,audit=audit)
    args = run("/usr/sbin/sysctl", "-n", "kern.bootargs").split()
    disabled = any(arg.startswith(b"dart=") for arg in args)
    mappers = registry("-c", "IOMapper", 1)
    try:
        dmar = recorded_dmar(run(str(READER), "--dmar-stdout"))
        topology = ("matches: Intel display, segment 0 include-all, 40 MiB display reservation"
                    if dmar else "different or malformed; do not assume equivalent coverage")
    except (OSError, subprocess.SubprocessError):
        dmar = False
        topology = "unknown; see docs/NVIDIA-RESEARCH.md to build the optional reader"
    print("Firmware DMAR:", topology)
    print("dart override:", "present" if disabled else "not present")
    print("IOMapper services:", len(mappers), "(not proof of GPU isolation)")
    print("Surface GTX:", bdf.decode() if bdf else note)
    gpu = recorded_gtx(ports, bdf)
    epoch = gtx_generation(ports,bdf)
    latest = surface_ports(registry("-n", "RP05"))
    after, reason = surface_endpoint(latest)
    final = aperture_state(latest,after)
    changed = ((after,reason,gtx_generation(latest,after)) != (bdf,note,epoch) or
               final != aperture or memory_state(latest,after,final,board=board,pmu=pmu,audit=audit) != memory)
    if changed:
        print("GP106 enumeration or trial changed during this check. Do not issue a GPU request.")
    elif login and gpu is None:
        print("GTX was present at login this boot, now unconfirmed. Do not reset or request power.")
        if len(ports)==1:
            print("RP05 cached link (not evidence of an endpoint):",
                  link_status(ports[0].get("IOPCIExpressLinkStatus")))
    elif login and login.get("gtx_generation") and login["gtx_generation"] != epoch:
        print("GP106 or RP05 registry identity changed since login. Do not issue a GPU request.")
        changed = True
    clients = []
    if gpu is not None:
        print("Microsoft GP106 A1, PCIe:", link_status(gpu.get("IOPCIExpressLinkStatus")))
        print("BAR0, BAR1 and BAR3:", memory_windows(gpu.get("assigned-addresses")))
        clients = [n for n in gpu.get("IORegistryEntryChildren",[]) if n.get("IOObjectClass")==MANUAL]
        if len(clients)==1:
            node = clients[0]
            if not login and manual_policy(gpu,node,True,pmu=True,audit=True):
                print("Board-audit policy present; current login observation unavailable. No request authorized.")
            elif not manual_policy(gpu,node,board,pmu=pmu,audit=audit):
                print("BAR0 policy does not match the verified login profile. Do not repeat the identity request.")
            elif aperture["state"]=="unused-and-retired":
                print("No BAR read requested on the station path.")
            else:
                check = node.get("OrchardBAR0Check")
                print("Physical BAR0 check:", check if check in BAR_CHECKS else "no confirmed result")
            if pmu and not changed and node.get("OrchardBoardState")=="read-not-confirmed":
                print(audit_failure(gpu,recorded_gtx(latest,after),audit=audit) or
                      "Board read stopped. No stable failure details. Do not retry.")
            if gpu.get("orchard,gp106-lease-trial")==b"\1":
                selection=node.get("OrchardMapperCheck")
                print("Mapper selection:", selection if selection in MAPPER_CHECKS else "not confirmed")
                if node.get("OrchardCapacityState")=="post-close-domain-changed":
                    print("The closed device did not retain its mapping. Do not retry.")
    elif bdf:
        print("Recorded Microsoft PCI identity not confirmed.")
    print("Aperture:", aperture["state"])
    print("Training memory:", memory)
    if gpu is not None and (disabled or not mappers):
        print("GTX visible on PCI only. Device mapping is not established; CUDA is not ready.")
    print("No GPU commands issued. This does not test CUDA or video acceleration.")
    if auto:
        print("Auto: no manual startup sequence. GPU execution is not confirmed.")
        return 77
    if login and "fusion_trial" in login:
        if changed or not epoch or disabled or not dmar or not mappers or gpu is None:
            print("Fusion hardware not confirmed. Do not issue a request.")
            return 77
        return fusion_report(login,memory)
    if changed or not epoch or disabled or not dmar or not mappers or gpu is None or memory != SUCCESS:
        print("Memory trial unconfirmed. Expected on normal, camera and passive lab boots.")
        return 77
    if gpu.get("orchard,gp106-manual-trial")==b"\1":
        loaded = run("/usr/bin/kmutil","showloaded","--list-only").decode()
        owner = compute_owner(ports,bdf,loaded)
        last = compute_owner(latest,after,loaded)
        if (not owner or not last or owner[0]!=last[0] or not login or
                login.get("compute_trial")!=owner[0] or login.get("gtx_generation")!=epoch):
            print("Manual trial owner not confirmed for this boot.")
            return 77
        first_id = owner[1].get("IORegistryEntryID")
        last_id = last[1].get("IORegistryEntryID")
        if type(first_id) is not int or not 0 < first_id < 1 << 64 or type(last_id) is not int or first_id!=last_id:
            print("Manual trial service changed or not identified.")
            return 77
        if owner[0]=="inventory-v1":
            result = verified_inventory(owner[1])
            if not result or result!=verified_inventory(last[1]):
                print("Separate inventory not confirmed or changed. No VRAM allocation or execution.")
                return 77
            if report_inventory(result):
                return 77
        elif owner[0]=="capacity-v1":
            limit = verified_capacity(owner[1])
            if not limit or verified_capacity(last[1])!=limit:
                print("Separate capacity result not confirmed. No VRAM allocation or execution.")
                return 77
            print(f"Capacity: 6144 MiB nominal, {limit} MiB addressable. Not a free-memory measurement.")
    print("Training image mapped, compared and released. The qualification test is complete.")
    return 0
