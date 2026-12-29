"""Verify the last binding-18 link. The standalone fixture retains no executable."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import struct
import subprocess
import tempfile

from boot_imports import nm
from check_peer_build import IMAGE_SYMBOL, ROOT, check
from native_layout import Image, KERNEL, TABLES, load_commands, require, verify_layout
from peer_board import BASE, Board, regular
import peer_capabilities
import peer_create
from peer_controller import CREATE, ENTRY_FACTORY, OWNER_SERVICE, REFERENCE_LINK, check_reference_calls
from peer_events import check as check_events
from peer_layout import CLASS, COUNT, PORT, entries
from stage_fusion import EXTRA, WIFI_BIN
from trial_devices import IMAGE, PINS

OBJECTS = Path("build/xcode/Build/Intermediates.noindex/MarvellW8897.build/Release/"
               "MarvellW8897Kext.build/Objects-normal/x86_64")
PARTS = {
    "MarvellW8897Kext_info.o": "bfae05779d4ab2a5e337e898e2b940a059034745f3e8e00c1d374540e6d1f808",
    "MarvellW8897EmbeddedFirmware.o": "9f08028c272f02df90fb4a1f989e4122ce11804e5ebfefd2c66694f68c8e63fb",
    "MarvellW8897KextMain.o": "a3cf4a3b8685c122d9d9254e90f7e266c87991abd0e7c102e03f833ffc823ff1",
}
START = "_MarvellW8897_start"
STOP = "_MarvellW8897_stop"


def uuid(image):
    values = []
    for kind, p in load_commands(image.data, 0):
        if kind == 0x1b:
            require(struct.unpack_from("<I", image.data, p+4)[0] == 24, "Invalid UUID record")
            values.append(image.data[p+8:p+24])
    require(len(values) == 1 and len(values[0]) == 16 and any(values[0]), "Missing unique build ID")
    return values[0]


def check_table(driver, imports, name, table):
    # A linked kext has both imported pointers and local target addresses.
    # Do not compare just the symbol list; a misplaced slot can preserve it.
    require(table and set(table) == set(range(len(table))), "Incomplete input table")
    start, values = driver.table(name, len(table))
    require(len(values) == len(table), "Truncated linked table")
    require(all((key-start) % 8 == 0 for key in imports if start <= key < start+8*len(values)),
            "Unaligned external method")
    for index, word in enumerate(values):
        kind, symbol = table[index]
        external = imports.get(start + index*8)
        if kind == 1:
            ok = not word and external == symbol
        else:
            ok = kind in (14, 15) and word and external is None and driver.symbols.get(symbol) == word
        require(ok, f"Changed final {name} method {index}")


def ordered_inputs(source, board, output):
    # Only use the three release parts absent from the isolated link.
    # Copy the exact bytes inspected into the private, disposable directory.
    for part, expected in PARTS.items():
        raw = regular(source / OBJECTS / part)
        require(sha256(raw).hexdigest() == expected and raw == regular(board.root / OBJECTS / part),
                f"Unverified {part}")
        with (output / part).open("xb") as file:
            file.write(raw)
    return list(PARTS)


def reviewed(source, audit):
    station = source / BASE / "MacOS/MarvellW8897Kext"
    require(sha256(regular(station)).hexdigest() == EXTRA[WIFI_BIN], "Need recorded mapped station")
    board = Board.checked(audit, station, 18)
    require(board.mapping in ("audit","mirror","span"), "Need an isolated audit, mirror, span or proof reference")
    return station, board


def check_endpoints(driver, station):
    require({IMAGE_SYMBOL, START, STOP, "__realmain", "__antimain", "_kmod_info"} <= driver.symbols.keys(),
            "No complete module entry points")
    for link, target in (("__realmain", START), ("__antimain", STOP)):
        addr, = struct.unpack("<Q", driver.read(driver.symbols[link], 8))
        require(addr and addr == driver.symbols[target], "Wrong module entry pointer")
        require(driver.read(addr, 8) == station.read(station.symbols[target], 8), "Changed entry code")
    firmware = driver.read(driver.symbols[IMAGE_SYMBOL], 723540)
    require(sha256(firmware).hexdigest() == PINS[IMAGE] and
            firmware == station.read(station.symbols[IMAGE_SYMBOL], len(firmware)) and
            driver.data.count(firmware) == 1, "Unexpected embedded firmware")


def finish(source, board, tmp, *, device=False, independent=False, policy=False,channel_map=False,
           controller_peer=False, try_entry=False):
    require(not try_entry or device and controller_peer and policy and independent,
            "Peer entry requires the independent device path")
    require(not independent or device, "Automatic startup cannot be linked into a fixture")
    kernel = Image(KERNEL, 12)
    check_events(kernel)
    peer_capabilities.check(kernel)
    peer_create.check(kernel)
    station_path, confirmed = reviewed(source, board.root)
    require(confirmed == board, "Changed board during build")
    linked = tmp / "objects/controller.o"
    obj = Image(linked, 1)
    required = set(nm(linked, "-ju"))
    require(IMAGE_SYMBOL in required, "Controller already embeds firmware")
    required.remove(IMAGE_SYMBOL)
    tables = [(name, size) for _, name, _, size in TABLES] + [(CLASS, COUNT), (PORT, 340)]
    methods = [(name, entries(obj, name, count)) for name, count in tables]
    peer_capabilities.check_station(dict(methods))
    peer_create.check_station(dict(methods))
    with tempfile.TemporaryDirectory(dir=tmp) as folder:
        target = Path(folder)
        info, image, main = ordered_inputs(source, board, target)
        binary = target / "MarvellW8897Kext"
        cmd = ["/usr/bin/xcrun", "clang++", "-target", "x86_64-apple-macos15.4", "-Os",
               "-nostdlib", "-Wl,-reproducible", "-Xlinker", "-kext", info, linked, image, main,
               "-lkmodc++", "-lkmod", "-lcc_kext", "-o", binary]
        subprocess.run(cmd, cwd=target, timeout=180, check=True)
        executable = Image(binary, 11)
        baseline = Image(station_path, 11)
        require(uuid(executable) not in (uuid(baseline), uuid(Image(board.reference, 11))),
                "Collision with existing station build")
        require(set(nm(binary, "-ju")) == required, "Final dependency set changed")
        require(OWNER_SERVICE | {CREATE} <= executable.symbols.keys(), "Missing peer owner")
        require(not any(symbol.startswith("_orchard_visit_") for symbol in executable.symbols),
                "Host visit rehearsal in the final link")
        check_endpoints(executable, baseline)
        bindings = executable.bindings()
        for name, table in methods:
            check_table(executable, bindings, name, table)
        verify_layout(binary, mapped=True)
        require(regular(binary) == executable.data, "Final executable changed")
        print(f"{board.kind.title()} final link: {len(required)} imports, {sum(len(t) for _, t in methods)} methods, "
              "one identical Marvell image and both entry points.", flush=True)
        print(f"Private link SHA256: {sha256(executable.data).hexdigest()}", flush=True)
        markers=(b"orchard,peer-home\0",b"peer-home-v1\0",b"OrchardInitialRoles\0",
                 b"OrchardPeerDiscovery\0")
        functions={"_orchard_device_slot","_orchard_device_boundary"}
        require(not policy or (device and independent),"Unexpected policy target")
        require((not channel_map or policy) and
                (b"OrchardPeerMapHistory\0" in executable.data)==channel_map and
                (b"OrchardPeerReceiptHistory\0" in executable.data)==channel_map and
                (b"OrchardPeerStationTiming\0" in executable.data)==channel_map and
                (b"ReadPolicyAndStationTimeOnce\0" in executable.data)==channel_map and
                ("_orchard_host_sample_result" in executable.symbols)==channel_map and
                ("_orchard_host_sample_arm" in executable.symbols)==channel_map and
                ("_orchard_host_map_receipts" in executable.symbols)==channel_map and
                ("_orchard_host_map_history" in executable.symbols)==channel_map,
                "Mismatched channel observer")
        require((b"ReadDualChannelPolicyOnce\0" in executable.data)==(policy and not channel_map)
                and (b"OrchardPeerPolicyHistory\0" in executable.data)==policy,
                "Mismatched command or policy history")
        if device:
            extra = set(REFERENCE_LINK) if controller_peer else set()
            require((ENTRY_FACTORY in required)==try_entry, "Mismatched command gate factory")
            if try_entry:
                extra.add(ENTRY_FACTORY)
            require(not controller_peer or channel_map, "Controller peer without the channel observer")
            check_reference_calls(executable, controller_peer)
            require(board.kind=="dock" and functions <= executable.symbols.keys() and
                    all(marker in executable.data for marker in markers) and
                    len(required)==(1081 if independent and not policy else 1082)+len(extra),
                    "Missing paired device verification")
            return executable.data
        require(not functions.intersection(executable.symbols) and not any(m in executable.data for m in markers),
                "Device markers found in fixture")
    print("Temporary executable removed. No bundle, installation, hardware access or peer activation.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_source", type=Path)
    parser.add_argument("peer_reference", type=Path)
    parser.add_argument("audit", type=Path)
    parser.add_argument("--thread-sanitizer", action="store_true")
    args = parser.parse_args()
    if os.getuid() == 0 or os.geteuid() == 0:
        parser.error("Run as an ordinary user")
    source = args.native_source.resolve(strict=True)
    reference = args.peer_reference.resolve(strict=True)
    audit = args.audit.resolve(strict=True)
    _, board = reviewed(source, audit)
    parent = ROOT / "build"
    require(parent.is_dir() and parent.resolve() == parent, "Use the recorded local checkout")
    with tempfile.TemporaryDirectory(dir=parent, prefix="peer-link.") as work:
        tmp = Path(work)
        check(source, reference, tmp, threads=args.thread_sanitizer, slow_host=True, board_source=audit)
        finish(source, board, tmp)


if __name__ == "__main__":
    main()
