"""Independent Auto plus attended passive IR. Add a direct USB entry, never replace Auto."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess

from fusion_state import ONE_GPU_UUID, require
from independent_devices import PASSIVE_UUID, WIFI_UUID
import stage_auto as auto
from stage_auto import AUTO, lease, pace
from stage_front_id import Trial

PLUS = Trial("plus", lease.base.MANUAL, "Automatic devices with locally approved passive IR", "-1")
TREE = "5a084b179c3ea77b374f613f8611b185d488de04d5949b65f08a52688b1db43c"
PINS = {
    lease.CAMERA_BIN: "8ab7aadd109f20d18a7fece6975401f775d076b2d366e5f762b94c5fb550e523",
    lease.base.APP + "/Contents/Info.plist": "ebfaecb92f44a97046b88e5bb6bc78f4de5321023a7929e960924b1e34a518a3",
}


def project(original, config):
    require(lease.base.fingerprint(original) == auto.TREE and
            original.get("config.plist") == sha256(config).hexdigest(), "Expected the verified Auto profile")
    cfg = plistlib.loads(config)
    props = cfg["DeviceProperties"]["Add"]
    video, = [entry for entry in props.values() if "orchard,independent-video" in entry]
    require(video["orchard,independent-video"] == video.get("orchard,passive-preview") == b"\1" and
            "orchard,independent-passive" not in video and "orchard,station-video" not in video and
            props[lease.base.WLAN].get("orchard,independent-station") == b"\1", "Incorrect independent markers")
    video["orchard,independent-passive"] = b"\1"
    lease.check_picker(cfg)
    data = plistlib.dumps(cfg, sort_keys=False)
    files = original | PINS | {"config.plist": sha256(data).hexdigest()}
    require(len(files) == 391 and lease.base.fingerprint(files) == TREE, "Changed Plus projection")
    return files, data


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Plus profile")


def validate(folder, files):
    lease.validate_bundle(folder, files, check, (ONE_GPU_UUID, PASSIVE_UUID, WIFI_UUID),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True, independent=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cmd = parser.add_subparsers(dest="action", required=True)
    cmd.add_parser("prepare").add_argument("builds", nargs=2, type=Path, metavar="PASSIVE_BUILD")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    source = AUTO.profile
    original = lease.inventory(source)
    auto.check(source, original)
    files, data = project(original, (source / "config.plist").read_bytes())
    if args.action == "prepare":
        inputs = auto.paired(args.builds, lease.base.APP, files)
        auto.assemble(source, PLUS.profile, inputs, files, data, validate, check)
    else:
        validate(PLUS.profile, files)
    auto.check(source, original)
    if args.action in ("check", "publish"):
        pace.checked_media(files, original, args.action == "publish", PLUS, check, AUTO, auto.check)
    else:
        print("Verified private Plus profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
