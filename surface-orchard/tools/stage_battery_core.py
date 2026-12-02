"""Prepare the optional SB2 telemetry bundle locally. Does not install anything."""
import argparse
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from usb_gpu_visibility import inventory
from verify_recovery import digest
from stage_test_efi import ROOT

PIN = "b32e2e27774115ff081c183167002fc6e572a315e8467b638c5a40990288dbd6"
EXE = "Contents/MacOS/BigSurface"
INFO = "Contents/Info.plist"


def nm(path, flags):
    return set(subprocess.check_output(["xcrun","nm",flags,path],text=True).splitlines())


def stage(built):
    baseline = ROOT/"private/camera-batch/Kexts/BigSurface.kext"
    dest = ROOT/"private/battery-core-trial"
    if (dest.exists() or dest.is_symlink() or built.name != "BigSurface.kext" or
            not built.is_relative_to(ROOT/"build") or digest(baseline/EXE) != PIN):
        raise ValueError("Require a local build, the reviewed combined baseline, and a new private destination")
    base_files = inventory(baseline)
    if not any(p.startswith("Contents/PlugIns/") for p in base_files):
        raise ValueError("Missing boot plug-ins")
    old, new = (plistlib.loads((b/INFO).read_bytes()) for b in (baseline, built))
    for key in ("CFBundleVersion","CFBundleExecutable","CFBundleIdentifier","OSBundleLibraries","IOKitPersonalities"):
        if old[key]!=new[key]:
            raise ValueError(f"Core metadata mismatch: {key}")
    missing=nm(baseline/EXE,"-gjU")-nm(built/EXE,"-gjU")
    extra=nm(built/EXE,"-uj")-nm(baseline/EXE,"-uj")
    kc=Path("/System/Library/KernelCollections/BootKernelExtensions.kc")
    if missing or extra-nm(kc,"-gjU"):
        raise ValueError("Missing baseline export or unresolved new kernel import")
    if b"OrchardReadPacks\0" not in (built/EXE).read_bytes():
        raise ValueError("Core missing battery reader")
    old["IOKitPersonalities"]["Surface Serial Hub"]["OrchardSB2BatteryTrial"]=True
    with tempfile.TemporaryDirectory(dir=dest.parent) as td:
        work=Path(td)/"bundle"
        bundle=work/baseline.name
        shutil.copytree(baseline,bundle)
        shutil.copyfile(built/EXE,bundle/EXE)
        (bundle/INFO).write_bytes(plistlib.dumps(old,sort_keys=False))
        subprocess.run(["codesign","--force","--sign","-",bundle],check=True)
        subprocess.run(["codesign","--verify","--strict",bundle],check=True)
        final=inventory(bundle)
        allowed={EXE, INFO,"Contents/_CodeSignature/CodeResources"}
        if any(base_files.get(p)!=final.get(p) for p in (set(base_files)|set(final))-allowed):
            raise ValueError("Unexpected change outside the core executable, plist and outer signature")
        if dest.exists() or dest.is_symlink():
            raise FileExistsError(dest)
        work.rename(dest)
    return dest/baseline.name


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("built",type=Path)
    print(stage(p.parse_args().built.resolve(strict=True)))
