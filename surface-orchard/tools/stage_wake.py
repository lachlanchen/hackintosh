"""Build or add the optional Wake profile. Never activate a device or select a boot."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
from uuid import UUID

from fusion_state import require
from gp106_imports import POWER_SETTLE
import stage_mesh as mesh
from stage_daily import add_profile, fingerprint
from stage_start import RADIO as ORIGINAL
from update_camera_app import exchange
from verify_recovery import digest

review = mesh.review
lease = mesh.lease
RADIO = "a34d41da3f4bfb94702d208de9b200cfbc4705a7ec05bc73ebb741544140566a"
CLIENTS = {"request-peer": "0689e76fc8620db68eb71101ffc2a5898935f65341f3b95087f6c6c099aa9770",
           "peer-consent": "3c4346b203da41636bd53b4791b3e36bf1ccd1fd28b6a6a5b1edac5948aff0e4",
           "OrchardWiFi": mesh.defaults.WAKE_MENU}
DESKTOP = mesh.WAKE.profile.parent / "wake-clients-1"


def project(files, station, board):
    require(len(files) == 392 and fingerprint(files) == mesh.HOST_TREE and
            files.get(review.WIFI_BIN) == ORIGINAL and files.get(review.GPU_BIN) == review.POWER_FENCED[1] and
            station == RADIO and board == POWER_SETTLE[1], "Expected Host and both reviewed binaries")
    result = files | {review.WIFI_BIN: station, review.GPU_BIN: board}
    require(fingerprint(result) == mesh.WAKE_TREE, "Unexpected Wake projection")
    return result


def helper(name, *, root=DESKTOP, pins=CLIENTS):
    require(name in pins, "Unknown desktop client")
    mesh.update_menu.owned(root, directory=True)
    path = root / name
    info = mesh.update_menu.owned(path)
    require(info.st_mode & 0o100 and digest(path) == pins[name], "Unexpected desktop client")
    return path


def clients(*, folder=DESKTOP, pins=CLIENTS, identity=mesh.devices.WAKE_UUID, durable=False):
    if not os.path.lexists(folder):
        with tempfile.TemporaryDirectory(dir=folder.parent) as temp:
            root = Path(temp)
            for name in ("request-peer", "peer-consent"):
                review.compile_request(root, identity, dialog=name == "peer-consent",
                                       expected=pins[name], wake=True, durable=durable)
            paths = {"request-peer": root/"one/request-peer", "peer-consent": root/"one-dialog/peer-consent",
                     "OrchardWiFi": review.build_menu(root, identity)}
            pending = root / "clients"
            pending.mkdir(mode=0o700)
            for name, path in paths.items():
                require(digest(path) == pins[name], "Client changed during compilation")
                shutil.copyfile(path, pending/name, follow_symlinks=False)
                (pending/name).chmod(0o700)
            exchange(pending, folder, exclusive=True)
    for name in pins:
        helper(name, root=folder, pins=pins)


def verify(folder, files, *, check=mesh.check_wake, radio=RADIO, station_uuid=mesh.devices.WAKE_UUID,
           gpu_uuid=mesh.devices.SETTLE_UUID, limits=False, lines=False, reply=False, burst=False, tx_receipt=False,
           try_entry=False, wave=False, overlap=False, follow=False, repeat=False, embedded=False,
           receipt_turns=False):
    require(not receipt_turns or (embedded and repeat and follow and overlap and wave and
            try_entry and tx_receipt and burst and reply and lines), "Incomplete receipt profile")
    check(folder, files)
    lease.base.validation(folder)
    station = folder / review.WIFI_BIN
    require(digest(station) == radio and review.peer.verify(folder/review.RADIO, peer=True,
            independent=True, **review.peer.POLICY) == (1085 if try_entry else 1084), "Invalid station or imports")
    linked = review.peer.Image(station, 11)
    require(str(UUID(bytes=review.peer.uuid(linked))).upper() == station_uuid and
            all(k in linked.data for k in (b"OrchardStartupCheck\0", b"ac-timeout\0",
                                            b"mapped-claim\0", b"OrchardPeerHandoff\0")),
            "Missing stable-AC or desktop handoff checks")
    review.peer.check_linked_subtypes(linked, peer_subtype=True)
    review.peer.check_bind_symbols(linked.symbols, relay=True, bind_guard=True, hotspot=True,
                                   late_notice=True, tx_yield=True, child_id=True, flow=lines, reply=reply, burst=burst,
                                   tx_receipt=tx_receipt, rx_envelope=try_entry, try_entry=try_entry,
                                   tx_drain=wave, try_publish=wave, try_session=wave,
                                   rx_quality=wave, rx_info=wave, tx_overlap=overlap,
                                   peer_intent=follow, peer_latch=follow, peer_follow=follow, peer_repeat=repeat,
                                   peer_embedded=embedded, peer_control_repeat=receipt_turns,
                                   tx_receipt_turns=receipt_turns)
    review.verify_gpu(folder/review.GPU, power_settle=not (limits or lines), power_limits=limits, power_lines=lines)
    identifier = subprocess.check_output(["/usr/bin/xcrun", "dwarfdump", "-u", folder/review.GPU_BIN],
                                         text=True, timeout=15).split()
    require(identifier[:3] == ["UUID:", gpu_uuid, "(x86_64)"], "Wrong GTX build")
    check(folder, files)


def prepare(original, radios, boards):
    radio, pin = review.paired(radios, review.RADIO, original)
    gpu, board = review.paired(boards, review.GPU, original)
    files = project(original, pin, board)
    source, target = mesh.HOST.profile, mesh.WAKE.profile
    stage(source, target, files, radio, gpu, verify)
    mesh.check_host(source, original)
    clients()
    print("Wake: two independent builds per driver, 392 files and desktop helpers verified. Private only.")


def stage(source, target, files, radio, gpu, validate):
    replacements = {review.WIFI_BIN: radio, review.GPU_BIN: gpu}
    if not os.path.lexists(target):
        with tempfile.TemporaryDirectory(dir=target.parent) as temp:
            dest = Path(temp)/"OC"
            for key in files:
                path = dest / key
                path.parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(replacements.get(key, source/key), path, follow_symlinks=False)
            validate(dest, files)
            exchange(dest, target, exclusive=True)
    validate(target, files)


def desktop_files(*, profile="wake.cfg", limits=False, lines=False):
    import gp106_board_copy as board
    import independent_infrared as ir
    import peer_start as peer
    peer.paired_client(profile, "OrchardWiFi")
    peer.reader(lease.base.ROOT, profile)
    peer.paired_client(profile, "peer-consent")
    peer.check_launcher()
    ir.helpers()
    ir.local_tools()
    board.reader(lease.base.ROOT, power=True, settle=not (limits or lines), limits=limits, lines=lines)


def publish(original, files, *, write):
    import wake_startup as startup
    desktop_files()
    startup.ready()
    if write:
        before = startup.stopped()
    pair = mesh.stage_clean.paired()
    mounts = pair[0]
    usb = mounts[0]
    mesh.stage_clean.verify_inputs(*mounts)
    mesh.defaults.check_usb(usb, recommend=False)
    lease.checked_entry(usb, mesh.HOST, original, mesh.check_host)
    if write:
        startup.ready()
        require(startup.stopped() == before and mesh.stage_clean.paired() == pair,
                "Station or recovery pair changed")
        add_profile(*mounts, mesh.WAKE, files, mesh.check_wake)
        mesh.defaults.check_usb(usb, recommend=False)
    lease.checked_entry(usb, mesh.WAKE, files, mesh.check_wake)
    mesh.defaults.check_usb(usb, recommend=False, live="wake.cfg")
    mesh.stage_clean.verify_inputs(*mounts)
    require(mesh.stage_clean.paired() == pair, "Recovery pair changed")
    startup.ready()
    print("Wake/Host files and recovery pair verified. No live approval, boot selection or reboot.")


def main(action, radios=None, boards=None):
    require(os.getuid() == os.geteuid() != 0 and action in ("prepare", "private", "publish", "check") and
            bool(radios) == bool(boards) == (action == "prepare") and
            lease.receipt.cover.checked_workspace() == mesh.WAKE.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the recorded workspace and two pairs of builds for prepare only")
    original = mesh.inventory(mesh.HOST.profile)
    mesh.check_host(mesh.HOST.profile, original)
    if action == "prepare":
        prepare(original, radios, boards)
        return
    files = project(original, RADIO, POWER_SETTLE[1])
    verify(mesh.WAKE.profile, files)
    if action == "private":
        desktop_files()
        print("Private files only. No hardware request or USB change.")
        return
    publish(original, files, write=action == "publish")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "private", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    parser.add_argument("--boards", nargs=2, type=Path)
    args = parser.parse_args()
    main(args.action, args.radios, args.boards)
