"""Review two pairs of private builds. Optionally retain a non-bootable kit for this Mac."""
import argparse
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from uuid import UUID

import build_peer_device as peer
from device_dialogs import peer_command
from fusion_state import require
from gp106_board_copy import POWER_HELPER
from gp106_imports import POWER_FENCED, POWER_STATE, verify as verify_gpu
from review_normal_video import private_folder
from stage_wireless import GPU_BIN, RELAY, RELAY_BINARY, RELAY_TREE, check_relay, lease, nm
from update_camera_app import exchange
from update_menu import LABEL, owned, verify as verify_menu
from verify_recovery import digest

ROOT = lease.base.ROOT
WIFI_BIN = lease.base.WIFI_BIN
GPU = lease.board.KEXT
RADIO = lease.base.RADIO
STATION = "FDB2E777-5E82-324C-B676-6380707393E0"
STATION_DIGEST = "df2a5ad1456e7f02f3dd7fae4de97817014c46bdbb4a72f080a7527d4753d478"
CLIENT_DIGEST = "b624713dc29a0e831dcfbd283b819c528fdb7a991f4ecd62a611d97b653a81bf"
BUTTON_DIGEST = "00ad2f031306d09f8d11a29df753bfcd55f217ed5660e09b59fa2a1f765b58a6"
PROJECTION = "8b1970951b9a4b80466a7d1c0033d02ad0fc648c847f3100e4b0eb0cfc19b822"
KIT = "station-review-1"
DRIVER_FILES = ("config.plist", WIFI_BIN, GPU_BIN, RADIO + "/Contents/Info.plist", GPU + "/Contents/Info.plist")
HELPERS = {
    "OrchardWiFi": "139646b95795b2173ecf2b67ce89d70ded01b59f1073a1833d7a0cf23061c837",
    "request-peer": CLIENT_DIGEST, "peer-consent": BUTTON_DIGEST, "request-power": POWER_HELPER,
}


def projection(files, station):
    require(len(files) == 391 and lease.base.fingerprint(files) == RELAY_TREE and
            files.get(WIFI_BIN) == RELAY_BINARY and files.get(GPU_BIN) == POWER_STATE[1] and
            station == STATION_DIGEST, "Expected unchanged Relay and the reviewed radio")
    return files | {WIFI_BIN: station, GPU_BIN: POWER_FENCED[1]}


def paired(inputs, name, original):
    bundles = []
    for root in inputs:
        bundle = root.absolute() / Path(name).name
        require(bundle.parent.parent == ROOT / "build" and bundle.resolve(strict=True) == bundle,
                "Use two local build directories, without symlinks")
        bundles.append(bundle)
    first, second = bundles
    files = lease.inventory(first)
    binary = "Contents/MacOS/" + first.stem
    require(files == lease.inventory(second) and set(files) == {"Contents/Info.plist", binary} and
            all(not (first / key).samefile(second / key) for key in files) and
            files["Contents/Info.plist"] == original[name + "/Contents/Info.plist"],
            "Two independent matching builds with original personalities required")
    return first / binary, files[binary]


def compile_request(folder, identity, *, dialog=False, expected=None, wake=False, durable=False):
    # Compile a matching user client twice, never launch or install it.
    args = peer_command(identity, dialog=dialog, wake=wake, durable=durable)
    outputs = []
    for sub in ("one", "two"):
        name = "peer-consent" if wake and dialog else "request-peer"
        target = folder / (sub + ("-dialog" if dialog else "")) / name
        target.parent.mkdir()
        subprocess.run([*args, "-o", target], check=True, timeout=120)
        require(identity.encode() in target.read_bytes(), "Missing exact station UUID")
        outputs.append(digest(target))
    if expected is None:
        expected = BUTTON_DIGEST if dialog else CLIENT_DIGEST
    require(outputs[0] == outputs[1] == expected, "Unreviewed desktop client")
    return outputs[0]


def menu_probe(root, identity):
    require(identity == STATION, "Not the isolated menu candidate")
    build_menu(root, identity)


def build_menu(root, identity):
    source = root / "menu"
    source.mkdir()
    for path in sorted((ROOT / "menu").glob("*.swift")):
        require(path.resolve(strict=True) == path, "Unexpected menu source")
        shutil.copyfile(path, source / path.name)
    binary = root / "OrchardWiFi"
    args = ["/usr/bin/xcrun", "swiftc", "-swift-version", "5", "-O", *sorted(source.glob("*.swift"))]
    for framework in ("AppKit", "IOKit", "CoreBluetooth", "IOBluetooth", "CoreWLAN", "Security"):
        args.extend(["-framework", framework])
    subprocess.run([*args, "-Xlinker", "-sectcreate", "-Xlinker", "__TEXT", "-Xlinker", "__info_plist",
                    "-Xlinker", ROOT / "menu/Info.plist", "-o", binary], check=True, timeout=240)
    subprocess.run(["/usr/bin/codesign", "--force", "-s", "-", "--identifier", LABEL, binary],
                   check=True, timeout=15)
    contents = verify_menu(binary)
    # The shared catalog embeds each UUID once. Require the actual classifier
    # to accept the exact bytes and reject the adjacent negative fixture.
    keys = subprocess.check_output([binary, "--test-refresh", "--test-station-keys"], timeout=30).splitlines()
    require(identity.encode() in contents and keys.count(UUID(identity).hex.encode()) == 1,
            "Missing isolated station or profile test")
    for mode in ("native-power", "airpods", "autojoin"):
        subprocess.run([binary, "--test-" + mode], check=True, timeout=30)
    require(verify_menu(binary) == contents, "Menu changed during checks")
    return binary


