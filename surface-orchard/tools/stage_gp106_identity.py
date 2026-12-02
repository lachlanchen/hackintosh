"""Prepare an offline, opt-in GP106 identity trial; no mount, USB write, or installation."""
import argparse
import copy
import json
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import tempfile

from stage_experiments import profiles
from stage_test_efi import ROOT, validate_pair
from usb_gpu_visibility import inventory
from verify_recovery import digest

NAME = "OrchardGP106Identity"
GPU = "PciRoot(0x0)/Pci(0x1C,0x4)/Pci(0x0,0x0)"
MARKER = "orchard,gp106-id-trial"


def candidate(original, visibility):
    if visibility != profiles(original)["gpu-visibility"]:
        raise ValueError("Expected passive GPU-only visibility baseline")
    cfg = copy.deepcopy(visibility)
    props = cfg["DeviceProperties"]["Add"]
    if any(k.lower() == GPU.lower() for k in props):
        raise ValueError("Pre-existing GPU device properties; review first")
    props[GPU] = {MARKER: b"\x01"}
    entries = cfg["Kernel"]["Add"]
    if any(e["BundlePath"].casefold() == (NAME + ".kext").casefold() for e in entries):
        raise ValueError("Duplicate identity probe")
    entries.append({"Arch": "x86_64", "BundlePath": NAME + ".kext", "Enabled": True,
                    "ExecutablePath": "Contents/MacOS/" + NAME, "PlistPath": "Contents/Info.plist",
                    "MinKernel": "24.6.0", "MaxKernel": "24.6.0", "Comment": "One GP106 BOOT0 read"})
    return cfg


def stage(bundle):
    private = ROOT / "private"
    baseline = private / "efi-2026-11-26/EFI/OC/config.plist"
    source = private / "experiments/gpu-visibility"
    final = private / "gp106-identity"
    if (bundle.name != NAME + ".kext" or bundle.parent.parent != ROOT / "build" or
            final.is_symlink() or private.stat().st_dev != ROOT.stat().st_dev):
        raise ValueError("Require local build and private destination")
    files = inventory(bundle)
    info = "Contents/Info.plist"
    exe = "Contents/MacOS/" + NAME
    if set(files) != {info, exe} or files[info] != digest(ROOT / "gpu/gp106/Info.plist"):
        raise ValueError("Unexpected probe bundle")
    header = (bundle / exe).read_bytes()[:32]
    if len(header) != 32 or struct.unpack_from("<4I", header) != (0xfeedfacf, 0x01000007, 3, 11):
        raise ValueError("Expected a thin x86_64 Mach-O kernel extension")
    # Symbol presence is a preflight, not a link, signature or load test.
    imports = set(subprocess.check_output(["xcrun", "nm", "-uj", bundle / exe], text=True).splitlines())
    definitions = set(subprocess.check_output(["xcrun", "nm", "-gjU",
        "/System/Library/KernelCollections/BootKernelExtensions.kc"], text=True).splitlines())
    if not imports or imports - definitions:
        raise ValueError("Unresolved imports in installed boot collection; do not stage")
    expected = {k.removeprefix("gpu-visibility/"): v for k, v in
                json.loads((source.parent / "readback.json").read_bytes()).items()
                if k.startswith("gpu-visibility/")}
    if inventory(source) != expected:
        raise ValueError("Visibility baseline readback mismatch")
    cfg = candidate(plistlib.loads(baseline.read_bytes()), plistlib.loads((source / "config.plist").read_bytes()))
    with tempfile.TemporaryDirectory(dir=private) as tmp:
        path = Path(tmp) / "boot"
        shutil.copytree(source, path)
        shutil.copytree(bundle, path / "Kexts" / bundle.name)
        target = path / "config.plist"
        target.write_bytes(plistlib.dumps(cfg, sort_keys=False))
        result = validate_pair(ROOT / "build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate", baseline, target)
        if not result["no_additional_validation_errors"]:
            raise ValueError("Additional OpenCore validator findings")
        expected.update({"Kexts/" + bundle.name + "/" + f: h for f, h in files.items()})
        expected["config.plist"] = digest(target)
        if inventory(path) != expected:
            raise ValueError("Unexpected boot files")
        if final.exists():
            if final.stat().st_dev != private.stat().st_dev or inventory(final) != expected:
                raise FileExistsError("Existing package differs; no files replaced")
        else:
            os.rename(path, final)
    print(f"Verified {len(expected)} offline files: {final}; no boot device was changed")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("bundle", type=Path)
    stage(p.parse_args().bundle.resolve(strict=True))
