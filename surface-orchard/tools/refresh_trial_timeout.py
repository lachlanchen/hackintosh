"""Upgrade only previously staged GP106 configs and their checksum, not mounted boot media."""
import hashlib
import json
import os
from pathlib import Path
import plistlib
import stat
import tempfile

from gp106_aperture import configuration
from prepare_live_check import disk
from publish_aperture_linux import DELTA, inventory
from stage_test_efi import ROOT, validate_pair


def pinned_configs(base):
    new = configuration(base)
    boot = new["Misc"]["Boot"]
    if (boot["Timeout"] != 5 or not boot["ShowPicker"] or boot["LauncherOption"] != "Disabled"
            or new["Misc"]["Security"]["AllowSetDefault"]):
        raise ValueError("Not the opt-in visible picker")
    encoded = plistlib.dumps(new,sort_keys=False)
    boot["Timeout"] = 0
    return plistlib.dumps(new,sort_keys=False), encoded


def replace(path, previous, wanted):
    if path.is_symlink() or path.read_bytes() != previous:
        raise ValueError("Staging file differs from reviewed input")
    if previous == wanted:
        return
    with tempfile.NamedTemporaryFile(dir=path.parent,delete=False) as f:
        tmp = Path(f.name)
        try:
            f.write(wanted); f.flush(); os.fsync(f.fileno())
            os.fchmod(f.fileno(),stat.S_IMODE(path.stat().st_mode))
        except BaseException:
            tmp.unlink(missing_ok=True)
            raise
    try:
        if path.read_bytes() != previous or tmp.read_bytes() != wanted:
            raise ValueError("Staging input changed during update")
        os.replace(tmp,path)
        if path.read_bytes() != wanted:
            raise ValueError("Staging update failed readback")
    finally:
        tmp.unlink(missing_ok=True)


def refresh(installed):
    original = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
    local = ROOT/"private/gp106-aperture/config.plist"
    package = installed/"home/lachlan/Orchard-GPU-Trial"
    if package.resolve(strict=True) != package:
        raise ValueError("Expected the confined Ubuntu handoff")
    config,manifest = package/"delta/config.plist",package/"handoff.json"
    spec = json.loads(manifest.read_bytes())
    drive = disk(installed)
    if (drive.get("Internal") is not True or drive.get("FilesystemType") != "ufsd_ExtFS" or
            drive.get("VolumeUUID","").lower() != spec["root_uuid"] or
            installed.stat().st_dev != os.stat(drive["DeviceNode"]).st_rdev):
        raise ValueError("Not the previously verified installed Linux filesystem")
    old,new = pinned_configs(plistlib.loads(original.read_bytes()))
    oldhash,newhash = (hashlib.sha256(raw).hexdigest() for raw in (old,new))
    files = inventory(package/"delta")
    if (set(files) != set(DELTA) or spec["delta"].get("config.plist") not in (oldhash,newhash) or
            files["config.plist"] not in (oldhash,newhash) or
            any(files[k] != spec["delta"][k] for k in DELTA[1:]) or local.read_bytes() not in (old,new)):
        raise ValueError("Unknown local candidate; nothing changed")
    with tempfile.TemporaryDirectory(dir=ROOT/"private") as tmp:
        path = Path(tmp)/"config.plist"
        path.write_bytes(new)
        if not validate_pair(ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",original,path)["no_additional_validation_errors"]:
            raise ValueError("Five-second config introduced a validation finding")
    # An interrupted update cannot be published: the existing installer validates the delta first.
    for path in (local,config):
        data = path.read_bytes()
        if data not in (old,new):
            raise ValueError("Config changed during verification")
        replace(path,data,new)
    before = manifest.read_bytes()
    if json.loads(before) != spec:
        raise ValueError("Handoff manifest changed")
    spec["delta"]["config.plist"] = newhash
    replace(manifest,before,json.dumps(spec,sort_keys=True).encode())
    if inventory(package/"delta") != json.loads(manifest.read_bytes())["delta"] or config.read_bytes() != local.read_bytes():
        raise ValueError("Handoff readback mismatch")
    print("Verified both staged GP106 pickers: five seconds, only Timeout changed. No EFI or USB write.")


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("installed_ubuntu",type=Path)
    refresh(parser.parse_args().installed_ubuntu.resolve(strict=True))
