#!/usr/bin/env python3
"""Create an offline test EFI under private/; never deploy to a boot partition."""
import argparse
import copy
import json
from pathlib import Path
import plistlib
import re
import shutil
import subprocess

from verify_recovery import digest

ROOT = Path(__file__).resolve().parents[1]
BUNDLE = "MarvellW8897Kext.kext"


def candidate_config(config):
    result = copy.deepcopy(config)
    entries = result["Kernel"]["Add"]
    if any("marvell" in item.get("BundlePath", "").lower() for item in entries):
        raise ValueError("Existing Marvell entry requires manual review")
    entries.append({"Arch": "x86_64", "BundlePath": BUNDLE,
                    "Comment": "Experimental SB2 Marvell; manual firmware startup",
                    "Enabled": True, "ExecutablePath": "Contents/MacOS/MarvellW8897Kext",
                    "MaxKernel": "24.99.99", "MinKernel": "24.4.0",
                    "PlistPath": "Contents/Info.plist"})
    return result


def normalized_validation(output, path):
    output = output.replace(str(path), "<config>")
    return re.sub(r" in \d+ ms\.", " in <time> ms.", output)


def validate_pair(validator, original, candidate):
    reports = []
    for path in (original, candidate):
        process = subprocess.run([str(validator), str(path)], capture_output=True, text=True, timeout=30)
        output = process.stdout + process.stderr
        if "only compatible with OpenCore version 1.0.6" not in output:
            raise ValueError("Expected the OpenCore 1.0.6 validator")
        reports.append({"exit_code": process.returncode, "output": output})
    same = (reports[0]["exit_code"] == reports[1]["exit_code"] and
            normalized_validation(reports[0]["output"], original) ==
            normalized_validation(reports[1]["output"], candidate))
    return {"baseline": reports[0], "candidate": reports[1],
            "no_additional_validation_errors": same,
            "fully_validated": reports[0]["exit_code"] == reports[1]["exit_code"] == 0}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--backup", required=True, type=Path)
    parser.add_argument("--kext", required=True, type=Path)
    parser.add_argument("--validator", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    output = args.output.resolve()
    private = (ROOT / "private").resolve()
    if output == private or private not in output.parents:
        raise ValueError("Only a new directory inside this project's private/ is allowed")
    if output.exists():
        raise ValueError("Output already exists; no files were overwritten")
    original = args.backup.resolve() / "OC/config.plist"
    with original.open("rb") as handle:
        config = plistlib.load(handle)
    with (args.kext / "Contents/Info.plist").open("rb") as handle:
        info = plistlib.load(handle)
    if info["IOKitPersonalities"]["MarvellW8897-PCIe"].get("MarvellAutoStart") is not False:
        raise ValueError("Refusing a kext with automatic firmware startup")
    if info["CFBundleIdentifier"] != "brainworks.driver.MarvellW8897":
        raise ValueError("Unexpected driver bundle")
    candidate = candidate_config(config)
    for source in (args.backup, args.kext):
        if any(path.is_symlink() for path in source.rglob("*")):
            raise ValueError("Refusing symlinks in boot artifacts")
    output.mkdir(mode=0o700)
    shutil.copytree(args.backup, output / "EFI")
    shutil.copytree(args.kext, output / "EFI/OC/Kexts" / BUNDLE)
    candidate_path = output / "EFI/OC/config.plist"
    with candidate_path.open("wb") as handle:
        plistlib.dump(candidate, handle, sort_keys=False)
    validation = validate_pair(args.validator.resolve(), original, candidate_path)
    report = {"deployed": False, "boot_tested": False,
              "semantic_change": "Append one manual-start Marvell Kernel.Add entry",
              "original_config_sha256": digest(original),
              "candidate_config_sha256": digest(candidate_path),
              "validation": validation,
              "warning": "Existing modified-OpenCore/SIP findings are preserved, not fixed or waived"}
    (output / "stage-report.json").write_text(json.dumps(report, indent=2) + "\n")
    print(json.dumps({"directory": str(output), "deployed": False,
                      "no_additional_validation_errors": validation["no_additional_validation_errors"],
                      "fully_validated": validation["fully_validated"]}, indent=2))
    if not validation["no_additional_validation_errors"]:
        raise SystemExit("Candidate has new validation differences; do not deploy")


if __name__ == "__main__":
    main()