def kit_manifest(expected):
    # The private kit is a delta, not a second OpenCore installation.
    require(len(expected) == 391 and lease.base.fingerprint(expected) == PROJECTION,
            "Unreviewed combined profile")
    return {name: expected[name] for name in DRIVER_FILES} | {
        "helpers/" + name: pin for name, pin in HELPERS.items()}


def check_kit(folder, expected):
    pins = kit_manifest(expected)
    require(not owned(folder, directory=True).st_mode & 0o077, "Private review folder required")
    for name in pins:
        info = owned(folder / name)
        require(info.st_dev == folder.stat().st_dev and
                (not name.startswith("helpers/") or os.access(folder / name, os.X_OK)),
                "Unexpected volume or non-executable helper")
    require(lease.inventory(folder) == pins, "Incomplete or changed review kit")
    lease.check_picker(plistlib.loads((folder / "config.plist").read_bytes()))
    verify_menu(folder / "helpers/OrchardWiFi")
    require(lease.inventory(folder) == pins, "Review kit changed during verification")


def retain(dest, clients, expected):
    parent = private_folder()
    final = parent / KIT
    require(set(clients) == set(HELPERS), "Expected matching native menu, peer and GPU helpers")
    if not os.path.lexists(final):
        with tempfile.TemporaryDirectory(prefix="review.", dir=parent) as scratch:
            pending = Path(scratch) / "kit"
            pending.mkdir(mode=0o700)
            for name in DRIVER_FILES:
                target = pending / name
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(dest / name, target, follow_symlinks=False)
            (pending / "helpers").mkdir()
            for name, source in clients.items():
                owned(source)
                target = pending / "helpers" / name
                shutil.copyfile(source, target, follow_symlinks=False)
                owned(target)
                target.chmod(0o700)
            check_kit(pending, expected)
            exchange(pending, final, exclusive=True)
    check_kit(final, expected)
    print("Private review kit verified. No EFI loader, GRUB shortcut or installation.")


def rehearse(radios, gpus, *, prepare=False):
    base = RELAY.profile
    original = lease.inventory(base)
    check_relay(base, original)
    radio, station = paired(radios, RADIO, original)
    gpu, power = paired(gpus, GPU, original)
    require(power == POWER_FENCED[1], "Unexpected GTX candidate")
    expected = projection(original, station)
    require(lease.base.fingerprint(expected) == PROJECTION, "Unexpected combined projection")
    with tempfile.TemporaryDirectory(prefix="review-only.", dir=ROOT / "build") as temporary:
        root = Path(temporary)
        dest = root / "profile"
        sources = {WIFI_BIN: radio, GPU_BIN: gpu}
        for key in expected:
            target = dest / key
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(sources.get(key, base / key), target, follow_symlinks=False)
        require(lease.inventory(dest) == expected, "Review tree differs from inputs")
        lease.base.validation(dest)
        subprocess.run(["/usr/bin/codesign", "--verify", "--strict", dest / lease.receipt.HID],
                       check=True, timeout=30)
        verify_gpu(dest / GPU, power_fenced=True)
        require(peer.verify(dest / RADIO, peer=True, independent=True, **peer.POLICY) == 1084 and
                nm(base / WIFI_BIN, "-ju") == nm(dest / WIFI_BIN, "-ju"), "Unexpected radio imports")
        linked = peer.Image(dest / WIFI_BIN, 11)
        peer.check_linked_subtypes(linked, peer_subtype=True)
        peer.check_bind_symbols(linked.symbols, relay=True, bind_guard=True, hotspot=True,
                                late_notice=True, tx_yield=True)
        identity = str(UUID(bytes=peer.uuid(linked))).upper()
        menu_probe(root, identity)
        client = compile_request(root, identity)
        button = compile_request(root, identity, dialog=True)
        require(lease.inventory(dest) == expected, "Temporary tree changed during checks")
        check_relay(base, original)
        if prepare:
            power_clients = [path.absolute() / "request-power" for path in gpus]
            require(all(owned(path) and digest(path) == POWER_HELPER for path in power_clients),
                    "Both GPU builds must include the reviewed status helper")
            retain(dest, {"OrchardWiFi": root / "OrchardWiFi", "request-peer": root / "one/request-peer",
                          "peer-consent": root / "one-dialog/request-peer", "request-power": power_clients[0]},
                   expected)
    print("Station:", identity, station)
    print("Reproduced request clients:", client, button)
    print("Temporary profile:", lease.base.fingerprint(expected))
    print("389 unchanged files. No boot entry saved, no hardware client launched or driver loaded.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--radios", type=Path, nargs=2)
    parser.add_argument("--gpus", type=Path, nargs=2)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--prepare", action="store_true", help="retain the verified delta in the private checkout")
    mode.add_argument("--check", action="store_true", help="verify the saved delta against the original Relay tree")
    args = parser.parse_args()
    if args.check:
        if args.radios or args.gpus:
            parser.error("--check uses the saved files only")
        original = lease.inventory(RELAY.profile)
        check_relay(RELAY.profile, original)
        check_kit(private_folder() / KIT, projection(original, STATION_DIGEST))
        print("Saved config, drivers and desktop helpers match the reviewed profile. Not a boot clearance.")
    elif args.radios and args.gpus:
        rehearse(args.radios, args.gpus, prepare=args.prepare)
    else:
        parser.error("provide both --radios and --gpus, or use --check")
