"""Direct USB radio observations. Neither profile starts a diagnostic at boot."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess

from fusion_state import ONE_GPU_UUID, require
from independent_devices import MAP_UUID, PASSIVE_UUID, POLICY_UUID
from stage_front_id import Trial
from stage_plus import PLUS, auto, lease, pace
import stage_plus as plus

SYNC = Trial("sync", lease.base.MANUAL, "Automatic devices with passive IR and policy observation", "-1")
BINARY = "a7194cb684f80d0aadda09e8d000ffd1a737cf43a6c5f94b482d08df594f2911"
TREE = "62eb036c98fbd8c2e145b9ced80665037f634ed077c4e08f450d0b9226f05e33"
CLOCK = Trial("clock", lease.base.MANUAL, "Automatic devices with passive IR and station timing", "-1")
CLOCK_BINARY = "2290d66c1d090a677c23986c51fd32a3fef62b93f7b68f1be3bc9a87739c9ef5"
CLOCK_TREE = "d05ed3f70d0ac9323495410223d3d90393b197ba88fda5a2e20c496de9960d13"


def project(original, config, *, clock=False):
    key = lease.base.WIFI_BIN
    prior_tree, prior_radio = (TREE, BINARY) if clock else (plus.TREE, auto.PINS[key])
    radio, target = (CLOCK_BINARY, CLOCK_TREE) if clock else (BINARY, TREE)
    require(lease.base.fingerprint(original) == prior_tree and len(original) == 391 and
            sha256(config).hexdigest() == original.get("config.plist") and
            original.get(key) == prior_radio, "Expected the verified predecessor profile")
    lease.check_picker(plistlib.loads(config))
    files = original | {key: radio}
    require(lease.base.fingerprint(files) == target and [k for k in files if files[k] != original[k]] == [key],
            "Only the independent station binary may change")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Sync profile")


def check_clock(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == CLOCK_TREE and
            lease.inventory(folder) == files, "Unexpected Clock profile")


def validate(folder, files, *, clock=False):
    verify, uuid = (check_clock, MAP_UUID) if clock else (check, POLICY_UUID)
    lease.validate_bundle(folder, files, verify, (ONE_GPU_UUID, PASSIVE_UUID, uuid),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True,
                          independent=True, policy=True, clock=clock)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--clock", action="store_true", help="Clock from verified Sync, not Sync from Plus")
    cmd = parser.add_subparsers(dest="action", required=True)
    cmd.add_parser("prepare").add_argument("builds", nargs=2, type=Path, metavar="POLICY_BUILD")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    previous, prior = (SYNC, check) if args.clock else (PLUS, plus.check)
    trial, verify = (CLOCK, check_clock) if args.clock else (SYNC, check)
    source = previous.profile
    original = lease.inventory(source)
    prior(source, original)
    config = (source / "config.plist").read_bytes()
    files = project(original, config, clock=args.clock)

    def review(folder, manifest):
        validate(folder, manifest, clock=args.clock)

    if args.action == "prepare":
        inputs = auto.paired(args.builds, lease.base.RADIO, files)
        auto.assemble(source, trial.profile, inputs, files, config, review, verify)
    else:
        review(trial.profile, files)
    prior(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu() and login_power() is not False, "Verify the menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", trial, verify, previous, prior)
    else:
        print(f"Verified private {trial.slug} profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
