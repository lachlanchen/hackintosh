"""Package the optional power experiment separately; never write an ESP or a USB."""
import argparse
import copy
import json
from pathlib import Path
import plistlib
import shutil
import tempfile

from build_gpu_presence import DSDT_HASH
from stage_experiments import profiles
from stage_test_efi import ROOT, validate_pair
from verify_recovery import digest

TABLE = "SSDT-OGPU.aml"


def power_profile(original, visibility):
    if visibility != profiles(original)["gpu-visibility"]:
        raise ValueError("Not the unmodified Intel-display, GPU-visibility-only profile")
    cfg = copy.deepcopy(visibility)
    if any(e["Path"].casefold() == TABLE.casefold() for e in cfg["ACPI"]["Add"]):
        raise ValueError("Duplicate presence experiment")
    cfg["ACPI"]["Add"].append({"Path": TABLE, "Enabled": True,
                               "Comment": "SB2 cold boot: guarded dGPU presence notification, once"})
    return cfg


def stage(efi, visibility, verified, validator, output):
    private = ROOT / "private"
    if (private not in efi.parents or private not in visibility.parents or
            ROOT / "build" not in verified.parents or output.parent != private or output.exists()):
        raise ValueError("Use a private backup, staged visibility profile, verified build, and new private output")
    compiled = verified / TABLE
    report = json.loads((verified / "report.json").read_text())
    if (report.get("dsdt_sha256") != DSDT_HASH or report.get("aml_sha256") != digest(compiled) or
            report.get("source_sha256") != digest(ROOT / "gpu/acpi/SSDT-OGPU.dsl") or
            report.get("simulated_scenarios") != 14 or report.get("firmware_namespace_checked") is not True or
            report.get("hardware_executed") is not False):
        raise ValueError("Trial AML or its simulation evidence does not match")
    original = efi / "OC/config.plist"
    cfg = power_profile(plistlib.loads(original.read_bytes()),
                        plistlib.loads((visibility / "config.plist").read_bytes()))
    manifest = json.loads((visibility.parent / "readback.json").read_text())
    prefix = visibility.name + "/"
    expected = {k[len(prefix):]: v for k,v in manifest.items() if k.startswith(prefix)}
    def tree(folder):
        if any(p.is_symlink() for p in folder.rglob("*")):
            raise ValueError("Unexpected symlink in boot files")
        return {p.relative_to(folder).as_posix():digest(p) for p in folder.rglob("*") if p.is_file()}
    if (tree(visibility) != expected or "ACPI/" + TABLE in expected or
            expected.get("OpenCore.efi") != digest(efi / "OC/OpenCore.efi")):
        raise ValueError("Visibility boot artifacts changed")
    with tempfile.TemporaryDirectory(dir=private) as tmp:
        candidate = Path(tmp) / "candidate"
        shutil.copytree(visibility, candidate)
        shutil.copyfile(compiled, candidate / "ACPI" / TABLE)
        target = candidate / "config.plist"
        target.write_bytes(plistlib.dumps(cfg, sort_keys=False))
        if not validate_pair(validator, original, target)["no_additional_validation_errors"]:
            raise ValueError("New OpenCore validator findings")
        expected["ACPI/" + TABLE] = digest(compiled)
        expected["config.plist"] = digest(target)
        if tree(candidate) != expected:
            raise ValueError("Expected only one added table and one changed config")
        (candidate / "readback.json").write_text(json.dumps(expected, sort_keys=True)+"\n")
        candidate.rename(output)
    print("Offline only: exact visibility-loader copy plus one AML and its config entry; no new validator findings.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("original_efi","visibility","verified","ocvalidate","output"):
        parser.add_argument(name,type=Path)
    args = parser.parse_args()
    stage(*(p.resolve() for p in vars(args).values()))
