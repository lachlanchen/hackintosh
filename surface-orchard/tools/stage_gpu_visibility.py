"""Prepare an offline PCI visibility experiment, not a GPU driver or power command."""
import argparse
import copy
from pathlib import Path
import plistlib

from stage_test_efi import ROOT, validate_pair


def candidate(baseline):
    cfg = copy.deepcopy(baseline)
    if any(e["Enabled"] and "Marvell" in e["BundlePath"] for e in cfg["Kernel"]["Add"]):
        raise ValueError("Start from the non-wireless baseline")
    cut = [e for e in cfg["ACPI"]["Add"] if e["Path"] == "SSDT-RMDGPU.aml"]
    if len(cut) != 1 or not cut[0]["Enabled"]:
        raise ValueError("Expected one active Surface power-off override")
    graphics = cfg["DeviceProperties"]["Add"]["PciRoot(0x0)/Pci(0x2,0x0)"]
    if graphics.get("disable-external-gpu") != b"\1\0\0\0":
        raise ValueError("Unexpected integrated graphics configuration")
    if any("-wegnoegpu" in v.get("boot-args", "").split() for v in cfg["NVRAM"]["Add"].values()):
        raise ValueError("External GPU disabled separately in boot arguments")
    cut[0]["Enabled"] = False
    del graphics["disable-external-gpu"]
    return cfg


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "output", "validator"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    original, output = args.baseline.resolve(), args.output.resolve()
    if any(ROOT / "private" not in p.parents for p in (original, output)):
        raise SystemExit("Private offline paths only")
    data = candidate(plistlib.loads(original.read_bytes()))
    with output.open("xb") as f:
        plistlib.dump(data, f, sort_keys=False)
    check = validate_pair(args.validator.resolve(), original, output)
    if not check["no_additional_validation_errors"]:
        raise SystemExit("Additional validator findings; do not deploy")
    print("Offline only; no additional validator findings. No firmware method executed.")
