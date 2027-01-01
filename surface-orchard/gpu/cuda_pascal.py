"""Run one small CUDA training test on the physical SB2 GTX 1060 only (77 = unavailable)."""
import argparse
import ctypes as C
from contextlib import ExitStack
import hashlib
from pathlib import Path
import re
import subprocess
import sys

from pascal_step_image import CUBIN_HASH, TARGETS, extract, step_results


def surface_ports(roots):
    return [r for r in roots if r.get("IOObjectClass") == "IOPCIDevice"
             and r.get("IORegistryEntryName") == "RP05"
             and r.get("vendor-id") == (0x8086).to_bytes(4, "little")
             and re.fullmatch(r"0:28:4(?:\(\d+:\d+\))?", r.get("pcidebug") or "")]


def surface_endpoint(roots):
    ports = surface_ports(roots)
    if len(ports) != 1:
        return None, "cannot identify the Surface base PCI bridge; GPU presence unknown"
    nodes = list(ports[0].get("IORegistryEntryChildren", []))
    matches = []
    unidentified = False
    while nodes:
        node = nodes.pop()
        nodes.extend(node.get("IORegistryEntryChildren", []))
        if node.get("IOObjectClass") == "IOPCIDevice" and not all(
                isinstance(node.get(key), bytes) for key in ("vendor-id", "device-id")):
            unidentified = True
        if (node.get("IOObjectClass") == "IOPCIDevice" and
                (node.get("vendor-id"), node.get("device-id")) ==
                ((0x10DE).to_bytes(4, "little"), (0x1C20).to_bytes(4, "little"))):
            matches.append(node)
    if not matches:
        if unidentified:
            return None, "unidentified PCI child under RP05; presence unknown; do not request power"
        return None, "no PCI 10de:1c20 enumerated under the Surface base bridge"
    if len(matches) != 1:
        return None, "multiple matching endpoints; do not issue a firmware power request"
    match = re.fullmatch(r"(\d+):(\d+):(\d+)", matches[0].get("pcidebug") or "")
    if match:
        bus, device, function = map(int, match.groups())
        if 0 < bus < 256 and device < 32 and function < 8:
            return f"0000:{bus:02x}:{device:02x}.{function}".encode(), "enumerated"
    return None, "GTX 1060 already enumerated but PCI address unavailable; do not request power"


# Fit 32 independent coefficients against 32 observations, x=1, squared loss.
# The CPU checks each update; it never writes device weights after init.
PTX = Path(__file__).with_name("step.ptx").read_bytes()
PTX_HASH = "8814f23e814a83eda0db784774e4e16f0ec208fbe4fb9769463981e0a5f423a0"


def training_image(cubin):
    if hashlib.sha256(PTX).hexdigest() != PTX_HASH:
        raise ValueError("source differs from the verified sm_61 training kernel")
    if cubin is None:
        return PTX, "PTX"
    # This diagnostic accepts just its reviewed fixed-size program, not arbitrary modules.
    with cubin.open("rb") as f:
        data = f.read(2121)
    if len(data) != 2120 or hashlib.sha256(data).hexdigest() != CUBIN_HASH:
        raise ValueError("cubin differs from the verified sm_61 training kernel")
    return data, "sm_61 cubin"


