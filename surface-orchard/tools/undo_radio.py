"""Undo only Surface Orchard's normal boot plist, from the prepared Ubuntu USB."""
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile

from verify_recovery import digest, find_efi


def inspect(root, kit, pin):
    if digest(kit / "radio-before.plist") != pin["before"]:
        raise ValueError("USB recovery copy failed checksum")
    for name, expected in pin["loaders"].items():
        if digest(root / name) != expected:
            raise ValueError("Bootloader differs from backup; refusing to overwrite")
    cfg = root / "EFI/OC/config.plist"
    if not cfg.exists():
        return "missing"
    current = digest(cfg)
    if current == pin["before"]:
        return "restored"
    if current != pin["after"]:
        raise ValueError("Unknown current configuration; refusing to overwrite")
    return "changed"


def replace_config(cfg, source, expected):
    with tempfile.NamedTemporaryFile(dir=cfg.parent, prefix="radio-", delete=False) as f:
        tmp = Path(f.name)
        try:
            f.write(source.read_bytes())
            f.flush()
            os.fsync(f.fileno())
            if digest(tmp) != expected:
                raise ValueError("Staged file failed checksum")
            os.replace(tmp, cfg)
        finally:
            tmp.unlink(missing_ok=True)
    if digest(cfg) != expected:
        raise ValueError("Installed configuration failed readback")


def main():
    kit = Path(__file__).resolve().parent
    if (platform.system() != "Linux" or os.geteuid() != 0 or
            kit != Path("/cdrom/SB2") or not Path("/sys/firmware/efi").is_dir()):
        raise ValueError("Use sudo in Try Ubuntu from the prepared UEFI USB")
    pin = json.loads((kit / "radio-rollback.json").read_text())
    devices = json.loads(subprocess.check_output(
        ["lsblk", "-Jpo", "PATH,PARTUUID,PARTTYPE,FSTYPE"], text=True))
    dev = find_efi(devices["blockdevices"], pin["partuuid"])
    if not Path(dev).is_block_device() or subprocess.run(
            ["findmnt", "-rn", "-S", dev], stdout=subprocess.DEVNULL).returncode != 1:
        raise ValueError("EFI not identified or already mounted; close any disk manager")
    root = Path(tempfile.mkdtemp(dir="/run", prefix="sb2-undo-"))
    mounted = False
    try:
        subprocess.run(["mount", "-t", "vfat", "-o", "ro,nosuid,nodev,noexec", dev, root], check=True)
        mounted = True
        if inspect(root, kit, pin) != "restored":
            subprocess.run(["mount", "-o", "remount,rw,nosuid,nodev,noexec", dev, root], check=True)
            replace_config(root / "EFI/OC/config.plist", kit / "radio-before.plist", pin["before"])
            os.sync()
    finally:
        if mounted:
            subprocess.run(["umount", root], check=True)
        root.rmdir()
    print("Original OpenCore configuration verified. Shut down, remove USB and start normally.")


if __name__ == "__main__":
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("STOP: " + str(exc))
