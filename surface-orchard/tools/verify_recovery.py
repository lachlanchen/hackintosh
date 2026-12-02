#!/usr/bin/env python3
"""Verify a recovery kit; optionally inspect the EFI from Linux, read-only."""
import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import platform
import re
import stat
import subprocess
import tempfile

EFI_TYPE = "c12a7328-f81f-11d2-ba4b-00a0c93ec93b"
CRITICAL_FILES = ("EFI/OC/config.plist", "EFI/OC/OpenCore.efi", "EFI/BOOT/BOOTx64.efi")


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def safe_file(root, name):
    relative = PurePosixPath(name)
    if not name or relative.is_absolute() or ".." in relative.parts or "\\" in name:
        raise ValueError("Invalid manifest path")
    path = root
    for part in relative.parts:
        path = path / part
        if path.is_symlink():
            raise ValueError("Symlinks are not allowed in the recovery kit")
    if not path.is_file():
        raise ValueError("Missing recovery file: " + name)
    return path


def verify_backup(root):
    manifest = json.loads(safe_file(root, "manifest.json").read_text())
    if manifest.get("format") != 1 or not isinstance(manifest.get("files"), dict):
        raise ValueError("Unsupported recovery manifest")
    critical_names(manifest["files"])
    for name, expected in manifest["files"].items():
        if not isinstance(expected, str) or not re.fullmatch(r"[0-9a-f]{64}", expected):
            raise ValueError("Invalid SHA-256")
        if digest(safe_file(root, name)) != expected:
            raise ValueError("Checksum mismatch: " + name)
    return manifest


def critical_names(files):
    names = {}
    for name in files:
        key = name.casefold()
        if key in names:
            raise ValueError("Ambiguous filename case in EFI backup")
        names[key] = name
    try:
        return [names[name.casefold()] for name in CRITICAL_FILES]
    except KeyError as error:
        raise ValueError("Incomplete EFI backup: " + str(error)) from error


def find_efi(devices, partuuid):
    matches = []

    def visit(items):
        for item in items:
            if str(item.get("partuuid", "")).lower() == partuuid.lower():
                matches.append(item)
            visit(item.get("children", []))

    visit(devices)
    if len(matches) != 1:
        raise ValueError("Expected exactly one EFI partition with the recorded PARTUUID")
    item = matches[0]
    if str(item.get("parttype", "")).lower() != EFI_TYPE or item.get("fstype") != "vfat":
        raise ValueError("Recorded partition is not a FAT EFI System Partition")
    return item["path"]


def check_linux_efi(manifest):
    if platform.system() != "Linux" or os.geteuid() != 0:
        raise ValueError("Use sudo on Ubuntu for --check-efi; no disk is modified")
    inventory = json.loads(subprocess.check_output(
        ["lsblk", "--json", "--paths", "--output", "PATH,PARTUUID,PARTTYPE,FSTYPE"], text=True))
    device = find_efi(inventory["blockdevices"], manifest["efi_partuuid"])
    if not stat.S_ISBLK(os.stat(device).st_mode):
        raise ValueError("EFI device is not a block device")
    mountpoint = Path(tempfile.mkdtemp(prefix="sb2-efi-check-"))
    mounted = False
    try:
        subprocess.run(["mount", "-t", "vfat", "-o", "ro,nosuid,nodev,noexec",
                        device, str(mountpoint)], check=True)
        mounted = True
        files = {name: digest(safe_file(mountpoint, name))
                 for name in critical_names(manifest["files"])}
        return {"device": device, "read_only": True, "files": files,
                "critical_files_match_backup": all(
                    value == manifest["files"][name] for name, value in files.items()),
                "linux_boot_id": Path("/proc/sys/kernel/random/boot_id").read_text().strip()}
    finally:
        if mounted:
            # Never remove a mountpoint if unmounting fails.
            subprocess.run(["umount", str(mountpoint)], check=True)
        mountpoint.rmdir()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--kit", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--check-efi", action="store_true")
    args = parser.parse_args()
    root = args.kit.resolve()
    manifest = verify_backup(root)
    report = {"backup_verified": True, "files_checked": len(manifest["files"]),
              "platform": platform.system(), "restore_performed": False,
              "efi_check": check_linux_efi(manifest) if args.check_efi else None}
    output = json.dumps(report, indent=2) + "\n"
    print(output, end="")
    report_path = root / "recovery-check.json"
    if report_path.is_symlink():
        raise ValueError("Refusing a symlink report destination")
    report_path.write_text(output)


if __name__ == "__main__":
    main()
