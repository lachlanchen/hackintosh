"""Offline-only GP106 mapper profile review. No bootable output or NVRAM access."""
import argparse
import copy
from contextlib import contextmanager
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import shutil
import tempfile
import zipfile

from gp106_aperture import GPU, NEW, OPT_IN, configuration
from gp106_imports import verify
from stage_test_efi import ROOT, validate_pair
from usb_gpu_visibility import inventory
from verify_recovery import digest

ARCHIVE_SIZE = 10412739
ARCHIVE_HASH = "a354b0e6ad39b2f8a998477984b47ba5435e40bf93bb9b0fb75d1515a217d89d"
SAMPLE_HASHES = {
    "Docs/Sample.plist": "c1a3a8a6154bebd624b1033a185f579fba624b313d41161d589d2815b6ade13f",
    "Docs/SampleCustom.plist": "320117baefbbfc4970a1ed67e3b1fcc08152a70432bd74e2cf04961ea5106712",
}
VARIABLE = "OpenVariableRuntimeDxe.efi"
MEMORY = "OrchardGP106MemoryTrial"
MANUAL = "OrchardGP106Qualification"
MANUAL_MARKER = "orchard,gp106-manual-trial"
MANUAL_HELPER = "61079c3cbda6e57b41e15ffd3ea6ebdca9f5062307c8674655a2aa55c16e1bc0"
CAPACITY_HELPER = "4e69d5c6f2a35d37379451fdf57ca9cc8700acff88f19efc46cc7b81b46d8c71"
INVENTORY_HELPER = "013dd3e6ab5028eaa09a8cb1c77afe121fca56482cecf477950877fe67cbea49"
TRIAL = "orchard,gp106-memory-trial"
APPLE = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
VALIDATOR = ROOT / "build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate"
PROFILE = ROOT / "private/gp106-aperture"
DRIVERS = frozenset(s + ".efi" for s in (
    "AudioDxe", "CrScreenshotDxe", "Ext4Dxe", "HfsPlus", "HiiDatabase", "NvmExpressDxe",
    "OpenCanopy", "OpenHfsPlus", "OpenLinuxBoot", "OpenRuntime", "ResetNvramEntry", "ToggleSipEntry"))
HELPER = "529638779a800d54a035944503162727ab8590c68b3b52eb337fe98fc4dccf91"


def release(archive, folder):
    """Compare only the archived X64 components. Never extract or run downloads."""
    if archive.is_symlink() or not archive.is_file() or archive.stat().st_size != ARCHIVE_SIZE:
        raise ValueError("Expected the exact August OpenCore-Mod release archive")
    with archive.open("rb") as stream:
        data = stream.read(ARCHIVE_SIZE + 1)
    if hashlib.sha256(data).hexdigest() != ARCHIVE_HASH:
        raise ValueError("OpenCore-Mod archive hash mismatch")
    directory = folder / "Drivers"
    if directory.is_symlink() or {p.name for p in directory.iterdir()} != DRIVERS:
        raise ValueError("Expected the exact private profile driver inventory")
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        def read(name):
            return z.read("X64/EFI/OC/" + str(name))
        for path in [folder/"OpenCore.efi", *sorted((folder/"Drivers").glob("*.efi"))]:
            if path.is_symlink() or not path.is_file():
                raise ValueError("Unexpected boot component")
            if path.name == "HfsPlus.efi":
                # Not part of OpenCore-Mod. Require the original backup, not a substitution.
                if digest(path) != "a55b5fff36578864ba6792c4c6369c71f6f35b61dd5a853ddf8583cd36c31d8f":
                    raise ValueError("Separate HfsPlus driver changed")
            elif path.read_bytes() != read(path.relative_to(folder)):
                raise ValueError(f"Mismatch against the August release: {path.name}")
        if hashlib.sha256(read("Drivers/" + VARIABLE)).hexdigest() != (
                "73410dce63c3098d021a27f1d9d73247513e3c73b225b9b2b85a78b1fe5271d1"):
            raise ValueError("No matching in-memory variable driver")
        return read("Drivers/" + VARIABLE)


