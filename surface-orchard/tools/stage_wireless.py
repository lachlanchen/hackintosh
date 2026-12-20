"""Add a separate Wi-Fi trial to a verified Home USB. Never replace a boot entry."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess
from uuid import UUID

from fusion_state import ONE_GPU_UUID, require
from independent_devices import HOME_UUID, PASSIVE_UUID, WIRELESS_UUID
from stage_front_id import PrimaryTrial
import stage_home as home
from stage_home import auto, lease, pace


WIRELESS = PrimaryTrial("wifi", lease.base.MANUAL, "Independent devices, IEEE 802.11, passive cache", "-1")
BINARY = "bf8ef332524e7cb9fe7569cb5b97701becda67f3eb4ece2c4c5199df2129683a"
TREE = "f5c96a512d54e206d962321fc8965f278c0e12de765b09e93be735b865550e9b"


def verify_change(previous, candidate):
    """Compare independently compiled images, never patch a binary on disk."""
    require(sha256(previous).hexdigest() == home.BINARY and sha256(candidate).hexdigest() == BINARY,
            "Unexpected source or wireless binary")
    # LC_UUID and the two 32-bit auto-medium arguments, publication and link update.
    ranges = ((0x488, UUID(HOME_UUID).bytes, UUID(WIRELESS_UUID).bytes),
              (0x52bf, bytes.fromhex("bf20000000"), bytes.fromhex("bf80000000")),
              (0x53e7, bytes.fromhex("be20000000"), bytes.fromhex("be80000000")))
    cursor = 0
    for offset, old, new in ranges:
        end = offset + len(old)
        require(previous[cursor:offset] == candidate[cursor:offset] and
                previous[offset:end] == old and candidate[offset:end] == new, "Unexpected medium change")
        cursor = end
    require(previous[cursor:] == candidate[cursor:], "Unexpected code after medium change")


def project(original, config):
    key = lease.base.WIFI_BIN
    require(len(original) == 392 and lease.base.fingerprint(original) == home.TREE and
            original.get(key) == home.BINARY and original.get("Cache.efi") == home.CACHE[1] and
            original.get("config.plist") == sha256(config).hexdigest(), "Expected the exact Home source")
    lease.check_picker(plistlib.loads(config))
    files = original | {key: BINARY}
    require(lease.base.fingerprint(files) == TREE, "Unexpected Wi-Fi projection")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Wi-Fi profile")


def validate(folder, files):
    key = lease.base.WIFI_BIN
    lease.validate_bundle(folder, files, check, (ONE_GPU_UUID, PASSIVE_UUID, WIRELESS_UUID),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True,
                          independent=True, policy=True, clock=True, home36=True, wireless=True)
    verify_change((home.HOME.profile / key).read_bytes(), (folder / key).read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cmd = parser.add_subparsers(dest="action", required=True)
    cmd.add_parser("prepare").add_argument("radios", nargs=2, type=Path, metavar="RADIO_BUILD")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    source = home.HOME.profile
    original = lease.inventory(source)
    home.check(source, original)
    config = (source / "config.plist").read_bytes()
    files = project(original, config)
    if args.action == "prepare":
        inputs = auto.paired(args.radios, lease.base.RADIO, files)
        auto.assemble(source, WIRELESS.profile, inputs, files, config, validate, check)
    else:
        validate(WIRELESS.profile, files)
    home.check(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu() and login_power() is not False, "Verify the menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", WIRELESS, check, home.HOME, home.check)
    else:
        print("Verified private Wi-Fi profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
