"""Add an independent radio trial to a verified predecessor. Never replace a boot entry."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess
from uuid import UUID

from fusion_state import ONE_GPU_UUID, require
from independent_devices import HOME_UUID, PASSIVE_UUID, READY_UUID, SHARE_UUID, WIRELESS_UUID
from boot_imports import nm
from stage_front_id import PrimaryTrial
import stage_home as home
from stage_home import auto, lease, pace


WIRELESS = PrimaryTrial("wifi", lease.base.MANUAL, "Independent devices, IEEE 802.11, passive cache", "-1")
BINARY = "bf8ef332524e7cb9fe7569cb5b97701becda67f3eb4ece2c4c5199df2129683a"
TREE = "f5c96a512d54e206d962321fc8965f278c0e12de765b09e93be735b865550e9b"
SHARE = PrimaryTrial("share", lease.base.MANUAL, "Independent devices, early peer, passive cache", "-1")
SHARE_BINARY = "1d8a54339bd9c814ef1b5b530a2157670eb8c17bc3f66865e1b74eff5dbb5d70"
SHARE_TREE = "13bed73f4c5ea9e361bd83e2df2decb6a4e30091c14ed5747a082da627abfcf2"
READY = PrimaryTrial("ready", lease.base.MANUAL, "Independent devices, peer setup, passive comparison", "-1")
READY_CACHE = (20480, "4c1be11f1adb09a2926f7683a3ee38664e8408620e80bb3c9e394cedc9d12532")
READY_BINARY = "fdc822ef15b64461c39f25443dfcea3b1fedc13cf7a35f01be86590cbc490c2f"
READY_TREE = "5d58a892e5c202914a3ea2ac4e52e2af4913d0c6ee242a1bc8b07fd693236f6e"
CONTROLLER = {"__ZN17IO80211Controller16getAwdlInterfaceEv",
              "__ZN17IO80211Controller16setAwdlInterfaceEP23IO80211VirtualInterface"}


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


def project(original, config, *, share=False, ready=False):
    key = lease.base.WIFI_BIN
    require(not (share and ready), "Select one predecessor")
    source, binary = (TREE, BINARY) if share else (home.TREE, home.BINARY)
    if ready:
        source, binary = SHARE_TREE, SHARE_BINARY
    require(len(original) == 392 and lease.base.fingerprint(original) == source and
            original.get(key) == binary and original.get("Cache.efi") == home.CACHE[1] and
            original.get("config.plist") == sha256(config).hexdigest(), "Unexpected source profile")
    lease.check_picker(plistlib.loads(config))
    files = original | {key: SHARE_BINARY if share else BINARY}
    if ready:
        files = original | {key: READY_BINARY, "Cache.efi": READY_CACHE[1]}
    expected = READY_TREE if ready else SHARE_TREE if share else TREE
    require(lease.base.fingerprint(files) == expected, "Unexpected Wi-Fi projection")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Wi-Fi profile")


def check_share(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == SHARE_TREE and
            lease.inventory(folder) == files, "Unexpected Share profile")


def check_ready(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == READY_TREE and
            lease.inventory(folder) == files, "Unexpected Ready profile")


def controller_imports(old, new):
    require(len(old) == 1082 and not old.intersection(CONTROLLER) and new == old | CONTROLLER,
            "Only the two reviewed AWDL controller methods may differ")


def validate(folder, files, *, share=False, ready=False):
    key = lease.base.WIFI_BIN
    require(not (share and ready), "Select one radio")
    verify, radio = (check_share, SHARE_UUID) if share else (check, WIRELESS_UUID)
    if ready:
        verify, radio = check_ready, READY_UUID
    lease.validate_bundle(folder, files, verify, (ONE_GPU_UUID, PASSIVE_UUID, radio),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True,
                          independent=True, policy=True, clock=True, home36=True, wireless=True,
                          share=share or ready, ready=ready)
    if ready:
        require(nm(SHARE.profile / key, "-ju") == nm(folder / key, "-ju"), "Unexpected controller imports")
    elif share:
        controller_imports(nm(WIRELESS.profile / key, "-ju"), nm(folder / key, "-ju"))
    else:
        verify_change((home.HOME.profile / key).read_bytes(), (folder / key).read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    profiles = parser.add_mutually_exclusive_group()
    profiles.add_argument("--share", action="store_true", help="Separate early peer trial based on Wi-Fi")
    profiles.add_argument("--ready", action="store_true", help="Named peer setup and read-only cache comparison")
    cmd = parser.add_subparsers(dest="action", required=True)
    prepare = cmd.add_parser("prepare")
    prepare.add_argument("radios", nargs=2, type=Path, metavar="RADIO_BUILD")
    prepare.add_argument("--readers", nargs=2, type=Path, metavar="Cache.efi", help="Two matching Ready readers")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    if args.action == "prepare" and args.ready != bool(args.readers):
        parser.error("Supply --readers exactly for the Ready preparation")
    lease.platform()
    pace.audit.checked_helpers()
    prior, prior_check = (WIRELESS, check) if args.share else (home.HOME, home.check)
    trial, verify = (SHARE, check_share) if args.share else (WIRELESS, check)
    if args.ready:
        prior, prior_check = SHARE, check_share
        trial, verify = READY, check_ready
    source = prior.profile
    original = lease.inventory(source)
    prior_check(source, original)
    config = (source / "config.plist").read_bytes()
    files = project(original, config, share=args.share, ready=args.ready)

    def review(folder, manifest):
        validate(folder, manifest, share=args.share, ready=args.ready)

    if args.action == "prepare":
        inputs = auto.paired(args.radios, lease.base.RADIO, files)
        if args.ready:
            home.verified_app(args.readers, READY_CACHE)
            inputs["Cache.efi"] = args.readers[0].absolute()
        auto.assemble(source, trial.profile, inputs, files, config, review, verify)
    else:
        review(trial.profile, files)
    prior_check(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu() and login_power() is not False, "Verify the menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", trial, verify, prior, prior_check)
    else:
        print(f"Verified private {trial.slug}.cfg profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
