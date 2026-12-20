"""Direct USB-only Plus variant. A Wi-Fi policy read needs a separate attended request."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess

from fusion_state import ONE_GPU_UUID, require
from independent_devices import PASSIVE_UUID, POLICY_UUID
from stage_front_id import Trial
from stage_plus import PLUS, auto, lease, pace
import stage_plus as plus

SYNC = Trial("sync", lease.base.MANUAL, "Automatic devices with passive IR and policy observation", "-1")
BINARY = "a7194cb684f80d0aadda09e8d000ffd1a737cf43a6c5f94b482d08df594f2911"
TREE = "62eb036c98fbd8c2e145b9ced80665037f634ed077c4e08f450d0b9226f05e33"


def project(original, config):
    key = lease.base.WIFI_BIN
    require(lease.base.fingerprint(original) == plus.TREE and len(original) == 391 and
            sha256(config).hexdigest() == original.get("config.plist") and
            original.get(key) == auto.PINS[key], "Expected the verified Plus profile")
    lease.check_picker(plistlib.loads(config))
    files = original | {key: BINARY}
    require(lease.base.fingerprint(files) == TREE and [k for k in files if files[k] != original[k]] == [key],
            "Only the independent station binary may change")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Sync profile")


def validate(folder, files):
    lease.validate_bundle(folder, files, check, (ONE_GPU_UUID, PASSIVE_UUID, POLICY_UUID),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True, independent=True, policy=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cmd = parser.add_subparsers(dest="action", required=True)
    cmd.add_parser("prepare").add_argument("builds", nargs=2, type=Path, metavar="POLICY_BUILD")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    source = PLUS.profile
    original = lease.inventory(source)
    plus.check(source, original)
    config = (source / "config.plist").read_bytes()
    files = project(original, config)
    if args.action == "prepare":
        inputs = auto.paired(args.builds, lease.base.RADIO, files)
        auto.assemble(source, SYNC.profile, inputs, files, config, validate, check)
    else:
        validate(SYNC.profile, files)
    plus.check(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu() and login_power() is not False, "Verify the Sync menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", SYNC, check, PLUS, plus.check)
    else:
        print("Verified private Sync profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
