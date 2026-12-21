"""One recorded Surface only: promote the confirmed native.cfg pair, never start hardware."""
import argparse
from contextlib import redirect_stdout
from hashlib import sha256
import io
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from camera_runtime import PASSIVE_RELEASES, verify_stream_release
from check_native_startup import first_join, startup
from check_station import connection
from front_frame_on_mount import volumes
from native_startup import (COMBO_SCRIPT, NATIVE_SCRIPT, NORMAL_PINS, NORMAL_SCRIPT, RADIO, ROOT, SCRIPT,
                            compose, normal_dispatch, radio_job, replace, trusted)
from normal_front import mounted, new_file
from prepare_live_check import disk
from review_normal_native import NAMES, projected
from review_normal_video import (BASE, DUAL, FRONT, KEY, LIVE, LOADERS, candidate, checked_source,
                                 checked_workspace, review, signature)
from stage_daily import fingerprint
from stage_native import NATIVE, TREE, run as review_media
from undo_radio import replace_config
import undo_station as undo
from update_camera_app import exchange
from usb_gpu_visibility import inventory
from verify_recovery import digest

OTHER = "70f817b238d5da39e1ccef299312ea1aa354646e118397da8103231b7c2991e6"
ADDITIONS = "42444b214ed362823c0893507b69e6b3ebf5cd0e60ed9377d979931247d56459"
HELPER = "undo_station.py"
UNDO_PIN = "3e98bb9bebb8dc671e803b7a7d889422135c8aa7fa9b2f8027cdb2fff512f7d7"
CONFIG = "config.plist"


def projection():
    old = candidate((BASE/"normal-radio-bounded.plist").read_bytes())
    new = projected(old, plistlib.loads((DUAL.profile/CONFIG).read_bytes()),
                    plistlib.loads((NATIVE.profile/CONFIG).read_bytes()))
    native = inventory(NATIVE.profile)
    front = inventory(DUAL.profile) | {CONFIG: undo.BEFORE, KEY: LIVE}
    aliases = {}
    for original, name in NAMES.items():
        prefix = "Kexts/" + original + "/"
        aliases.update({"Kexts/" + name + "/" + path[len(prefix):]: pin
                        for path, pin in native.items() if path.startswith(prefix)})
    if (sha256(old).hexdigest() != undo.BEFORE or sha256(new).hexdigest() != undo.AFTER or
            fingerprint(front) != FRONT or fingerprint(native) != TREE or
            len(aliases) != 5 or fingerprint(aliases) != ADDITIONS or front.keys() & aliases.keys()):
        raise ValueError("Unexpected normal or source configuration")
    return old, new, front, aliases


def inventory_check(esp, front, aliases, *, active=False, complete=False):
    for name, pin in LOADERS.items():
        checked_source(esp/name, pin)
    root = esp/"EFI/OC"
    files = inventory(root)
    base = front | {CONFIG: undo.AFTER} if active else front
    if any(files.get(k) != sha for k, sha in base.items()):
        raise ValueError("Unexpected change to an original EFI file")
    others = {k: v for k, v in files.items() if k not in base and k not in aliases}
    if len(others) != 11 or fingerprint(others) != OTHER:
        raise ValueError("Unrecognized additional EFI files")
    for name in NAMES.values():
        prefix = "Kexts/" + name + "/"
        bundle = root/"Kexts"/name
        expected = {k[len(prefix):]: v for k, v in aliases.items() if k.startswith(prefix)}
        if bundle.is_symlink() or ((active or complete or bundle.exists()) and
                                  (not bundle.is_dir() or inventory(bundle) != expected)):
            raise ValueError("Incomplete or different parallel bundle")
    if active or complete:
        signature(root/"Kexts"/NAMES["OrchardFrontVideo.kext"])


def stage(esp, front, aliases, guard):
    root = esp/"EFI/OC/Kexts"
    inventory_check(esp, front, aliases)
    for source, name in NAMES.items():
        dest = root/name
        if dest.exists():
            continue
        guard()
        with tempfile.TemporaryDirectory(dir=esp, prefix="orchard-stage-") as tmp:
            ready = Path(tmp)/name
            shutil.copytree(NATIVE.profile/"Kexts"/source, ready, symlinks=True, copy_function=shutil.copyfile)
            prefix = "Kexts/" + name + "/"
            if inventory(ready) != {k[len(prefix):]: v for k, v in aliases.items() if k.startswith(prefix)}:
                raise ValueError("Copy failed readback; original config retained")
            guard()
            exchange(ready, dest, exclusive=True)
        inventory_check(esp, front, aliases)
    inventory_check(esp, front, aliases, complete=True)