# Bind every entry point, including cleanup, before the first driver call.
V, I, U, Z, D = C.c_void_p, C.c_int, C.c_uint, C.c_size_t, C.c_uint64
PI, PV = C.POINTER(I), C.POINTER(V)
CUDA_API = {
    "cuInit": (U,),
    "cuDeviceGetByPCIBusId": (PI, C.c_char_p),
    "cuDeviceGetPCIBusId": (C.POINTER(C.c_char), I, I),
    "cuDeviceComputeCapability": (PI, PI, I),
    "cuCtxCreate_v2": (PV, U, I),
    "cuCtxGetDevice": (PI,),
    "cuCtxDestroy_v2": (V,),
    "cuModuleLoadData": (PV, V),
    "cuModuleUnload": (V,),
    "cuModuleGetFunction": (PV, V, C.c_char_p),
    "cuMemAlloc_v2": (C.POINTER(D), Z),
    "cuMemFree_v2": (D,),
    "cuMemcpyHtoD_v2": (D, V, Z),
    "cuMemcpyDtoH_v2": (V, D, Z),
    "cuLaunchKernel": (V, U, U, U, U, U, U, U, V, PV, PV),
    "cuCtxSynchronize": (),
}
LIBRARIES = (Path("/Library/Frameworks/CUDA.framework/CUDA"),
             Path("/usr/local/cuda/lib/libcuda.dylib"))


def missing_exports(path):
    """Inspect a Mach-O file without executing its initializers."""
    output = subprocess.check_output(["/usr/bin/xcrun", "nm", "-arch", "x86_64", "-gUj", str(path)],
                                     text=True, timeout=15)
    exports = {line[1:] for line in output.splitlines() if line.startswith("_")}
    return sorted(CUDA_API.keys() - exports)


def check_result(err, fn, args):
    if err:
        raise RuntimeError(f"{fn.__name__}: CUDA error {err}")


def cuda_target(snapshot, *, exclude_trials=True):
    first = snapshot(exclude_trials=exclude_trials)
    if not first or first != snapshot(exclude_trials=exclude_trials):
        raise RuntimeError("no stable Microsoft GP106 available for CUDA under RP05")
    # Do not compare current link speed between idle and active samples.
    epoch, limits, info = first
    return epoch, limits, info["pci.bus_id"][-12:].encode("ascii")


def preflight(snapshot, image_kind, path):
    issues = []
    try:
        target = cuda_target(snapshot, exclude_trials=False)
    except RuntimeError as exc:
        target = None
        issues.append(str(exc))
    else:
        print(f"Microsoft GP106 at {target[2].decode()}; verified {image_kind}. No CUDA calls.")
    if path is None:
        issues.append("no macOS CUDA driver library found at the supported paths")
    else:
        missing = missing_exports(path)
        if missing:
            issues.append("missing x86_64 exports: " + ", ".join(missing))
        else:
            print(f"Found {len(CUDA_API)} required exports. Context creation and execution untested.")
    if target is not None:
        try:
            if target != cuda_target(snapshot):
                issues.append("Surface base or GPU changed")
        except RuntimeError:
            issues.append("Orchard GPU trial present or PCI state changed")
    if issues:
        raise RuntimeError("; ".join(issues))
    return 0


