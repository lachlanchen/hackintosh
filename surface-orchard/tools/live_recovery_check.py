"""Run from the Ubuntu live USB. No installation, repair or persistent writes."""
import json
import os
from pathlib import Path
import platform
import subprocess
import tempfile
import uuid

from verify_recovery import check_linux_efi, digest, safe_file, verify_backup


def verify_kit(mountpoint, settings):
    relative = Path(settings["kit"])
    if relative.is_absolute() or ".." in relative.parts or not relative.parts:
        raise ValueError("Invalid kit location")
    root = mountpoint / relative
    if root.resolve() != root or digest(safe_file(root, "manifest.json")) != settings["manifest_sha256"]:
        raise ValueError("Recovery kit does not match the one prepared on this Mac")
    manifest = verify_backup(root)
    report = check_linux_efi(manifest)
    if not report["critical_files_match_backup"]:
        raise ValueError("Internal OpenCore boot files differ from the recovery backup")
    return len(manifest["files"])


def check():
    if platform.system() != "Linux" or not Path("/sys/firmware/efi").is_dir():
        raise ValueError("Start the Ubuntu USB in UEFI mode")
    if os.geteuid() != 0:
        raise ValueError("Run the command with sudo")
    if not Path("/cdrom/.disk/info").is_file() or subprocess.check_output(
            ["findmnt", "-nro", "FSTYPE", "--target", "/"], text=True).strip() != "overlay":
        raise ValueError("Use Try Ubuntu from the USB, not the installed system")
    settings = json.loads(Path(__file__).with_name("machine.json").read_text())
    device = Path("/dev/disk/by-uuid") / str(uuid.UUID(settings["root_uuid"]))
    subprocess.run(["udevadm", "settle", "--timeout=10"], check=True)
    if not device.is_block_device():
        raise ValueError("Installed Ubuntu volume is not visible; do not install or repair anything")
    target = Path(tempfile.mkdtemp(prefix="sb2-ubuntu-", dir="/run"))
    mounted = False
    try:
        subprocess.run(["mount", "-t", "ext4", "-o", "ro,noload,nosuid,nodev,noexec",
                        str(device), str(target)], check=True)
        mounted = True
        return verify_kit(target, settings)
    finally:
        if mounted:
            subprocess.run(["umount", str(target)], check=True)
        target.rmdir()


if __name__ == "__main__":
    try:
        count = check()
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        print("STOP:", exc)
        raise SystemExit(1)
    print(f"PASS: Ubuntu live UEFI boot, {count} backup files and the internal OpenCore boot files verified.")
