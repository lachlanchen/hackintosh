"""Read-only Surface Book 2 mapper audit. No PCI reads, power requests or CUDA calls."""
import struct
import subprocess

from orchard_postboot import ROOT, aperture_devices, aperture_state, recorded_gtx, registry, run
from cuda_pascal import surface_endpoint, surface_ports


READER = ROOT / "build/gpu-read-dmar"
SUCCESS = "training-memory-prepared-and-released"
FAILURES = {
    "checking", "waiting-for-local-request", "state-changed-during-map",
    "identity-not-confirmed", "device-not-quiescent", "provider-busy", "state-changed-on-open",
    "no-device-specific-mapper", "state-changed-before-map", "final-state-not-confirmed",
    "training-map-failed", "unmap-not-confirmed", "initial-image-check-failed",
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


def memory_state(ports, bdf, aperture):
    devices = aperture_devices(ports, bdf)
    if devices and (len(devices)!=1 or recorded_gtx(ports,bdf) is not devices[0]):
        return "GPU revision, class or ownership mismatch"
    if (len(devices) == 1 and devices[0].get("orchard,gp106-manual-trial") == b"\1" and
            aperture.get("state") in ("waiting-for-local-request", "checking")):
        return "awaiting identity"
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
    state = trials[0].get("OrchardTrainingMemoryState")
    code = trials[0].get("OrchardTrainingMemoryStatus")
    if isinstance(state, str) and state in FAILURES:
        return state
    if state == SUCCESS and type(code) is int and code == 0:
        return SUCCESS
    return "unconfirmed result"


def link_status(value):
    """Decode only the GP106 link fields, not any reserved status bits."""
    if type(value) is not int or not 0 <= value <= 0xffff or value & 0x800:
        return "not confirmed"
    rate = {1: "2.5", 2: "5", 3: "8"}.get(value & 0xf)
    width = (value >> 4) & 0x3f
    if rate is None or width not in (1, 2, 4):
        return "not confirmed"
    return f"{rate} GT/s x{width}"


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


def observe():
    ports = surface_ports(registry("-n", "RP05"))
    bdf, note = surface_endpoint(ports)
    aperture = aperture_state(ports, bdf)
    memory = memory_state(ports, bdf, aperture)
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
    if gpu is not None:
        print("Microsoft GP106 A1, PCIe:", link_status(gpu.get("IOPCIExpressLinkStatus")))
        print("BAR0, BAR1 and BAR3:", memory_windows(gpu.get("assigned-addresses")))
    elif bdf:
        print("Recorded Microsoft PCI identity not confirmed.")
    print("Aperture:", aperture["state"])
    print("Training memory:", memory)
    if gpu is not None and (disabled or not mappers):
        print("GTX visible on PCI only. Device mapping is not established; CUDA is not ready.")
    print("No GPU commands issued. This does not test CUDA or video acceleration.")
    if disabled or not dmar or not mappers or gpu is None or memory != SUCCESS:
        print("Memory trial unconfirmed. Expected on normal, camera and passive lab boots.")
        return 77
    return 0