def switch(esp, kit, proposal, front, aliases, guard, identity, flush):
    """The only activation point. Loss of the USB or network cannot disable local rollback."""
    config = esp/"EFI/OC"/CONFIG
    flush()
    inventory_check(esp, front, aliases, complete=True)
    if undo.state(esp, kit) != "previous" or digest(proposal) != undo.AFTER:
        raise ValueError("Unexpected configuration before switch")
    guard()
    try:
        replace_config(config, proposal, undo.AFTER)
        flush()
        identity()
        inventory_check(esp, front, aliases, active=True)
        if undo.state(esp, kit) != "station":
            raise ValueError("New station configuration not confirmed")
        guard()
    except BaseException:
        identity()
        undo.restore(esp, kit, replace_config)
        flush()
        raise


def startup_inputs(folder, binary):
    radio = ROOT/"radio"
    original = compose((radio/SCRIPT).read_bytes(), (radio/"start-native.sh").read_bytes())
    normal = (radio/"start-normal.sh").read_bytes() + original
    if sha256(normal).hexdigest() != NORMAL_SCRIPT:
        raise ValueError("Unrecognized normal dispatch")
    normal = (radio/"start-bluetooth.sh").read_bytes() + normal
    if sha256(normal).hexdigest() != COMBO_SCRIPT:
        raise ValueError("Unrecognized Bluetooth dispatch")
    checked_source(binary, NORMAL_PINS["normal-boot"])
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", binary], check=True, timeout=10)
    prior, dispatch = folder/"usb.sh", folder/"normal.sh"
    prior.write_bytes(original)
    dispatch.write_bytes(normal)
    subprocess.run(["/bin/sh", "-n", dispatch], check=True, timeout=5)
    return prior, dispatch


def install_startup(binary, dispatch, guard):
    name = "normal-boot"
    pin = NORMAL_PINS[name]
    if not (RADIO/name).exists():
        replace(binary, name, pin, None)
    if not trusted(RADIO/name, pin):
        raise ValueError("Unrecognized helper at destination")
    guard()
    if not normal_dispatch():
        replace(dispatch, SCRIPT, COMBO_SCRIPT, NATIVE_SCRIPT)
    if not radio_job() or not normal_dispatch():
        raise ValueError("Startup dispatch check failed")


def verify_kit(kit):
    checked_source(kit/HELPER, UNDO_PIN)
    return undo.recovery(kit)


def recovery_copy(kit, target, old):
    for name, pin in undo.KIT.items():
        if name != undo.BACKUP:
            shutil.copyfile(checked_source(kit/name, pin), target/name)
    new_file(target/undo.BACKUP, old)
    new_file(target/HELPER, checked_source(ROOT/"tools"/HELPER, UNDO_PIN).read_bytes())
    return verify_kit(target)


def rehearse(esp, kit, proposal, front, aliases):
    root = kit.parent/"copy"
    shutil.copytree(esp/"EFI/OC", root/"EFI/OC", symlinks=True, copy_function=shutil.copyfile)
    for path, pin in LOADERS.items():
        if not (root/path).exists():
            (root/path).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(checked_source(esp/path, pin), root/path)
    def verify():
        if root.is_symlink() or root.stat().st_dev != kit.stat().st_dev:
            raise ValueError("Private copy was redirected")
    stage(root, front, aliases, verify)
    switch(root, kit, proposal, front, aliases, verify, verify, lambda: None)
    undo.restore(root, kit, replace_config)
    inventory_check(root, front, aliases, complete=True)
    print("Actual EFI copy: verified both bundles, station config and exact previous-config recovery.")


def snapshot():
    current = startup()
    result = first_join(*current) if current else None
    if not result:
        raise ValueError("Need the marked native.cfg station on its first join, AC, en1 and idle cameras")
    return result


def flush():
    subprocess.run(["/bin/sync"], check=True, timeout=60)


def mount_guard(esp, identity, pin, writable):
    d = mounted(esp, identity, True)
    if (d.get("Content") != "EFI" or d.get("FilesystemType") != "msdos" or
            d.get("BusProtocol") != "PCI-Express" or d.get("DeviceIdentifier") != "disk0s1" or
            d.get("DiskUUID", "").lower() != pin["partuuid"].lower() or
            d.get("WritableVolume") is not writable or
            (writable and (not os.access(esp/"EFI/OC", os.W_OK) or d.get("FreeSpace", 0) < 16000000))):
        raise ValueError("Require the recorded internal ESP; writable only for explicit install")


