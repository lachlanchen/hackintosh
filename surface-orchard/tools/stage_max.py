"""Add only an explicit GRUB shortcut to an already verified USB audit profile."""
import argparse
from hashlib import sha256
import os
import plistlib
import subprocess

from check_restart import route_present
from fusion_state import require
from orchard_postboot import report
import stage_audit as audit
import stage_lease_all as lease
import stage_work as work
from verify_recovery import digest


# No new profile, saved default or firmware action. A failed chainload
# must return to GRUB, not execute a different previously loaded image.
DIRECT = b"if chainloader /SB2/audit/OpenCore.efi; then\n  boot\nfi\n"


def targets(usb):
    for profile, count, pin in ((audit.AUDIT, 391, audit.TREE), (work.WORK, 388, work.TREE)):
        shortcut = usb/(profile.slug+".cfg")
        folder = usb/"SB2"/profile.slug
        require(lease.base.plain(shortcut) and shortcut.read_bytes() == profile.shortcut and
                folder.resolve(strict=True) == folder, "Different loader or menu")
        files = lease.inventory(folder)
        require(len(files) == count and lease.base.fingerprint(files) == pin, "Changed profile")
        lease.check_picker(plistlib.loads((folder/"config.plist").read_bytes()))


def shortcuts(usb):
    entries = {}
    for path in usb.iterdir():
        if path.suffix.casefold() != ".cfg":
            continue
        require(lease.base.plain(path) and path.name.casefold() not in entries, "Ambiguous shortcut")
        entries[path.name.casefold()] = digest(path)
    return entries


def main(publish=False):
    lease.platform()
    audit.checked_helpers()
    mounted = lease.old.detected_paths()
    before = lease.base.mounted_identity(mounted)
    usb = mounted[0]
    _, protected, _, _ = lease.verify_inputs(*mounted)
    entry = usb/"max.cfg"
    targets(usb)
    original = shortcuts(usb)

    def stable():
        require(lease.base.mounted_identity(mounted) == before and
                all(digest(p) == h for p, h in protected.items()), "Recovery media changed")

    if publish:
        require("max.cfg" not in original and not (usb/"SB2/max").exists(),
                "Existing entry: use check. No overwrite.")
        require(report().get("ac_power") is True and route_present() and work.check_jobs() == 0,
                "Need AC, independent network and daily jobs")
        stable()
        with entry.open("xb") as output:
            require(output.write(DIRECT) == len(DIRECT), "Incomplete shortcut")
            output.flush()
            os.fsync(output.fileno())
        subprocess.run(["/bin/sync"], check=True)
        stable()
        targets(usb)
    require(lease.base.plain(entry) and entry.read_bytes() == DIRECT and
            shortcuts(usb) == original | {"max.cfg": sha256(DIRECT).hexdigest()},
            "Shortcut readback failed. Do not use max.cfg")
    stable()
    print("Verified max.cfg -> /SB2/audit/OpenCore.efi. No second key. Manual hardware checks only.")
    print("Verified 391 audit and 388 work files. Normal startup and audit.cfg defaults unchanged.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("publish", "check"))
    try:
        main(parser.parse_args().action == "publish")
    except (OSError, ValueError, KeyError, TypeError, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: "+str(exc))
