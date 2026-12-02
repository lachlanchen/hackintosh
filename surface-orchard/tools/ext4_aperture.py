"""Stage an opt-in macOS GPU trial on Ubuntu's separate /boot, outside Linux's normal boot paths."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile

from aperture_after_login import inputs
from gp106_aperture import NEW
from prepare_live_check import disk
from publish_aperture_linux import DELTA, inventory
from stage_test_efi import ROOT
from verify_recovery import digest, safe_file, verify_backup

NAME = "OrchardGP106"
PARENT = "OrchardTrials"
HOME_KIT = "home/lachlan/SurfaceBook2-Recovery-2026-11-26"


def identity(boot, installed):
    b, r = disk(boot), disk(installed)
    for path, d in ((boot,b),(installed,r)):
        if (not path.is_mount() or path.resolve() != path or d.get("Internal") is not True
                or d.get("FilesystemType") != "ufsd_ExtFS" or d.get("MountPoint") != str(path)
                or path.stat().st_dev != os.stat(d["DeviceNode"]).st_rdev):
            raise ValueError("Not a distinct mounted internal Linux filesystem")
    entries = [line.partition("#")[0].split() for line in (installed/"etc/fstab").read_text().splitlines()]
    matching = [fields for fields in entries if len(fields) >= 3 and fields[1] == "/boot"]
    if (b.get("Content") != "Linux Filesystem" or b.get("VolumeName") != "boot"
            or b.get("ParentWholeDisk") is None or b["DeviceNode"] == r["DeviceNode"]
            or len(matching) != 1 or matching[0][0].lower() != "uuid="+b["VolumeUUID"].lower()
            or matching[0][2] != "ext4" or not (boot/"grub/grub.cfg").is_file()):
        raise ValueError("Not Ubuntu's configured physical /boot partition")
    return b["DeviceNode"], b["VolumeUUID"], r["VolumeUUID"]


def protected(boot):
    paths = [boot/"grub/grub.cfg", boot/"grub/grubenv", *boot.glob("vmlinuz-*"), *boot.glob("initrd.img-*")]
    if not any(p.name.startswith("vmlinuz-") for p in paths) or not any(p.name.startswith("initrd.img-") for p in paths):
        raise ValueError("Missing Linux kernels or initrds")
    hashes = {}
    for p in paths:
        key = p.relative_to(boot).as_posix()
        path = safe_file(boot,key)
        if not re.fullmatch(r"(grub/grub(env|\.cfg)|(vmlinuz-|initrd\.img-)[a-zA-Z0-9.+~-]+)",key):
            raise ValueError("Unexpected Linux boot filename")
        try:
            hashes[key] = digest(path)
        except PermissionError:
            if path.stat().st_uid != 0 or path.stat().st_dev != boot.stat().st_dev:
                raise ValueError("Unexpected protected Linux file")
            output = subprocess.check_output(["sudo","-n","/usr/bin/shasum","-a","256",str(path)],text=True)
            value, name = output.rstrip("\n").split("  ",1)
            if name != str(path) or not re.fullmatch("[0-9a-f]{64}",value):
                raise ValueError("Checksum readback failed")
            hashes[key] = value
    return hashes


def publish(parent, src, expected, check):
    dst = parent/NAME
    check()
    if inventory(src) != expected:
        raise ValueError("Source failed verification")
    if os.path.lexists(dst):
        if dst.is_symlink() or inventory(dst) != expected:
            raise ValueError("Existing optional trial differs; will not overwrite")
    else:
        need = sum(safe_file(src,k).stat().st_size for k in expected)
        if shutil.disk_usage(parent).free < need + 256*1024**2:
            raise ValueError("Leave at least 256 MiB for Ubuntu kernel updates")
        with tempfile.TemporaryDirectory(prefix=".orchard-stage-", dir=parent) as tmp:
            stage = Path(tmp)/NAME
            shutil.copytree(src,stage,copy_function=shutil.copyfile)
            stage.chmod(0o700)
            if inventory(stage) != expected:
                raise ValueError("Staged files failed verification")
            check()
            if os.path.lexists(dst):
                raise FileExistsError(dst)
            stage.rename(dst)
        subprocess.run(["/bin/sync"],check=True)
    check()
    if inventory(dst) != expected:
        raise ValueError("Final readback failed; do not boot the trial")
    return len(expected)


def run(boot, installed, bundle, write, verify):
    ids = identity(boot,installed)
    inputs(bundle)
    source = ROOT/"private/gp106-aperture"
    backup = installed/HOME_KIT
    handoff = installed/"home/lachlan/Orchard-GPU-Trial"
    spec = json.loads(safe_file(handoff,"handoff.json").read_bytes())
    if (spec["root_uuid"] != ids[2].lower() or spec["kit"] != HOME_KIT or
            digest(safe_file(backup,"manifest.json")) != spec["manifest_sha256"]):
        raise ValueError("Recovery identity differs")
    original = verify_backup(backup)["files"]
    baseline = {k.casefold():v for k,v in original.items()}
    recorded = json.loads((ROOT/"private/experiments/readback.json").read_bytes())
    passive = {k.split("/",1)[1]:v for k,v in recorded.items() if k.startswith("gpu-visibility/")}
    if (not passive or spec["passive"] != passive or set(spec["delta"]) != set(DELTA) or
            any(baseline.get(("EFI/OC/"+k).casefold()) != v for k,v in passive.items() if k != "config.plist") or
            any(digest(safe_file(handoff/"delta",k)) != spec["delta"][k] for k in DELTA)):
        raise ValueError("Reviewed passive profile or handoff differs")
    cfg = plistlib.loads((source/"config.plist").read_bytes())["Misc"]["Boot"]
    expected = passive | spec["delta"]
    if cfg["LauncherOption"] != "Disabled" or cfg["Timeout"] != 5 or inventory(source) != expected:
        raise ValueError("Unexpected trial configuration or payload")
    before = protected(boot)
    def check():
        if identity(boot,installed) != ids or protected(boot) != before:
            raise ValueError("Linux mount or boot files changed")
    if write:
        check()
        parent = boot/PARENT
        if not os.path.lexists(parent):
            if boot.stat().st_uid != 0 or boot.stat().st_mode & 0o022:
                raise ValueError("Expected a root-owned /boot; not creating a staging directory")
            subprocess.run(["sudo","-n","/usr/bin/install","-d","-m","700","-o",str(os.getuid()),parent],check=True)
        if (parent.is_symlink() or not parent.is_dir() or parent.stat().st_uid != os.getuid()
                or parent.stat().st_mode & 0o077 or parent.stat().st_dev != boot.stat().st_dev):
            raise ValueError("Not the private trial directory on verified /boot")
        print(f"{publish(parent,source,expected,check)} trial files verified; no default boot settings changed.")
    elif verify:
        parent = boot/PARENT
        dst = parent/NAME
        if (parent.is_symlink() or dst.is_symlink() or dst.stat().st_dev != boot.stat().st_dev
                or inventory(dst) != expected):
            raise ValueError("On-disk trial does not match the reviewed profile")
        check()
        print(f"Read back all {len(expected)} deployed trial files on the verified Ubuntu /boot.")
    else:
        check()
        print(f"Verified Linux /boot, {len(original)} backup files and {len(expected)} trial sources. No write.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("boot",type=Path)
    p.add_argument("installed",type=Path)
    p.add_argument("bundle",type=Path)
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--publish",action="store_true")
    mode.add_argument("--verify",action="store_true")
    a = p.parse_args()
    if not os.getuid() or a.bundle.name != NEW+".kext":
        p.error("Run as the desktop user with the reviewed aperture build")
    run(a.boot,a.installed,a.bundle.resolve(strict=True),a.publish,a.verify)
