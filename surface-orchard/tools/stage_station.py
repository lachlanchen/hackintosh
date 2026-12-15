"""Check a station build, prepare privately or explicitly add a non-default USB profile."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from uuid import UUID

from check_restart import route_present, verify_media
from check_startup import radio_job
from native_layout import Image, load_commands
from orchard_postboot import (BINDING_5_UUID, BINDING_UUID, SCAN_BINDING_UUID, JOIN_BINDING_UUID,
                              PERSONAL_BINDING_UUID, CHANNEL_BINDING_UUID, SESSION_BINDING_UUID,
                              RECOVERY_BINDING_UUID, report)
from stage_daily import VIDEO_TREE, fingerprint
from stage_devices import BASE_PINS, WIFI_BIN, WIFI_INFO, settings, validate
from stage_front_id import DUAL, Trial
from trial_devices import ATTACH, IMAGE, PINS, TOOL, station_snapshot
from update_camera_app import exchange
from usb_gpu_visibility import inventory
from verify_native_imports import verify
from verify_recovery import digest

STATION = Trial("station", DUAL.driver, "Color cameras and manual station binding", "-5")
STATION_FILES = {
    WIFI_BIN: "eee75a034700d274305eed442e342f37fb80189d51280434f87793dea50d1244",
    WIFI_INFO: "460d7ca899e3254422852b3ff770bb1457949492a80b66eed9637f0f89d94765",
}
SOURCES = {path: path.split(".kext/")[1] for path in STATION_FILES}
RADIO_6 = "b22cd3328ae2c1007da9a3afa0e2d3b4663a31ea4ce97e4e6128b8cfc82f7855"
RADIO_7 = "12390ec3f864cc41667637292e99a2d15a45575b584d5e13abe750c335391134"
RADIO_8 = "3c767e8a57ede115b98f42b1b12d5eff718b0ddd4f50b3012631ef28d81459c2"
RADIO_9 = "dd9b27365fd6f4b7dbe78802db8a6dfe1ba9efd5c650c5056dea86358dedb305"
RADIO_10 = "2ffc313c0c26c0a7c11b5cf0ffae9d9ab3a0be35b39ee8668cea81e8553e6410"
RADIO_11 = "c6b4145b2d5fe7069c6e4b9df8414dc262f8a692a309f8e61cd6a25ef2b2b5f1"
RADIO_12 = "a7917c5014c0e8826e6fdea98d77ba70a67031878302c53a1aea8d913cf05bee"
# Offline only: this does not admit the candidate to a startup or attachment path.
RADIO_13 = "2a712312c9d7836220624977f3fc1d8c6195a26df976ce0bbaee15b7684c5dfe"
TOGGLE_UUID = "FBFADD32-A089-3180-A00A-9B3E387BACC9"
RADIO_14 = "576b681fe863d19945ec84df4a6ad5dc9fbdcec6dd241d4c0fb96281b34bf3b5"
COMPACT_UUID = "47C2FFD5-9472-3A01-981B-78EA8610E196"
RADIO_15 = "69560ed05f3cf1017c7e1f7305375ad666021be5a7842dbbe919bcb86b537435"
BUFFER_UUID = "B2CE06EC-0E5A-3D97-B25C-35D04BBF5891"
RADIO_16 = "419313678356899007a34430766d6fc805ef720385a7a082d60244e7f4827d40"
MAPPED_INFO = "9b8b65354e295105a696334d4e4f921cf7686c4437c902247085cfaf924d6cc6"
MAPPED_UUID = "35581FE5-1CDA-3691-A980-78CC9D08FEB6"
RADIO_17 = "1c4f9485c2099c65a3840bfc37a1730a2dc9a8825aba760e1fd717e63cc11738"
CLOCK_INFO = "63aa63b245a4f66af0fe106dc111f4ba5e3f587804b018ccac9616e10fb669a4"
CLOCK_UUID = "FF7EA82F-99B5-3E45-AE09-024E96745327"


def expected(video, config):
    if (len(video) != 385 or fingerprint(video) != VIDEO_TREE or
            any(video.get(key) != pin for key, pin in BASE_PINS.items()) or
            sha256(config).hexdigest() != video["config.plist"]):
        raise ValueError("Unqualified dual color profile")
    encoded = settings(plistlib.loads(config), include_ir=False)
    files = video | STATION_FILES | {"config.plist": sha256(encoded).hexdigest()}
    return encoded, files


def verify_build(bundle, *, revision=7):
    binaries = {5:STATION_FILES[WIFI_BIN], 6:RADIO_6, 7:RADIO_7, 8:RADIO_8, 9:RADIO_9,
                10:RADIO_10, 11:RADIO_11, 12:RADIO_12, 13:RADIO_13, 14:RADIO_14, 15:RADIO_15,
                16:RADIO_16, 17:RADIO_17}
    if revision not in binaries:
        raise ValueError("Unknown wireless revision")
    pins = STATION_FILES | {WIFI_BIN: binaries[revision]}
    mapped = revision in (16, 17)
    if mapped:
        pins[WIFI_INFO] = CLOCK_INFO if revision == 17 else MAPPED_INFO
    identity = {5:BINDING_5_UUID, 6:BINDING_UUID, 7:SCAN_BINDING_UUID,
                8:JOIN_BINDING_UUID, 9:PERSONAL_BINDING_UUID, 10:CHANNEL_BINDING_UUID,
                11:SESSION_BINDING_UUID, 12:RECOVERY_BINDING_UUID, 13:TOGGLE_UUID,
                14:COMPACT_UUID, 15:BUFFER_UUID, 16:MAPPED_UUID, 17:CLOCK_UUID}[revision]
    if (bundle.resolve(strict=True) != bundle or
            inventory(bundle) != {path: pins[key] for key, path in SOURCES.items()}):
        raise ValueError("Expected the exact 24G720 station build and property list")
    image = Image(bundle/SOURCES[WIFI_BIN], 11)
    ids = [str(UUID(bytes=image.data[p+8:p+24])).upper()
           for cmd, p in load_commands(image.data, 0) if cmd == 0x1b]
    tags = (f"binding-{revision}", f"AttachStationV{revision}")
    if mapped:
        tags += ("device-v1", "OrchardStationMapper", "IOPCIUseDeviceMapper",
                 "AppleVTDDeviceMapper", "orchard,station-mapped")
    if revision == 17:
        tags += ("orchard,station-clock",)
    if (ids != [identity] or b"/Users/" in image.data or
            any(image.data.count(s.encode()+b"\0") != 1 for s in tags)):
        raise ValueError("Unexpected native UUID, debug paths or activation revision")
    imports = 936 if mapped else 930 if revision >= 8 else 929
    if verify(bundle, archived=revision==5, mapped=mapped, clock=revision==17) != imports:
        raise ValueError("Native imports changed")
    print(f"Binding-{revision} binary, plist, manual gate and {imports} imports verified. No radio access.")


def stage(bundle, kingston, installed, *, publish=False, check=False):
    folder = STATION.profile
    parent = folder.parent
    if (os.getuid() == 0 or parent.resolve(strict=True) != parent or parent.stat().st_uid != os.getuid() or
            parent.stat().st_mode & 0o077 or DUAL.profile.is_symlink() or folder.is_symlink()):
        raise ValueError("Need the original private staging tree as the desktop user")
    if publish:
        raise ValueError("Archived binding-5 is no longer published. Use the corrected lab trial.")
    if subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"],text=True).strip() != "24G720":
        raise ValueError("Select one operation on the recorded 24G720 build")
    if not radio_job() or ATTACH.is_symlink() or digest(ATTACH) != PINS[ATTACH]:
        raise ValueError("Unexpected normal radio job or manual helper")
    verify_build(bundle, revision=5)
    verify_media(kingston, installed, DUAL)
    video = inventory(DUAL.profile)
    encoded, files = expected(video, (DUAL.profile/"config.plist").read_bytes())
    if check:
        validate(folder, files)
        if (kingston/"station.cfg").read_bytes() != STATION.shortcut:
            raise ValueError("Unexpected station shortcut")
        validate(kingston/"SB2"/STATION.slug, files)
        print("Verified archived station.cfg. Do not activate this radio.")
        return
    if not folder.exists():
        with tempfile.TemporaryDirectory(dir=parent) as temp:
            new = Path(temp)/"station"
            shutil.copytree(DUAL.profile, new, symlinks=True, copy_function=shutil.copyfile)
            if inventory(new) != video:
                raise ValueError("Color profile changed during staging")
            for key, path in SOURCES.items():
                shutil.copyfile(bundle/path, new/key, follow_symlinks=False)
            (new/"config.plist").write_bytes(encoded)
            validate(new, files)
            exchange(new, folder, exclusive=True)
    validate(folder, files)
    print("Private station candidate: 385 files, only two radio files and config changed.")
    print("No IR probe, GPU change, USB write, activation or reboot.")


def check_boot():
    """Read-only guide for the original Surface. Never guess a disk from its mount name."""
    from front_frame_on_mount import volumes
    if os.getuid() == 0:
        raise ValueError("Run as the desktop user, not root")
    current = report()
    if current["macos_build"] != "24G720":
        raise ValueError("This station build is pinned to 24G720")
    if current["marvell_build"] == "native-binding-trial":
        print("Station driver already loaded. No repeat boot. Inspect ./orchard wifi.")
        if current["native_gate"] not in ("waiting", "matching"):
            return 77
        station_snapshot(current)
        return 0
    if current["marvell_build"] == "native-attach-blocked":
        print("Retired radio on this boot. Do not attach it.")
    mounted = volumes()
    if not mounted:
        print("Need the distinct Kingston and internal Ubuntu volumes mounted. No disk selected.")
        return 77
    bundle = (STATION.profile/WIFI_INFO).parents[1]
    stage(bundle, *mounted, check=True)
    for path in (ATTACH, TOOL, IMAGE):
        mode = os.R_OK if path == IMAGE else os.R_OK | os.X_OK
        if path.is_symlink() or not path.is_file() or not os.access(path, mode) or digest(path) != PINS[path]:
            raise ValueError("Missing or changed station helper or firmware. Do not start the trial.")
    latest = report()
    if (volumes() != mounted or not route_present() or latest["ac_power"] is not True or
            latest["intel_accelerator_attached"] is not True or latest["boot_session"] != current["boot_session"]):
        print("Need stable media, AC, the Intel accelerator and active independent en1 route.")
        return 77
    print("The archived station profile is for comparison only. Use ./orchard check-lab-boot.")
    return 77


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("wifi", type=Path)
    actions = p.add_mutually_exclusive_group()
    for option in ("prepare-private", "add-reviewed-usb", "check-usb"):
        actions.add_argument("--"+option, nargs=2, type=Path, metavar=("KINGSTON", "INSTALLED_UBUNTU"))
    args = p.parse_args()
    try:
        source = args.wifi.absolute()
        volumes = args.prepare_private or args.add_reviewed_usb or args.check_usb
        if volumes:
            stage(source, *(v.resolve(strict=True) for v in volumes),
                  publish=bool(args.add_reviewed_usb), check=bool(args.check_usb))
        else:
            verify_build(source)
    except (ValueError, OSError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
