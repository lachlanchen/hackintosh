#!/usr/bin/env python3
"""Copy an EFI backup to a NEW ordinary folder, never to an EFI partition."""
import argparse
import datetime
import json
from pathlib import Path
import shutil
import uuid

from verify_recovery import critical_names, digest, verify_backup


def prepare(source, destination, partuuid):
    partuuid = str(uuid.UUID(partuuid))
    source = source.resolve()
    destination = destination.absolute()
    if destination.name.lower() in ("efi", "boot", "oc"):
        raise ValueError("Destination must be a new recovery folder, not a boot directory")
    critical_names(["EFI/" + path.relative_to(source).as_posix()
                    for path in source.rglob("*") if path.is_file()])
    for path in source.rglob("*"):
        if path.is_symlink():
            raise ValueError("Backup contains a symlink")
    destination.mkdir(mode=0o700, parents=False, exist_ok=False)
    shutil.copytree(source, destination / "EFI")
    shutil.copyfile(Path(__file__).with_name("verify_recovery.py"), destination / "verify_recovery.py")
    shutil.copyfile(Path(__file__).parents[1] / "docs/RECOVERY.txt", destination / "README.txt")
    files = {path.relative_to(destination).as_posix(): digest(path)
             for path in sorted(destination.rglob("*")) if path.is_file()}
    manifest = {"format": 1, "created_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
                "efi_partuuid": partuuid, "files": files}
    (destination / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    verify_backup(destination)
    return len(files)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--destination", required=True, type=Path)
    parser.add_argument("--efi-partuuid", required=True)
    args = parser.parse_args()
    count = prepare(args.source, args.destination, args.efi_partuuid)
    print(json.dumps({"destination": str(args.destination), "files_verified": count,
                      "boot_files_changed": False, "boot_tested": False}, indent=2))


if __name__ == "__main__":
    main()