def train(lib, target, image, image_kind, snapshot, *, permit=lambda: None):
    block = extract(image).threads if image_kind == "sm_61 cubin" else (32, 1, 1)
    for name, args in CUDA_API.items():
        fn = getattr(lib, name)
        fn.argtypes, fn.restype, fn.errcheck = args, I, check_result

    def recheck():
        permit()
        if target != cuda_target(snapshot):
            raise RuntimeError("Surface base or GPU changed during the test")

    bdf = target[2]
    recheck()
    lib.cuInit(0)
    dev, major, minor = I(-1), I(), I()
    lib.cuDeviceGetByPCIBusId(C.byref(dev), bdf)
    address = C.create_string_buffer(32)
    lib.cuDeviceGetPCIBusId(address, len(address), dev)
    if dev.value < 0 or address.value not in (bdf, b"0000" + bdf):
        raise RuntimeError("CUDA returned a different PCI function")
    lib.cuDeviceComputeCapability(C.byref(major), C.byref(minor), dev)
    if (major.value, minor.value) != (6, 1):
        raise RuntimeError("PCI location did not resolve to a Pascal 6.1 device")

    def verify_context():
        selected = I(-1)
        lib.cuCtxGetDevice(C.byref(selected))
        if selected.value != dev.value:
            raise RuntimeError("unexpected CUDA context device")
        recheck()

    ctx, mod, kernel = V(), V(), V()
    targets = (C.c_float * 32)(*TARGETS)
    original = bytes(targets)
    weights = (C.c_float * 32)()
    size = C.sizeof(weights)
    with ExitStack() as cleanup:
        recheck()
        lib.cuCtxCreate_v2(C.byref(ctx), 0, dev)
        cleanup.callback(lib.cuCtxDestroy_v2, ctx)
        verify_context()
        # Both PTX (NUL-terminated) and ELF (embedded NULs) use const void*.
        storage = C.create_string_buffer(image)
        lib.cuModuleLoadData(C.byref(mod), C.cast(storage, V))
        cleanup.callback(lib.cuModuleUnload, mod)
        lib.cuModuleGetFunction(C.byref(kernel), mod, b"step")
        buffers = []
        for host in (weights, targets):
            device = D()
            lib.cuMemAlloc_v2(C.byref(device), size)
            cleanup.callback(lib.cuMemFree_v2, device)
            lib.cuMemcpyHtoD_v2(device, host, size)
            buffers.append(device)
        params = (V * 2)(*(C.addressof(x) for x in buffers))
        verify_context()
        for step, expected in enumerate(step_results(), 1):
            permit()
            lib.cuLaunchKernel(kernel, 1, 1, 1, *block, 0, None, params, None)
            lib.cuCtxSynchronize()
            permit()
            lib.cuMemcpyDtoH_v2(weights, buffers[0], size)
            if bytes(weights) != expected:
                raise RuntimeError(f"numerical mismatch at step {step}")
        lib.cuMemcpyDtoH_v2(targets, buffers[1], size)
        if bytes(targets) != original:
            raise RuntimeError("device targets were modified")
        verify_context()
    recheck()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cubin", type=Path, nargs="?", const=Path(__file__).with_name("step.sm61.cubin"),
                        help="use the checked-in sm_61 kernel or verify an explicit rebuild")
    parser.add_argument("--preflight", action="store_true",
                        help="check cached PCI identity, kernel and driver exports without loading CUDA")
    args = parser.parse_args(argv)
    try:
        image, image_kind = training_image(args.cubin)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    if sys.platform != "darwin":
        print("UNAVAILABLE: this acceptance test requires macOS")
        return 77

    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
    from check_gpu import pci_snapshot
    try:
        path = next((path for path in LIBRARIES if path.is_file()), None)
        if args.preflight:
            return preflight(pci_snapshot, image_kind, path)
        target = cuda_target(pci_snapshot)
        if path is None:
            raise RuntimeError("no macOS CUDA driver library installed")
    except (OSError, RuntimeError, subprocess.SubprocessError) as exc:
        print(f"UNAVAILABLE: {exc}; no GPU commands issued")
        return 77
    try:
        import graphics_health
        from trial_fusion import device_lock
        build = subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=4).strip()
        if build != b"24G720":
            raise ValueError("Unsupported Surface graphics baseline. No CUDA calls.")
        session = subprocess.check_output(["/usr/sbin/sysctl", "-n", "kern.bootsessionuuid"],
                                          timeout=4, text=True).strip()
        with device_lock():
            graphics_health.trial_check(session)
            with graphics_health.live_watch(135, session=session) as watch:
                if target != cuda_target(pci_snapshot):
                    raise RuntimeError("Surface base or GPU changed before loading CUDA")
                watch.permit()
                train(C.CDLL(str(path)), target, image, image_kind, pci_snapshot, permit=watch.permit)
                watch.permit(fresh=True)
                watch.settle_gtx()
    except (OSError, RuntimeError, ValueError, AttributeError, subprocess.SubprocessError) as exc:
        print(f"FAILED: {exc}", file=sys.stderr)
        return 1
    print(f"PASS: GTX 1060 CUDA {image_kind}, 32 coefficients verified at each of 24 updates")
    return 0


if __name__ == "__main__":
    sys.exit(main())