def run(mode, esp, binary, *, confirmed=False):
    if mode not in ("review", "prepare", "install", "verify") or (mode == "install" and not confirmed):
        raise ValueError("Installation needs explicit confirmation of auto-join, previews, audio and touch")
    private = checked_workspace()
    if esp.resolve(strict=True) != esp or esp.parent != Path("/Volumes") or not esp.is_mount():
        raise ValueError("Pass the actual internal EFI mount point")
    mounted_paths = volumes()
    if not mounted_paths:
        raise ValueError("Require the recovery stick and distinct internal Linux volume")
    usb, _ = mounted_paths
    usb_id, esp_id = disk(usb), disk(esp)
    kit = usb/"SB2"
    if kit.resolve(strict=True) != kit:
        raise ValueError("Invalid recovery directory")
    before = snapshot() if mode != "verify" else None
    verify_stream_release(PASSIVE_RELEASES)
    review_media("check")
    review(with_station=True)
    old, new, front, aliases = projection()
    with tempfile.TemporaryDirectory(dir=private, prefix="normal-station-") as folder:
        folder = Path(folder)
        local = folder/"rescue"
        local.mkdir()
        pin = recovery_copy(kit, local, old)
        proposal = folder/"station.plist"
        proposal.write_bytes(new)

        def identity():
            mount_guard(esp, esp_id, pin, mode == "install")

        def guard():
            if before:
                with redirect_stdout(io.StringIO()):
                    actual = snapshot()
                if before != actual:
                    raise ValueError("Boot, station, connection or IPv4 address changed")
            if volumes() != mounted_paths:
                raise ValueError("Recovery mounts changed")
            mounted(usb, usb_id, False)
            if mode in ("install", "verify") and verify_kit(kit) != pin:
                raise ValueError("Changed recovery kit")
            identity()

        guard()
        active = mode == "verify"
        inventory_check(esp, front, aliases, active=active)
        if undo.state(esp, local) != ("station" if active else "previous"):
            raise ValueError("Unexpected current configuration")
        if active:
            if not radio_job() or not normal_dispatch():
                raise ValueError("Unverified normal dispatch")
            guard()
            print("Readback: normal station and dual video; exact fallback intact. No boot test.")
            return
        prior, dispatch = startup_inputs(folder, binary)
        rehearse(esp, local, proposal, front, aliases)
        if connection(https=True):
            raise ValueError("No confirmed native station HTTPS traffic")
        guard()
        if mode == "review":
            print("Read-only review passed. No changes to boot media or installed jobs.")
            return
        if mode == "prepare":
            for name in (undo.BACKUP, HELPER):
                if (kit/name).is_symlink():
                    raise ValueError("Linked USB output")
                new_file(kit/name, (local/name).read_bytes())
            flush()
            guard()
            if verify_kit(kit) != pin or undo.state(esp, kit) != "previous":
                raise ValueError("Recovery kit readback failed")
            print("Recovery files verified on USB. Internal EFI remains read-only.")
            return
        if connection(https=True, sustain=True, expected=before[1]):
            raise ValueError("Station did not sustain the original join")
        guard()
        had_dispatch = normal_dispatch()
        try:
            stage(esp, front, aliases, guard)
            install_startup(binary, dispatch, guard)
            switch(esp, local, proposal, front, aliases, guard, identity, flush)
        except BaseException:
            # A marked config must never lose its dispatcher, even if a
            # failing disk prevented automatic config restoration.
            if not had_dispatch and trusted(RADIO/SCRIPT, COMBO_SCRIPT):
                identity()
                if undo.state(esp, local) == "previous":
                    replace(prior, SCRIPT, NATIVE_SCRIPT, COMBO_SCRIPT)
            raise
        print("Normal pair installed; no changes to this session's hardware, boot order or picker.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("mode", choices=("review", "prepare", "install", "verify"))
    parser.add_argument("esp", type=Path)
    parser.add_argument("--helper", type=Path)
    parser.add_argument("--verified-auto-join-previews-audio-touch", action="store_true")
    args = parser.parse_args()
    if args.mode != "verify" and not args.helper:
        parser.error("The exact normal-boot build is required")
    try:
        run(args.mode, args.esp, args.helper.absolute() if args.helper else None,
            confirmed=args.verified_auto_join_previews_audio_touch)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
