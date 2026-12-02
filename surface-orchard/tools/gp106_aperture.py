"""Prepare a private GPU-only profile; publish only with --usb and verified recovery media."""
import argparse
import copy
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from stage_gp106_identity import GPU, MARKER, NAME, candidate
from stage_experiments import profiles
from stage_test_efi import ROOT, validate_pair
from usb_gpu_visibility import inventory, verify_inputs
from prepare_live_check import disk
from verify_recovery import digest

NEW = "OrchardGP106Aperture"
OPT_IN = "orchard,gp106-aperture-trial"
ENTRY = b"if chainloader /SB2/gp106-aperture/OpenCore.efi; then\n  boot\nfi\n"


def metadata():
    info = plistlib.loads((ROOT / "gpu/gp106/Info.plist").read_bytes())
    bid = "art.lazying.driver." + NEW
    info.update(CFBundleIdentifier=bid, CFBundleExecutable=NEW, CFBundleName=NEW)
    driver, = info["IOKitPersonalities"].values()
    driver.update(CFBundleIdentifier=bid, IOClass=NEW, IOMatchCategory=NEW, IOPropertyMatch={OPT_IN:b"\1"})
    info["IOKitPersonalities"] = {"Surface GP106 temporary memory decode": driver}
    return info


def configuration(base):
    cfg = copy.deepcopy(candidate(base, profiles(base)["gpu-visibility"]))
    properties = cfg["DeviceProperties"]["Add"][GPU]
    if properties != {MARKER:b"\1"}:
        raise ValueError("Unexpected GPU properties")
    cfg["DeviceProperties"]["Add"][GPU] = {OPT_IN:b"\1"}
    # This profile is explicitly selected; its inner picker should not then wait forever.
    cfg["Misc"]["Boot"]["Timeout"] = 5
    entry = cfg["Kernel"]["Add"][-1]
    if entry["BundlePath"] != NAME + ".kext":
        raise ValueError("Unexpected baseline probe")
    entry.update(BundlePath=NEW + ".kext", ExecutablePath="Contents/MacOS/" + NEW,
                 Comment="GPU only: conditional D0 memory decode and one identity read")
    return cfg


def stage(bundle):
    base = ROOT / "private/efi-2026-11-26/EFI/OC"
    passive = ROOT / "private/experiments/gpu-visibility"
    final = ROOT / "private/gp106-aperture"
    if bundle.parent.parent != ROOT / "build" or bundle.name != NEW+".kext" or final.exists():
        raise ValueError("Require local build and new private output")
    info = "Contents/Info.plist"
    binary = "Contents/MacOS/" + NEW
    files = inventory(bundle)
    if set(files) != {info,binary} or plistlib.loads((bundle/info).read_bytes()) != metadata():
        raise ValueError("Unexpected bundle")
    def nm(flags, path):
        return set(subprocess.check_output(["xcrun","nm",flags,path],text=True).splitlines())
    imports = nm("-uj", bundle/binary)
    if not imports or imports - nm("-gjU","/System/Library/KernelCollections/BootKernelExtensions.kc"):
        raise ValueError("BootKC import check failed")
    import json
    expected = {k.split("/",1)[1]:v for k,v in json.loads((passive.parent/"readback.json").read_bytes()).items()
                if k.startswith("gpu-visibility/")}
    original = base / "config.plist"
    if inventory(passive) != expected or expected["OpenCore.efi"] != digest(base/"OpenCore.efi"):
        raise ValueError("Changed passive trial")
    with tempfile.TemporaryDirectory(dir=final.parent) as tmp:
        profile = Path(tmp) / "boot"
        shutil.copytree(passive,profile)
        shutil.copytree(bundle,profile/"Kexts"/bundle.name)
        cfg = profile / "config.plist"
        cfg.write_bytes(plistlib.dumps(configuration(plistlib.loads(original.read_bytes())),sort_keys=False))
        expected["config.plist"] = digest(cfg)
        expected.update({"Kexts/"+bundle.name+"/"+k:v for k,v in files.items()})
        if inventory(profile) != expected or not validate_pair(
                ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",original,cfg)["no_additional_validation_errors"]:
            raise ValueError("Profile failed validation")
        profile.rename(final)
    print(f"{len(expected)} offline boot files verified. No hardware commands or USB changes.")


def publish(usb, installed, reviewed):
    part, protected, _, original = verify_inputs(usb, installed)
    root = ROOT / "private/gp106-aperture"
    target, entry = usb / "SB2/gp106-aperture", usb / "aperture.cfg"
    baseline = usb / "SB2/radio-before.plist"
    cfg = root / "config.plist"
    expected_cfg = configuration(plistlib.loads(baseline.read_bytes()))
    if (reviewed.parent.parent != ROOT/"build" or reviewed.name != NEW+".kext" or
            plistlib.loads(cfg.read_bytes()) != expected_cfg or
            plistlib.loads((reviewed/"Contents/Info.plist").read_bytes()) != metadata()):
        raise ValueError("Unexpected review inputs")
    bundle = inventory(reviewed)
    if set(bundle) != {"Contents/Info.plist", "Contents/MacOS/"+NEW}:
        raise ValueError("Unexpected kext payload")
    expected = original | {"config.plist": digest(cfg)}
    expected.update({"Kexts/"+reviewed.name+"/"+k:v for k,v in bundle.items()})
    if inventory(root) != expected:
        raise ValueError("Private profile differs from reviewed GPU build or baseline")
    def verify_medium():
        live = disk(usb)
        if (any(not part.get(k) or part[k] != live.get(k) for k in ("MountPoint","DeviceIdentifier","VolumeUUID"))
                or usb.stat().st_dev != os.stat(live["DeviceNode"]).st_rdev or
                any(digest(p) != h for p,h in protected.items())):
            raise ValueError("Mount identity or recovery files changed; do not boot this entry")
    verify_medium()
    if target.exists() or entry.exists():
        if not target.is_dir() or not entry.is_file() or entry.read_bytes() != ENTRY or inventory(target) != expected:
            raise FileExistsError("Existing profile or shortcut differs; no overwrite")
        verify_medium()
        return len(expected)
    with tempfile.TemporaryDirectory(prefix=".aperture-",dir=target.parent) as tmp:
        p = Path(tmp) / "profile"
        shutil.copytree(root,p,copy_function=shutil.copyfile)
        subprocess.run(["/bin/sync"],check=True)
        if inventory(p) != expected:
            raise ValueError("USB profile readback failed")
        verify_medium()
        if target.exists() or entry.exists():
            raise FileExistsError("Destination appeared during staging")
        p.rename(target)
        with entry.open("xb") as f:
            f.write(ENTRY); f.flush(); os.fsync(f.fileno())
        subprocess.run(["/bin/sync"],check=True)
        verify_medium()
        if inventory(target) != expected or entry.read_bytes() != ENTRY:
            raise ValueError("Final readback failed; do not select the new entry")
    print(f"Verified {len(expected)} USB files and /aperture.cfg. Default boot unchanged.")
    return len(expected)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    modes = p.add_mutually_exclusive_group(required=True)
    modes.add_argument("--info",type=Path)
    modes.add_argument("--stage",type=Path)
    modes.add_argument("--usb",nargs=3,type=Path,metavar=("KINGSTON","INSTALLED_UBUNTU","REVIEWED_KEXT"))
    a = p.parse_args()
    if a.info:
        with a.info.open("xb") as f:
            plistlib.dump(metadata(),f)
    elif a.stage:
        stage(a.stage.resolve(strict=True))
    else:
        publish(*(v.resolve(strict=True) for v in a.usb))
