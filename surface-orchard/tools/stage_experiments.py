"""Assemble private, separately chainloadable test folders. Never write boot media."""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import tempfile

from stage_gpu_visibility import candidate as gpu_config
from stage_test_efi import BUNDLE, ROOT, candidate_config, validate_pair
from verify_recovery import digest


def profiles(original):
    wifi, gpu = candidate_config(original), gpu_config(original)
    wifi["Kernel"]["Add"][-1].update(MinKernel="24.6.0", MaxKernel="24.6.0")
    for cfg in (wifi, gpu):
        cfg["Misc"]["Boot"].update(LauncherOption="Disabled", Timeout=0, ShowPicker=True)
        cfg["Misc"]["Security"]["AllowSetDefault"] = False
    return {"wifi-names": wifi, "gpu-visibility": gpu}


def stage(efi, validator, destination):
    private = ROOT / "private"
    if private not in efi.resolve().parents or destination.resolve().parent != private:
        raise ValueError("Use a private local backup and a new private destination")
    if destination.exists():
        raise FileExistsError(destination)
    info = json.loads((ROOT / "results/scan-list/marvell-build-verification.json").read_text())
    bundle = Path(info["kext"]).resolve()
    if (ROOT / "build" not in bundle.parents or bundle.name != BUNDLE or
            digest(bundle / "Contents/MacOS/MarvellW8897Kext") != info["kext_sha256"] or
            info["automatic_firmware_start"] is not False):
        raise ValueError("Not the verified manual-start scan-list build")
    src = efi / "OC"
    original = src / "config.plist"
    with tempfile.TemporaryDirectory(dir=private) as tmp:
        kit = Path(tmp) / "experiments"
        kit.mkdir(mode=0o700)
        for name,cfg in profiles(plistlib.loads(original.read_bytes())).items():
            out = kit / name
            out.mkdir()
            for directory in ("ACPI", "Drivers", "Kexts", "Resources", "Tools"):
                shutil.copytree(src / directory, out / directory)
            shutil.copyfile(src / "OpenCore.efi", out / "OpenCore.efi")
            if name == "wifi-names":
                shutil.copytree(bundle, out / "Kexts" / BUNDLE)
            path = out / "config.plist"
            path.write_bytes(plistlib.dumps(cfg, sort_keys=False))
            if not validate_pair(validator, original, path)["no_additional_validation_errors"]:
                raise ValueError("New validator findings: " + name)
        lines = ["set timeout=-1", "menuentry 'Return to Ubuntu GRUB' {", "  configfile /boot/grub/grub.cfg", "}"]
        for name,label in (("wifi-names","Marvell network names (manual radio start)"),
                           ("gpu-visibility","GTX 1060 PCI visibility (no Marvell trial)")):
            lines += [f"menuentry '{label}' {{", f"  if chainloader /SB2/experiments/{name}/OpenCore.efi; then",
                      "    boot", "  fi", "}"]
        (kit / "menu.cfg").write_text("\n".join(lines)+"\n")
        manifest = {str(p.relative_to(kit)):digest(p) for p in sorted(kit.rglob("*")) if p.is_file()}
        (kit / "readback.json").write_text(json.dumps(manifest, sort_keys=True)+"\n")
        kit.rename(destination)
    print("Offline only: two isolated loader directories; no extra validator findings. Not boot-tested.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("baseline_efi","ocvalidate","output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    stage(args.baseline_efi.resolve(), args.ocvalidate.resolve(), args.output.resolve())