def release_schema(archive):
    """Read only two pinned data files. Never execute a validator from the archive."""
    if archive.is_symlink() or archive.stat().st_size!=ARCHIVE_SIZE or digest(archive)!=ARCHIVE_HASH:
        raise ValueError("Unexpected Mod archive")
    with zipfile.ZipFile(archive) as z:
        samples=[]
        for name,pin in SAMPLE_HASHES.items():
            blob=z.read(name)
            if hashlib.sha256(blob).hexdigest()!=pin:
                raise ValueError("Unexpected Mod schema")
            samples.append(plistlib.loads(blob))
    standard,custom=samples
    schema={k:v for k,v in standard.items() if not k.startswith("#WARNING - ")}
    schema["Misc"]["Serial"]["Custom"]=custom["Misc"]["Serial"]["Custom"]
    if schema["Misc"]["Boot"].pop("SkipCustomEntryCheck",None) is not True:
        raise ValueError("Unexpected Mod boot sample")
    return schema


def check_shape(schema, actual, path=()):
    """Check closed dictionaries and every list entry, including disabled drivers."""
    if type(actual) is not type(schema):
        raise ValueError("Unexpected type in "+"/".join(path))
    if isinstance(schema,dict):
        # Dynamic dictionaries are compared to the exact private input separately.
        if path in (("DeviceProperties","Add"),("DeviceProperties","Delete"),
                    ("NVRAM","Add"),("NVRAM","Delete"),("NVRAM","LegacySchema")):
            return
        if set(schema)!=set(actual):
            raise ValueError("Unexpected fields in "+"/".join(path))
        for key,value in schema.items():
            check_shape(value,actual[key],(*path,key))
    elif isinstance(schema,list):
        if actual and not schema:
            raise ValueError("No list schema in "+"/".join(path))
        for entry in actual:
            check_shape(schema[0],entry,(*path,"*"))


def validate_shapes(schema, source, trial):
    for item in (source,trial):
        check_shape(schema,item)
        if (item["Misc"]["Serial"]["Override"] is not False or
                any(item[k]["Quirks"]["EnableForAll"] is not False for k in ("ACPI","Booter"))):
            raise ValueError("Unexpected Mod quirk or serial override")
    # Preserve plist scalar types even inside the dynamic sections (True == 1 in Python).
    if plistlib.dumps(trial)!=plistlib.dumps(manual_candidate(source)):
        raise ValueError("Unexpected changes outside the manual GPU trial")


HOST_OVERRIDE = "bt-transport-override=0"


def configure_variables(out, *, daily_host=False):
    """Change a private copy or the synthetic VM fixture, never system variables."""
    nv = out["NVRAM"]
    args = nv["Add"][APPLE]["boot-args"].split()
    if daily_host and any(s.startswith("bt-transport") for s in args):
        raise ValueError("Unexpected existing Bluetooth override")
    if (any(nv["Delete"].values()) or nv["LegacySchema"] or nv["LegacyOverwrite"] is not False
            or nv["WriteFlash"] is not True or [s for s in args if s.startswith("dart=")] != ["dart=0"]):
        raise ValueError("Unrecognized boot arguments or variable settings")
    if (out["Misc"]["Boot"]["LauncherOption"] != "Disabled" or out["Misc"]["Boot"]["Timeout"] != 5
            or out["Misc"]["Security"]["AllowSetDefault"] is not False
            or out["UEFI"]["Quirks"]["RequestBootVarRouting"] is not True
            or out["UEFI"]["Quirks"]["ForceOcWriteFlash"] is not False):
        raise ValueError("Unexpected boot selection or routing")
    drivers = out["UEFI"]["Drivers"]
    runtime = [i for i, d in enumerate(drivers) if d["Path"] == "OpenRuntime.efi"]
    if (len(runtime) != 1 or any(d["LoadEarly"] or d["Path"] == VARIABLE for d in drivers)
            or drivers[runtime[0]]["Enabled"] is not True or drivers[runtime[0]]["Arguments"]):
        raise ValueError("Unexpected boot runtime or early load order")

    # Never remove a real variable. If emulation fails, the persisted dart=0
    # can still win; a matching plist is not proof of live IOMMU coverage.
    nv["WriteFlash"] = False
    # No imports. A stale nvram.plist or nvram.fallback is processed before
    # Add, so allowing boot-args to load can silently restore dart=0.
    nv["LegacySchema"] = {}
    # A binding-12 host is not a mapper trial. Preserve its original DMA policy.
    nv["Add"][APPLE]["boot-args"] = (" ".join([*args, HOST_OVERRIDE]) if daily_host else
                                    " ".join(s for s in args if s != "dart=0"))
    drivers[runtime[0]]["LoadEarly"] = True
    drivers.insert(runtime[0], dict(Path=VARIABLE, Arguments="", Enabled=True, LoadEarly=True,
                                    Comment="Private review only: in-memory variables"))
    for driver in drivers:
        if driver["Path"] == "ResetNvramEntry.efi":
            driver["Enabled"] = False


