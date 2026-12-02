"""Stage only a boot picker plist in private/. Never mount or write an ESP."""
import argparse
import copy
import json
from pathlib import Path
import plistlib
import re
import subprocess
import uuid

from stage_test_efi import ROOT, validate_pair
from verify_recovery import digest

LOADERS = {"Ubuntu": ("Linux", "ubuntu/shimx64.efi"),
           "Windows": ("Windows", "Microsoft/Boot/bootmgfw.efi")}


def partition_path(chosen, running, esp):
    match = re.match(r"^(PciRoot\(.+?/NVMe\([^)]*\))/HD\(\d+,GPT,([0-9A-Fa-f-]{36}),", chosen)
    if (not match or match[2].lower() != running["DiskUUID"].lower()
            or running["ParentWholeDisk"] != esp["ParentWholeDisk"] or esp["Content"] != "EFI"):
        raise ValueError("Booted macOS and requested EFI are not on the same identified NVMe disk")
    block = esp["DeviceBlockSize"]
    offset, size = esp["PartitionMapPartitionOffset"], esp["TotalSize"]
    if block <= 0 or min(offset, size) <= 0 or offset % block or size % block:
        raise ValueError("Invalid ESP geometry")
    part = re.fullmatch(re.escape(esp["ParentWholeDisk"]) + r"s([1-9]\d*)", esp["DeviceIdentifier"])
    if not part:
        raise ValueError("Expected a physical GPT partition identifier")
    guid = str(uuid.UUID(esp["DiskUUID"])).upper()
    return f"{match[1]}/HD({part[1]},GPT,{guid},0x{offset//block:X},0x{size//block:X})"


def menu_config(original, prefix):
    config = copy.deepcopy(original)
    entries = config["Misc"]["Entries"]
    if entries:
        raise ValueError("Existing custom entries need review")
    for name, (flavour, loader) in LOADERS.items():
        path = prefix + "/" + ("\\" + "EFI/" + loader).replace("/", "\\")
        entries.append(dict(Arguments="", Auxiliary=False, Comment="", Enabled=True,
                            Flavour=flavour, Name=name, Path=path, TextMode=False))
    return config


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backup", type=Path, required=True, help="Private baseline EFI directory")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--physical-store", required=True, help="Booted macOS physical partition, e.g. disk0s3")
    parser.add_argument("--esp", required=True, help="Internal EFI partition identifier")
    parser.add_argument("--gfxutil", type=Path, required=True)
    parser.add_argument("--validator", type=Path, required=True)
    args = parser.parse_args()
    private = (ROOT / "private").resolve()
    output, backup = args.output.resolve(), args.backup.resolve()
    if private not in output.parents or private not in backup.parents:
        raise ValueError("Only offline private directories are permitted")
    config_file = backup / "OC/config.plist"
    for _, loader in LOADERS.values():
        if not (backup / loader).is_file():
            raise ValueError("Missing loader in the baseline: " + loader)
    def disk(part):
        return plistlib.loads(subprocess.check_output(["diskutil", "info", "-plist", part]))
    def gfx(*args_):
        return subprocess.check_output([str(args.gfxutil), *args_], text=True).strip()
    prefix = partition_path(gfx("-d", "IODeviceTree:/chosen", "boot-device-path"),
                            disk(args.physical_store), disk(args.esp))
    baseline = plistlib.loads(config_file.read_bytes())
    if any("marvell" in e["BundlePath"].lower() for e in baseline["Kernel"]["Add"]):
        raise ValueError("Do not combine a driver trial with the boot menu test")
    candidate = menu_config(baseline, prefix)
    for entry in candidate["Misc"]["Entries"]:
        path = entry["Path"]
        if gfx("-c", gfx("-c", path)).casefold() != path.casefold():
            raise ValueError("Loader device path failed EFI binary round trip")
    output.mkdir(mode=0o700, exist_ok=False)
    candidate_file = output / "config.plist"
    candidate_file.write_bytes(plistlib.dumps(candidate, sort_keys=False))
    validation = validate_pair(args.validator.resolve(), config_file, candidate_file)
    (output / "stage-report.json").write_text(json.dumps({
        "deployed": False, "boot_tested": False, "baseline_sha256": digest(config_file),
        "candidate_sha256": digest(candidate_file), "validation": validation}, indent=2) + "\n")
    if not validation["no_additional_validation_errors"]:
        raise ValueError("New validation findings; do not deploy")
    print("Staged two primary entries; EFI paths round-trip and validator findings match the baseline.")


if __name__ == "__main__":
    main()
