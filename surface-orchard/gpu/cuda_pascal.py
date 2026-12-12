"""Run one small CUDA training test on the physical SB2 GTX 1060 only (77 = unavailable)."""
import argparse
import ctypes as C
from contextlib import ExitStack
import hashlib
from pathlib import Path
import plistlib
import re
import subprocess
import sys

from pascal_step_image import CUBIN_HASH, extract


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
# The CPU checks the closed-form update; it never writes the weights after init.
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


def train(lib, bdf, image, image_kind):
    block = extract(image).threads if image_kind == "sm_61 cubin" else (32,1,1)
    v, i, u, z, p = C.c_void_p, C.c_int, C.c_uint, C.c_size_t, C.c_uint64
    def api(name, *types):
        fn = getattr(lib, name)
        fn.argtypes, fn.restype = types, i
        def call(*args):
            err = fn(*args)
            if err:
                raise RuntimeError(f"{name}: CUDA error {err}")
        return call
    api("cuInit", u)(0)
    dev = i()
    api("cuDeviceGetByPCIBusId", C.POINTER(i), C.c_char_p)(C.byref(dev), bdf)
    major, minor = i(), i()
    api("cuDeviceComputeCapability", C.POINTER(i), C.POINTER(i), i)(C.byref(major), C.byref(minor), dev)
    if (major.value, minor.value) != (6, 1):
        raise RuntimeError("PCI location did not resolve to a Pascal 6.1 device")
    ctx, mod, kernel = v(), v(), v()
    targets = (C.c_float * 32)(*((k-15)/8 for k in range(32)))
    weights = (C.c_float * 32)()
    size = C.sizeof(weights)
    with ExitStack() as cleanup:
        api("cuCtxCreate_v2", C.POINTER(v), u, i)(C.byref(ctx), 0, dev)
        cleanup.callback(api("cuCtxDestroy_v2", v), ctx)
        # Both PTX (NUL-terminated) and ELF (embedded NULs) use const void*.
        storage = C.create_string_buffer(image)
        api("cuModuleLoadData", C.POINTER(v), v)(C.byref(mod), C.cast(storage, v))
        cleanup.callback(api("cuModuleUnload", v), mod)
        api("cuModuleGetFunction", C.POINTER(v), v, C.c_char_p)(C.byref(kernel), mod, b"step")
        buffers = []
        for host in (weights, targets):
            device = p()
            api("cuMemAlloc_v2", C.POINTER(p), z)(C.byref(device), size)
            cleanup.callback(api("cuMemFree_v2", p), device)
            api("cuMemcpyHtoD_v2", p, v, z)(device, host, size)
            buffers.append(device)
        params = (v * 2)(*(C.addressof(x) for x in buffers))
        launch = api("cuLaunchKernel", v, u, u, u, u, u, u, u, v, C.POINTER(v), C.POINTER(v))
        for step in range(1, 25):
            launch(kernel, 1, 1, 1, *block, 0, None, params, None)
            if step in (1, 24):
                api("cuCtxSynchronize")()
                api("cuMemcpyDtoH_v2", v, p, z)(weights, buffers[0], size)
                if not all(abs(w - y*(1-0.75**step)) <= 2e-6 for w,y in zip(weights,targets)):
                    raise RuntimeError(f"numerical mismatch at step {step}")
    print(f"PASS: GTX 1060 CUDA {image_kind}, 24 updates, 32 coefficients checked at steps 1 and 24")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cubin", type=Path, nargs="?", const=Path(__file__).with_name("step.sm61.cubin"),
                        help="use the checked-in sm_61 kernel or verify an explicit rebuild")
    args = parser.parse_args()
    try:
        image, image_kind = training_image(args.cubin)
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    if sys.platform != "darwin":
        print("UNAVAILABLE: this acceptance test requires macOS")
        return 77
    # Without -l ioreg includes descendant names but omits their PCI IDs.
    raw = subprocess.check_output(["/usr/sbin/ioreg","-a","-l","-r","-p","IOService","-n","RP05"], timeout=10)
    bdf, state = surface_endpoint(plistlib.loads(raw) if raw.strip() else [])
    if bdf is None:
        print(f"UNAVAILABLE: {state}; no GPU commands issued")
        return 77
    for path in ("/Library/Frameworks/CUDA.framework/CUDA",
                 "/usr/local/cuda/lib/libcuda.dylib"):
        if Path(path).is_file():
            train(C.CDLL(path), bdf, image, image_kind)
            return 0
    print(f"UNAVAILABLE: GTX 1060 at {bdf.decode()}, no macOS CUDA driver library installed")
    return 77


if __name__ == "__main__":
    sys.exit(main())