def candidate(original):
    out = copy.deepcopy(original)
    configure_variables(out)
    quirks = out["Kernel"]["Quirks"]
    if quirks["DisableIoMapper"] is not True or quirks["DisableIoMapperMapping"] is not False:
        raise ValueError("Unknown initial mapper settings")
    props = out["DeviceProperties"]["Add"][GPU]
    kernel = out["Kernel"]["Add"]
    if (props != {OPT_IN: b"\1"} or kernel[-1]["BundlePath"] != NEW + ".kext"
            or kernel[-1]["Enabled"] is not True or kernel[-1]["Arch"] != "x86_64"
            or kernel[-1]["MinKernel"] != "24.6.0" or kernel[-1]["MaxKernel"] != "24.6.0"
            or any(MEMORY in k["BundlePath"] for k in kernel)):
        raise ValueError("Unknown aperture probe or duplicate trial")
    quirks["DisableIoMapper"] = False
    props[TRIAL] = b"\1"
    kernel.append(dict(kernel[-1], BundlePath=MEMORY+".kext", ExecutablePath="Contents/MacOS/"+MEMORY,
                       Comment="Manual GP106 memory qualification only, no GPU submission"))
    return out


def manual_candidate(original):
    # Retain the original validation and emulated variable policy but remove
    # both old drivers, including the automatic BAR read and its marker.
    out = candidate(original)
    props = out["DeviceProperties"]["Add"][GPU]
    del props[OPT_IN]
    props[MANUAL_MARKER] = b"\1"
    kernel = out["Kernel"]["Add"]
    old = kernel[-2]
    if (old.get("ExecutablePath") != "Contents/MacOS/"+NEW or
            old.get("PlistPath") != "Contents/Info.plist" or
            any("gp106" in (e["BundlePath"]+" "+e.get("ExecutablePath", "")).casefold() or
                (e["Enabled"] and any(s in e["BundlePath"].casefold() for s in ("marvell", "orchardcamera")))
                for e in kernel[:-2]) or
            sum(k.casefold() == GPU.casefold() for k in out["DeviceProperties"]["Add"]) != 1):
        raise ValueError("Ambiguous GPU entry or concurrent device trial")
    kernel[-2:] = [dict(old, BundlePath=MANUAL+".kext", ExecutablePath="Contents/MacOS/"+MANUAL,
                        Comment="Manual GP106 identity then mapping, no automatic BAR access")]
    return out


def rehearse(folder, profile, variable, legacy, bundle, files):
    """Construct an exact, short-lived payload, with no menu entry or installation."""
    source = ROOT / "private/experiments/gpu-visibility"
    prefix = "gpu-visibility/"
    manifest = json.loads((source.parent/"readback.json").read_bytes())
    expected = {k[len(prefix):]:v for k,v in manifest.items() if k.startswith(prefix)}
    base = ROOT / "private/efi-2026-11-26/EFI/OC"
    if (len(expected) != 380 or inventory(source) != expected or
            any(digest(base/k) != v for k,v in expected.items() if k != "config.plist")):
        raise ValueError("Unexpected private visibility baseline")
    original = dict(expected)
    original["config.plist"] = digest(PROFILE/"config.plist")
    original.update({"Kexts/"+NEW+".kext/"+k:v for k,v in legacy.items()})
    if inventory(PROFILE) != original:
        raise ValueError("Unexpected private aperture payload")
    for name in expected:
        if name == "config.plist":
            continue
        target = folder / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source/name, target)
    shutil.copytree(bundle, folder/"Kexts"/bundle.name, copy_function=shutil.copyfile)
    expected.update({"Kexts/"+bundle.name+"/"+k:v for k,v in files.items()})
    path = folder / "config.plist"
    for name,data in (("Drivers/"+VARIABLE, variable),
                      ("config.plist", plistlib.dumps(manual_candidate(profile), sort_keys=False))):
        with (folder/name).open("xb") as f:
            f.write(data)
        expected[name] = hashlib.sha256(data).hexdigest()
    if inventory(folder) != expected:
        raise ValueError("Temporary manual trial readback differs")
    print(f"Matched {len(expected)} temporary files. No automatic GP106 probe in this copy.")
    return path


