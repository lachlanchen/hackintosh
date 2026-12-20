"""Publish a direct, opt-in automatic AC station / first-open camera profile. No EFI edits."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess
import tempfile

from fusion_state import ONE_GPU_UUID, require
from independent_devices import CAMERA_UUID, WIFI_UUID
from stage_front_id import Trial
import stage_lease_all as lease
import stage_one as one
import stage_pace as pace
import surface_bluetooth as bt

AUTO = Trial("auto", lease.base.MANUAL, "Independent Wi-Fi and color cameras on AC", "-1")
TREE = "5baf057ff428fbdcc8918083f51e3fb71e7e7abcd2ba44f4fd2f1ee49f105a1d"
PINS = {
    lease.CAMERA_BIN: "dc78699eee63986fbcbe4ae5175f67ee54a1782cd86cbfbcfca38c52539f3540",
    lease.base.APP + "/Contents/Info.plist": "55b4345368a191051dee06c30b2431e89740ca0279332ee5f31108eaa1b4c022",
    lease.base.WIFI_BIN: "3c01c12cf4a76114438b67523d104aafe2e824fcf461de0a5cf266a6ca52b56d",
    lease.base.WIFI_INFO: "854fb51cdb9fb547fd48272c02a8c62c3ae9e5e0f738f053c8fda97597fa64b8",
}


def project(original, config):
    require(lease.base.fingerprint(original) == one.TREE and
            original.get("config.plist") == sha256(config).hexdigest() and
            original.get(bt.PLIST) == sha256(bt.payload()).hexdigest(), "Expected the original One profile")
    cfg = plistlib.loads(config)
    # Restore the original daily USB matching. One's codeless personality
    # attached but the controller repeatedly failed HCI initialization.
    require(cfg["Kernel"]["Add"].pop()["BundlePath"] == bt.BUNDLE, "Changed Bluetooth extension")
    props = cfg["DeviceProperties"]["Add"]
    station = props[lease.base.WLAN]
    video, = [entry for entry in props.values() if "orchard,station-video" in entry]
    require(station.get("orchard,peer-home") == video.pop("orchard,station-video") == b"\1",
            "Unexpected station or video tags")
    station["orchard,independent-station"] = b"\1"
    video["orchard,independent-video"] = b"\1"
    lease.check_picker(cfg)
    data = plistlib.dumps(cfg, sort_keys=False)
    files = original | PINS | {"config.plist": sha256(data).hexdigest()}
    del files[bt.PLIST]
    require(len(files) == 391 and lease.base.fingerprint(files) == TREE, "Changed Auto projection")
    return files, data


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Auto profile")


def validate(folder, files):
    lease.validate_bundle(folder, files, check, (ONE_GPU_UUID, CAMERA_UUID, WIFI_UUID),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True, independent=True)


def paired(builds, bundle, files):
    expected = {name: pin for name, pin in files.items() if name.startswith(bundle + "/")}
    roots = [p.absolute() for p in builds]
    for root in roots:
        require(root.parent == lease.base.ROOT / "build" and root.resolve(strict=True) == root,
                "Expected local build directories")
        directory = root / Path(bundle).name
        require(directory.resolve(strict=True) == directory and
                {bundle + "/" + k: v for k, v in lease.inventory(directory).items()} == expected,
                "Build differs from reviewed profile")
    inputs = {name: roots[0] / Path(name).relative_to("Kexts") for name in expected}
    require(len(roots) == 2 and inputs and
            all(not path.samefile(roots[1] / Path(name).relative_to("Kexts")) for name, path in inputs.items()),
            "Need two distinct matching builds")
    return inputs


def prepare(builds, files, data):
    inputs = paired(builds[:2], lease.base.APP, files) | paired(builds[2:], lease.base.RADIO, files)
    assemble(one.ONE.profile, AUTO.profile, inputs, files, data, validate, check)


def assemble(source, target, inputs, files, data, review, verify):
    require(source != target and source.parent == target.parent == AUTO.profile.parent and
            sha256(data).hexdigest() == files.get("config.plist") and
            all(n and not Path(n).is_absolute() and ".." not in Path(n).parts and str(Path(n)) == n
                for n in files), "Invalid independent profile")
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest = Path(tmp) / "OC"
        for name, pin in files.items():
            path = dest / name
            path.parent.mkdir(parents=True, exist_ok=True)
            if name == "config.plist":
                with path.open("xb") as out:
                    out.write(data)
            else:
                lease.board.checked_copy(inputs.get(name, source / name), path, pin)
        review(dest, files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest, target, exclusive=True)
        verify(target, files)


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    cmd = parser.add_subparsers(dest="action", required=True)
    cmd.add_parser("prepare").add_argument("builds", nargs=4, type=Path, metavar="BUILD")
    for name in ("review", "publish", "check"):
        cmd.add_parser(name)
    args = parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    source = one.ONE.profile
    original = lease.inventory(source)
    one.check(source, original)
    files, data = project(original, (source / "config.plist").read_bytes())
    if args.action == "prepare":
        prepare(args.builds, files, data)
    else:
        validate(AUTO.profile, files)
    one.check(source, original)
    if args.action in ("check", "publish"):
        pace.checked_media(files, original, args.action == "publish", AUTO, check, one.ONE, one.check_installed)
    else:
        print("Verified private Auto profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
