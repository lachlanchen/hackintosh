"""Build and verify a private copy only. No media selection, mounting or driver load."""
import argparse
from collections import Counter
import copy
from hashlib import sha256
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from boot_imports import resolve
from review_gpu_mapper import ROOT, validate_review
from review_normal_video import FINDINGS, normalized_validation
from stage_compute import CAPACITY, CAPACITY_TREE, INVENTORY, INVENTORY_TREE, policy, validate
from stage_daily import fingerprint
from stage_devices import WLAN
from update_camera_app import exchange
from usb_gpu_visibility import inventory
from verify_recovery import digest

NAME = "OrchardRadioQualification"
MARKER = "orchard,8897-map-trial"
TARGET = CAPACITY.with_name("compute-host")
TREE = "9122f636ab33a7b8bd6564facc3af2bff3067c9c042fdc7d42d4dcc488bf5ef8"
SURVEY_TARGET = INVENTORY.with_name("compute-host-inventory")
SURVEY_TREE = "9277ad83885057f6a69efb7e5d99505da48a4ba4fedf4508b9be0a58c96aa57e"
FILES = {
    "Contents/Info.plist": "bb272e173537d2639c38156bcad754b14c60c68d25fe5aa90ad092b2d963e8a3",
    "Contents/MacOS/"+NAME: "10ddde5983098dee5cbb358b3de46a118a0fbdea3d03cde8b6e21eda3c97630c",
}
HELPER = "8288c7f0092691f62a9747112eada9d35834061b4202adc004c2974800302774"
SURVEY_HELPER = "00adead0c9969a7df5ca57e4be83e3275f50b9b287c8dc53f43166c36ec21d4d"
PROVIDERS = {"com.apple.kpi.iokit": 242, "com.apple.kpi.libkern": 64,
             "com.apple.iokit.IOPCIFamily": 4, "com.apple.kpi.mach": 2, "com.apple.kpi.bsd": 1}


def inputs(folder, *, survey=False):
    bundle, helper = folder/(NAME+".kext"), folder/"request-radio-map"
    expected = SURVEY_HELPER if survey else HELPER
    if (folder.resolve(strict=True) != folder or bundle.is_symlink() or helper.is_symlink()
            or not helper.is_file() or digest(helper) != expected or inventory(bundle) != FILES):
        raise ValueError("Require the reviewed radio bundle and manual helper")
    providers = resolve(bundle)
    if (Counter(providers.values()) != PROVIDERS or inventory(bundle) != FILES
            or helper.is_symlink() or digest(helper) != expected):
        raise ValueError("Radio driver imports or input files changed")
    return bundle


def candidate(original):
    policy(original)
    cfg = copy.deepcopy(original)
    properties = cfg["DeviceProperties"]
    if (any(path.casefold() == WLAN.casefold() for path in (*properties["Add"], *properties["Delete"]))
            or any(MARKER in node for node in properties["Add"].values())):
        raise ValueError("Conflicting Marvell properties")
    properties["Add"][WLAN] = {MARKER: b"\1"}
    entries = cfg["Kernel"]["Add"]
    entry = entries[-1]
    if (entry["Arch"] != "x86_64" or entry["PlistPath"] != "Contents/Info.plist"
            or not entry["MinKernel"] == "24.6.0" == entry["MaxKernel"]):
        raise ValueError("Require the recorded kernel range")
    entries.append(dict(entry, BundlePath=NAME+".kext", ExecutablePath="Contents/MacOS/"+NAME,
                        Comment="Manual 8897 host span after GTX release, no radio firmware"))
    return cfg


def manifest(base, original, *, survey=False):
    if (len(base) != 383 or fingerprint(base) != (INVENTORY_TREE if survey else CAPACITY_TREE)
            or base["config.plist"] != sha256(original).hexdigest()):
        raise ValueError("Wrong manual GPU profile for this radio helper")
    new = plistlib.dumps(candidate(plistlib.loads(original)), sort_keys=False)
    files = base | {"config.plist": sha256(new).hexdigest()}
    files.update({"Kexts/"+NAME+".kext/"+k: v for k,v in FILES.items()})
    if len(files) != 385 or {k for k in base if base[k] != files[k]} != {"config.plist"}:
        raise ValueError("Changes outside the radio trial")
    return files, new


def review(folder, *, survey=False):
    source, prior, target, tree = ((INVENTORY, INVENTORY_TREE, SURVEY_TARGET, SURVEY_TREE)
                                   if survey else (CAPACITY, CAPACITY_TREE, TARGET, TREE))
    helper = folder/"request-radio-map"
    if (target.parent.resolve(strict=True) != ROOT/"private" or target.is_symlink()
            or source.is_symlink() or source.parent != target.parent):
        raise ValueError("Require the local private directory")
    bundle = inputs(folder, survey=survey)
    base = inventory(source)
    validate(source, base, tree=prior)
    config = source/"config.plist"
    files, data = manifest(base, config.read_bytes(), survey=survey)
    if fingerprint(files) != tree:
        raise ValueError("Unexpected generated profile")
    with tempfile.TemporaryDirectory(dir=target.parent) as work:
        trial = Path(work)/"checked"
        shutil.copytree(source, trial, symlinks=True, copy_function=shutil.copyfile)
        if inventory(trial) != base:
            raise ValueError("Source profile changed during copy")
        destination = trial/"config.plist"
        destination.unlink()
        with destination.open("xb") as stream:
            stream.write(data)
        shutil.copytree(bundle, trial/"Kexts"/bundle.name, symlinks=True, copy_function=shutil.copyfile)
        if inventory(trial) != files:
            raise ValueError("Unexpected private trial contents")
        report = validate_review(config, destination)
        original = report["baseline"]
        findings = normalized_validation(original["output"], config)
        if (not report["no_additional_validation_errors"] or original["exit_code"] != 1
                or sha256(findings.encode()).hexdigest() != FINDINGS):
            raise ValueError("Validator results changed")
        if (inventory(trial) != files or inventory(source) != base or helper.is_symlink() or
                digest(helper) != (SURVEY_HELPER if survey else HELPER)):
            raise ValueError("Trial inputs changed during review")
        if not target.exists():
            exchange(trial, target, exclusive=True)
    if target.is_symlink() or inventory(target) != files:
        raise ValueError("Existing private copy differs. Nothing replaced.")
    print("385 files verified; 313 radio imports, unchanged picker and original validator findings.")
    print(f"Private {target.name} only. No USB, EFI or device access. Profile:", fingerprint(files))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--inventory", action="store_true", help="require inventory-v1 and its radio helper")
    parser.add_argument("build", type=Path)
    args = parser.parse_args()
    try:
        review(args.build.absolute(), survey=args.inventory)
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        parser.exit(1, "Refused: "+str(exc)+"\n")
