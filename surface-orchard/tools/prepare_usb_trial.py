"""Add an opt-in OpenCore trial to the previously prepared Ubuntu stick on macOS."""
import argparse
import json
from pathlib import Path
import plistlib
import shutil
import tempfile

from prepare_live_check import disk
from stage_test_efi import BUNDLE, ROOT, candidate_config, validate_pair
from verify_recovery import digest


def trial_config(original, menu):
    from copy import deepcopy
    baseline = deepcopy(menu)
    entries = baseline["Misc"]["Entries"]
    baseline["Misc"]["Entries"] = []
    if baseline != original or [e["Name"] for e in entries] != ["Ubuntu", "Windows"]:
        raise ValueError("The staged menu is not derived from this baseline")
    cfg = candidate_config(menu)
    cfg["Misc"]["Boot"].update(LauncherOption="Disabled", Timeout=0, ShowPicker=True)
    cfg["Misc"]["Security"]["AllowSetDefault"] = False
    return cfg


def prepare(media, backup, menu_path, validator):
    props = disk(media)
    if (props.get("MountPoint") != str(media) or props.get("Internal") is not False
            or props.get("BusProtocol") != "USB" or not (media / "casper/initrd").is_file()
            or digest(media / "SB2/check.py") != digest(ROOT / "tools/live_recovery_check.py")
            or digest(media / "SB2/verify_recovery.py") != digest(ROOT / "tools/verify_recovery.py")):
        raise ValueError("Not the prepared Ubuntu USB")
    boot = media / "EFI/boot/bootx64.efi"
    grub = media / "boot/grub/grub.cfg"
    existing = {p: digest(p) for p in (boot, grub, media / "EFI/boot/grubx64.efi")}
    oc = media / "EFI/OC"
    script, loader = (media / "SB2" / f for f in ("trial.cfg", "trial.efi"))
    if any(p.exists() for p in (oc, script, loader)):
        raise ValueError("Existing trial or OC directory; nothing overwritten")
    manifest = json.loads((ROOT / "results/marvell-build-verification.json").read_text())
    kext = Path(manifest["kext"]).resolve()
    if (ROOT / "build" not in kext.parents or kext.name != BUNDLE or
            digest(kext / "Contents/MacOS/MarvellW8897Kext") != manifest["kext_sha256"]):
        raise ValueError("Artifact differs from verified build")
    info = plistlib.loads((kext / "Contents/Info.plist").read_bytes())
    if info["IOKitPersonalities"]["MarvellW8897-PCIe"]["MarvellAutoStart"] is not False:
        raise ValueError("Automatic firmware startup is not allowed")
    original = backup / "OC/config.plist"
    cfg = trial_config(plistlib.loads(original.read_bytes()), plistlib.loads(menu_path.read_bytes()))
    with tempfile.TemporaryDirectory(dir=ROOT / "private") as tmp:
        stage = Path(tmp) / "OC"
        shutil.copytree(backup / "OC", stage)
        shutil.copytree(kext, stage / "Kexts" / BUNDLE)
        candidate = stage / "config.plist"
        candidate.write_bytes(plistlib.dumps(cfg, sort_keys=False))
        report = validate_pair(validator.resolve(), original, candidate)
        if not report["no_additional_validation_errors"]:
            raise ValueError("New validator findings; USB unchanged")
        shutil.copytree(stage, oc)
        copied = 0
        for file in stage.rglob("*"):
            if file.is_file():
                if digest(file) != digest(oc / file.relative_to(stage)):
                    raise ValueError("USB file failed readback")
                copied += 1
        bootstrap = backup / "BOOT/bootx64.efi"
        shutil.copyfile(bootstrap, loader)
        if digest(bootstrap) != digest(loader) or any(digest(p) != v for p, v in existing.items()):
            raise ValueError("Loader verification failed")
        # Add the opt-in entry last. GRUB's original menu and default never change.
        content = "if chainloader /SB2/trial.efi; then\n  boot\nfi\n"
        with script.open("x") as handle:
            handle.write(content)
        if script.read_text() != content:
            raise ValueError("GRUB command readback failed")
        print(f"Verified {copied} OpenCore files plus bootstrap on USB. Original Ubuntu loaders unchanged.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("media", "backup", "menu", "validator"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    prepare(args.media.resolve(), args.backup.resolve(), args.menu.resolve(), args.validator)
