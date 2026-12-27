"""Review two pairs of private builds. No boot entry, installation, or device access."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
from uuid import UUID

import build_peer_device as peer
from device_dialogs import peer_command
from fusion_state import require
from gp106_imports import POWER_FENCED, POWER_STATE, verify as verify_gpu
from stage_wireless import GPU_BIN, RELAY, RELAY_BINARY, RELAY_TREE, check_relay, lease, nm
from update_menu import LABEL, verify as verify_menu
from verify_recovery import digest

ROOT = lease.base.ROOT
WIFI_BIN = lease.base.WIFI_BIN
GPU = lease.board.KEXT
RADIO = lease.base.RADIO
STATION = "4DCFD0A0-969A-3DEA-A29F-8D010843AAB7"
STATION_DIGEST = "b20e4c626f70b3ded947d1ba4814b8d19692f6000533ce80f3e57e36f6a873dd"
CLIENT_DIGEST = "e352ae8e3ff8bbd2b1695e76b0db2ef62d119011b4b1454985c301125ccb1b11"
BUTTON_DIGEST = "5bd96eec9f58abc5021945fb2d3ef1fb634044d0f90fbf617ddcd1b461f3f98d"
PROJECTION = "a5aa07eecb681bea758ba79224e277571c60ee8f20dbd39a20bf2140b22eb585"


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


def compile_request(folder, identity, *, dialog=False):
    # Compile a matching user client twice, never launch or install it.
    args = peer_command(identity, dialog=dialog)
    outputs = []
    for sub in ("one", "two"):
        target = folder / (sub + ("-dialog" if dialog else "")) / "request-peer"
        target.parent.mkdir()
        subprocess.run([*args, "-o", target], check=True, timeout=120)
        require(identity.encode() in target.read_bytes(), "Missing exact station UUID")
        outputs.append(digest(target))
    require(outputs[0] == outputs[1] == (BUTTON_DIGEST if dialog else CLIENT_DIGEST), "Unreviewed desktop client")
    return outputs[0]


def menu_probe(root, identity):
    require(identity == STATION, "Not the isolated menu candidate")
    source = root / "menu"
    source.mkdir()
    for path in sorted((ROOT / "menu").glob("*.swift")):
        require(path.resolve(strict=True) == path, "Unexpected menu source")
        shutil.copyfile(path, source / path.name)
    subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT / "trials/peer-menu.patch"],
                   cwd=root, check=True, timeout=15)
    binary = root / "OrchardWiFi"
    args = ["/usr/bin/xcrun", "swiftc", "-swift-version", "5", "-O", *sorted(source.glob("*.swift"))]
    for framework in ("AppKit", "IOKit", "CoreBluetooth", "IOBluetooth", "CoreWLAN", "Security"):
        args.extend(["-framework", framework])
    subprocess.run([*args, "-Xlinker", "-sectcreate", "-Xlinker", "__TEXT", "-Xlinker", "__info_plist",
                    "-Xlinker", ROOT / "menu/Info.plist", "-o", binary], check=True, timeout=240)
    subprocess.run(["/usr/bin/codesign", "--force", "-s", "-", "--identifier", LABEL, binary],
                   check=True, timeout=15)
    contents = verify_menu(binary)
    require(UUID(identity).hex.encode() in contents and identity.encode() in contents,
            "Missing isolated station or profile test")
    for mode in ("refresh", "native-power", "airpods", "autojoin"):
        subprocess.run([binary, "--test-" + mode], check=True, timeout=30)
    require(verify_menu(binary) == contents, "Menu changed during checks")


def rehearse(radios, gpus):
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
    print("Station:", identity, station)
    print("Reproduced request clients:", client, button)
    print("Temporary profile:", lease.base.fingerprint(expected))
    print("389 unchanged files. No boot profile saved, no client launched or driver loaded.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--radios", type=Path, nargs=2, required=True)
    parser.add_argument("--gpus", type=Path, nargs=2, required=True)
    args = parser.parse_args()
    rehearse(args.radios, args.gpus)