def stock_projection(profile, inherited):
    """Validator input only. Never normalize the machine's settings or boot files."""
    c = copy.deepcopy(profile)
    for group in ("ACPI","Booter"):
        if c[group]["Quirks"].pop("EnableForAll", None) is not False:
            raise ValueError("Unexpected OpenCore-Mod quirk")
    value = c["NVRAM"]["Add"][APPLE].pop("csr-active-config", None)
    if not isinstance(value,bytes) or len(value)!=2 or value!=inherited:
        raise ValueError("Unexpected inherited security record")
    return c


def validate_review(original, candidate, validator=VALIDATOR):
    # The shipping validator doesn't recognize two MOD fields. First demand
    # identical diagnostics on the actual files. Then independently demand
    # a clean result on the stock-schema portion of *both* private copies.
    raw=validate_pair(validator, original, candidate)
    if not raw["no_additional_validation_errors"]:
        raise ValueError("Additional validation findings. Do not boot this candidate.")
    initial=plistlib.loads(original.read_bytes())
    inherited=initial["NVRAM"]["Add"][APPLE].get("csr-active-config")
    with tempfile.TemporaryDirectory(dir=candidate.parent) as temp:
        inputs=[]
        for name, data in (("source",initial), ("review",plistlib.loads(candidate.read_bytes()))):
            check=Path(temp)/(name+".plist")
            with check.open("xb") as handle:
                plistlib.dump(stock_projection(data,inherited),handle,sort_keys=False)
            inputs.append(check)
        if not validate_pair(validator,*inputs)["fully_validated"]:
            raise ValueError("Stock-schema projection failed. Do not boot this candidate.")
    return raw


@contextmanager
def reviewed_copy(archive, build, manual=False, *, capacity=False, survey=False):
    if (capacity and survey) or ((capacity or survey) and not manual):
        raise ValueError("Choose one attended manual build")
    if os.getuid() == 0 or build.resolve().parent != ROOT/"build" or build.is_symlink():
        raise ValueError("Use a local, unprivileged mapper build")
    if digest(VALIDATOR) != "bb2be1660a286e23262c7b0bd3b517b305cdf7133715db60f47516d2c62bca43":
        raise ValueError("Unexpected local validator")
    variable = release(archive, PROFILE)
    helper = build/("request-qualification" if manual else "request-memory")
    pin = INVENTORY_HELPER if survey else CAPACITY_HELPER if capacity else MANUAL_HELPER if manual else HELPER
    if helper.is_symlink() or digest(helper) != pin:
        raise ValueError("Manual request helper changed")
    bundle = build/((MANUAL if manual else MEMORY) + ".kext")
    files = verify(bundle, capacity=capacity, survey=survey)
    legacy = verify(PROFILE/"Kexts"/(NEW + ".kext"))
    base = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
    original = PROFILE/"config.plist"
    profile = plistlib.loads(original.read_bytes())
    if profile != configuration(plistlib.loads(base.read_bytes())):
        raise ValueError("Private aperture profile differs from the expected source")
    with tempfile.TemporaryDirectory(dir=ROOT/"private") as tmp:
        if manual:
            path = rehearse(Path(tmp), profile, variable, legacy, bundle, files)
            validate_shapes(release_schema(archive),profile,plistlib.loads(path.read_bytes()))
            print("Matched Mod sample types, inherited serial and boot schema, and exact manual delta.")
        else:
            path = Path(tmp)/"offline.plist"
            with path.open("xb") as handle:
                plistlib.dump(candidate(profile), handle, sort_keys=False)
        result = validate_review(original,path)
        yield path, result


def review(archive, build, manual=False):
    with reviewed_copy(archive, build, manual) as (_, result):
        print("Matched August OpenCore-Mod, runtime, probe, manually gated mapper build and helper.")
        print("Stock validator: same findings as original; fully validated:", result["fully_validated"])
        print("Separate stock-schema copies passed without the three inherited fields. Originals unchanged.")
    print("Offline review only. No bootable output, variable writes or proof of isolation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mod_archive", type=Path)
    parser.add_argument("mapper_build", type=Path)
    parser.add_argument("--manual", action="store_true", help="Review both manual steps, no automatic probe")
    args = parser.parse_args()
    review(args.mod_archive, args.mapper_build, args.manual)
