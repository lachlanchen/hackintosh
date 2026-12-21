"""Build and check an explicitly linked, PCI-only NVML subset on the Intel Surface."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / "gpu/orchard_ml"
OUT = ROOT / "build/orchard-ml"
LIBRARY = "libOrchardML.dylib"
REV = "c6fd6b460a458e24e73c964986cef582670cd5dd"
HEADER = "511c746edab90132529904e1674eaaa399094c34941b32886e0712bb018b6e98"
WHEEL = "fc0f62c93a180e6b19ab3f95942aca08d6139ed4208968c95863af499605d201"
API = f"https://api.github.com/repos/NVIDIA/nvidia-settings/contents/src/nvml.h?ref={REV}"
READS = {"IOIteratorIsValid", "IOIteratorNext", "IOObjectConformsTo", "IOObjectRelease",
         "IORegistryEntryCreateCFProperty", "IORegistryEntryCreateIterator",
         "IORegistryEntryGetName", "IORegistryEntryGetRegistryEntryID",
         "IOServiceGetMatchingServices", "IOServiceMatching"}


def checked(path, digest):
    if path.is_symlink() or not path.is_file() or path.stat().st_size > 1_000_000:
        raise ValueError(f"Expected a regular input file: {path.name}")
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Unrecognized input: {path.name}")
    return data


def compile_library(work, header):
    local = work / "nvml.h"
    if header is None:
        subprocess.run(["curl", "-q", "--proto", "=https", "-fsSL", "--retry", "1",
                        "--max-time", "120", "--max-filesize", "1000000", "--header",
                        "Accept: application/vnd.github.raw+json", "-o", local, API],
                       check=True, timeout=250)
        checked(local, HEADER)
    else:
        local.write_bytes(checked(header, HEADER))
    base = ["xcrun", "clang", "-arch", "x86_64", "-mmacosx-version-min=15.4",
            "-Wall", "-Wextra", "-Werror", "-std=gnu11", "-fvisibility=hidden",
            "-I", work, "-I", SOURCE, SOURCE / "OrchardML.c"]
    for sanitizer in ("address,undefined", "thread"):
        test = work / "fixture"
        subprocess.run([*base, "-O1", f"-fsanitize={sanitizer}", "-fno-sanitize-recover=all",
                        ROOT / "tests/orchard_ml.c", "-o", test], check=True, timeout=90)
        subprocess.run([test], check=True, timeout=60)
    library = work / LIBRARY
    subprocess.run([*base, "-O2", "-dynamiclib", "-Wl,-reproducible", "-install_name",
                    f"@rpath/{LIBRARY}", SOURCE / "SurfacePCI.c", "-framework", "IOKit",
                    "-framework", "CoreFoundation", "-o", library], check=True, timeout=90)
    imports = subprocess.check_output(["nm", "-ju", library], text=True, timeout=20).splitlines()
    if {s[1:] for s in imports if s.startswith("_IO")} != READS:
        raise ValueError("Unexpected IOKit imports")
    return library


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--header", type=Path, help="pinned nvml.h (default: cached or download)")
    p.add_argument("--client", type=Path, help="also run the pinned nvidia-ml-py wheel against live macOS")
    args = p.parse_args()
    if os.geteuid() == 0 or sys.platform != "darwin" or os.uname().machine != "x86_64":
        p.error("Use a normal account on Intel macOS")
    if OUT.parent.is_symlink() or OUT.is_symlink():
        p.error("Expected a local build directory")
    OUT.mkdir(parents=True, exist_ok=True)
    cached = OUT / "nvml.h"
    with tempfile.TemporaryDirectory(dir=OUT) as directory:
        work = Path(directory)
        library = compile_library(work, args.header or (cached if cached.exists() else None))
        if args.client:
            # Import only the reviewed wheel bytes, never a local module of the same name.
            wheel = work / "client.whl"
            wheel.write_bytes(checked(args.client, WHEEL))
            subprocess.run([sys.executable, "-I", "-B", ROOT / "tests/orchard_ml_live.py",
                            wheel, library], check=True, timeout=60)
        (work / "nvml.h").replace(cached)
        library.replace(OUT / LIBRARY)
    print(f"Built {LIBRARY} in build/orchard-ml. No system installation, CUDA or GPU commands.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit(str(exc)) from exc
