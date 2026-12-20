"""Prepare a separate, explicitly selected USB trial. Never modify an existing profile."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess

from fusion_state import ONE_GPU_UUID, require
from independent_devices import HOME_UUID, PASSIVE_UUID
from stage_front_id import PrimaryTrial
from stage_gp106_cache import verified_app
from stage_sync import CLOCK, CLOCK_TREE, CLOCK_BINARY, check_clock, auto, lease, pace


HOME = PrimaryTrial("home", lease.base.MANUAL, "Independent devices, same primary 36, passive cache", "-1")
BINARY = "88628884cedb3f25195d0eb81d6f09d88e9b0d16fce427b27efa1007bee33289"
CACHE = (18432, "a0cdd3b4c01361ca9bb9dbbb432f24990768031e26e98537cbfa944c2f9de9b6")
TREE = "2315e9a1919082ad6c0b32b20f39ef8c36ccc2aff6c317db224824d8d56c0090"


def project(original, config):
    key = lease.base.WIFI_BIN
    require(len(original) == 391 and lease.base.fingerprint(original) == CLOCK_TREE and
            original.get(key) == CLOCK_BINARY and "Cache.efi" not in original and
            original.get("config.plist") == sha256(config).hexdigest(), "Expected the exact Clock source")
    lease.check_picker(plistlib.loads(config))
    files = original | {key: BINARY, "Cache.efi": CACHE[1]}
    require(lease.base.fingerprint(files) == TREE, "Unexpected Home projection")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Home profile")


def validate(folder, files):
    lease.validate_bundle(folder, files, check, (ONE_GPU_UUID, PASSIVE_UUID, HOME_UUID),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True,
                          independent=True, policy=True, clock=True, home36=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cmd = parser.add_subparsers(dest="action", required=True)
    prep = cmd.add_parser("prepare")
    prep.add_argument("radios", nargs=2, type=Path, metavar="RADIO_BUILD")
    prep.add_argument("readers", nargs=2, type=Path, metavar="Cache.efi")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    source = CLOCK.profile
    original = lease.inventory(source)
    check_clock(source, original)
    config = (source / "config.plist").read_bytes()
    files = project(original, config)
    if args.action == "prepare":
        inputs = auto.paired(args.radios, lease.base.RADIO, files)
        verified_app(args.readers, CACHE)
        inputs["Cache.efi"] = args.readers[0].absolute()
        auto.assemble(source, HOME.profile, inputs, files, config, validate, check)
    else:
        validate(HOME.profile, files)
    check_clock(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu() and login_power() is not False, "Verify the menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", HOME, check, CLOCK, check_clock)
    else:
        print("Verified private Home profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
