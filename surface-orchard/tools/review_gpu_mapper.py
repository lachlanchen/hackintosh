"""Offline-only GP106 mapper profile review. No bootable output or NVRAM access."""
import argparse
import copy
import hashlib
import io
import os
from pathlib import Path
import plistlib
import tempfile
import zipfile

from gp106_aperture import GPU, NEW, OPT_IN, configuration
from stage_test_efi import ROOT, validate_pair
from verify_recovery import digest

ARCHIVE_SIZE = 10412739
ARCHIVE_HASH = "a354b0e6ad39b2f8a998477984b47ba5435e40bf93bb9b0fb75d1515a217d89d"
VARIABLE = "OpenVariableRuntimeDxe.efi"
MEMORY = "OrchardGP106MemoryTrial"
TRIAL = "orchard,gp106-memory-trial"
APPLE = "7C436110-AB2A-4BBB-A880-FE41995C9F82"
VALIDATOR = ROOT / "build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate"
PROFILE = ROOT / "private/gp106-aperture"
DRIVERS = frozenset(s + ".efi" for s in (
    "AudioDxe", "CrScreenshotDxe", "Ext4Dxe", "HfsPlus", "HiiDatabase", "NvmExpressDxe",
    "OpenCanopy", "OpenHfsPlus", "OpenLinuxBoot", "OpenRuntime", "ResetNvramEntry", "ToggleSipEntry"))
MEMORY_FILES = {
    "request-memory": "529638779a800d54a035944503162727ab8590c68b3b52eb337fe98fc4dccf91",
    MEMORY + ".kext/Contents/Info.plist": "4928000ebd87e8ff1d9c4ae4778b6b238c4150523fde0ed51263fd242884a58e",
    MEMORY + ".kext/Contents/MacOS/" + MEMORY: "c271680c3e7a8075ef607aa4bf658c53b71fa2d584957786a2b97641e6cbfa7a",
}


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


def configure_variables(out):
    """Change a private copy or the synthetic VM fixture, never system variables."""
    nv = out["NVRAM"]
    args = nv["Add"][APPLE]["boot-args"].split()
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
    nv["Add"][APPLE]["boot-args"] = " ".join(s for s in args if s != "dart=0")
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


def review(archive, build):
    if os.getuid() == 0 or build.resolve().parent != ROOT/"build":
        raise ValueError("Use a local, unprivileged mapper build")
    if digest(VALIDATOR) != "bb2be1660a286e23262c7b0bd3b517b305cdf7133715db60f47516d2c62bca43":
        raise ValueError("Unexpected local validator")
    release(archive, PROFILE)
    if any((build/key).is_symlink() or digest(build/key) != value for key, value in MEMORY_FILES.items()):
        raise ValueError("Mapper bundle or manual request helper changed")
    probe = PROFILE / ("Kexts/" + NEW + ".kext/Contents/MacOS/" + NEW)
    if (digest(probe) != "74ba685cfd1b3a7a85c3f37b5963d9db1c5609bdec2aa12a9a478e5cd067ac35"
            or digest(probe.parents[1]/"Info.plist") !=
            "321bfbcfc02df605498996bd4303218ec06acbe08c38619729f7a131e0b4d526"):
        raise ValueError("Changed aperture probe")
    base = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
    original = PROFILE/"config.plist"
    profile = plistlib.loads(original.read_bytes())
    if profile != configuration(plistlib.loads(base.read_bytes())):
        raise ValueError("Private aperture profile differs from the expected source")
    with tempfile.TemporaryDirectory(dir=ROOT/"private") as tmp:
        path = Path(tmp)/"offline.plist"
        with path.open("xb") as handle:
            plistlib.dump(candidate(profile), handle, sort_keys=False)
        result = validate_pair(VALIDATOR, original, path)
        if not result["no_additional_validation_errors"]:
            raise ValueError("Additional validation findings. Do not boot this candidate.")
    print("Matched August OpenCore-Mod, runtime, probe, manually gated mapper build and helper.")
    print("Stock validator: same findings as original; fully validated:", result["fully_validated"])
    print("Offline review only. No bootable output, variable writes or proof of isolation.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mod_archive", type=Path)
    parser.add_argument("mapper_build", type=Path)
    args = parser.parse_args()
    review(args.mod_archive, args.mapper_build)
