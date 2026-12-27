"""Add one optional start.cfg. Keep the original HCI tree, firmware and boot defaults."""
import argparse
import os
from pathlib import Path
import shutil
import tempfile
from uuid import UUID

import stage_mesh as mesh
from fusion_state import require
from stage_daily import add_profile, fingerprint
from update_camera_app import exchange
from verify_recovery import digest

review = mesh.review
lease = mesh.lease
RADIO = "be7b69a6883221ca3d7452b899c0961f28dc854875fa7af443aac0db3678e5cb"
CLIENTS = {"request-peer": "c55aa0d7539acf1b3d959577cbe6362598ab004abd05f5624b95d860df1f1f51", "peer-consent": "4ea64c39d9e468c28899f8bf78d024a034d98c12f20c32a65ddf1a481a614bd6",
           "OrchardWiFi": mesh.defaults.START_MENU}


def project(files, pin):
    require(len(files) == 392 and fingerprint(files) == mesh.HCI_TREE and
            files.get(review.WIFI_BIN) == review.STATION_DIGEST and pin == RADIO,
            "Need the original HCI profile and reviewed AC station")
    result = files | {review.WIFI_BIN: pin}
    require(fingerprint(result) == mesh.START_TREE, "Start projection changed")
    return result


def helper(name):
    require(name in CLIENTS, "Unknown Start client")
    folder = mesh.START.profile.parent / "start-clients-1"
    mesh.update_menu.owned(folder, directory=True)
    path = folder / name
    info = mesh.update_menu.owned(path)
    require(info.st_mode & 0o100 and digest(path) == CLIENTS[name], "Unexpected Start client")
    return path


def clients():
    final = mesh.START.profile.parent / "start-clients-1"
    if not os.path.lexists(final):
        with tempfile.TemporaryDirectory(dir=final.parent) as temp:
            root = Path(temp)
            identity = mesh.devices.START_UUID
            review.compile_request(root, identity, expected=CLIENTS["request-peer"])
            review.compile_request(root, identity, dialog=True, expected=CLIENTS["peer-consent"])
            paths = {"request-peer": root/"one/request-peer", "peer-consent": root/"one-dialog/request-peer",
                     "OrchardWiFi": review.build_menu(root, identity)}
            pending = root/"clients"
            pending.mkdir(mode=0o700)
            for name, path in paths.items():
                require(digest(path) == CLIENTS[name], "Client changed during compilation")
                shutil.copyfile(path, pending/name, follow_symlinks=False)
                (pending/name).chmod(0o700)
            exchange(pending, final, exclusive=True)
    for name in CLIENTS:
        helper(name)


def verify(folder, files):
    mesh.check_start(folder, files)
    lease.base.validation(folder)
    station = folder / review.WIFI_BIN
    require(digest(station) == RADIO and review.peer.verify(folder/review.RADIO, peer=True,
            independent=True, **review.peer.POLICY) == 1084, "Invalid station or imports")
    linked = review.peer.Image(station, 11)
    require(str(UUID(bytes=review.peer.uuid(linked))).upper() == mesh.devices.START_UUID and
            all(k in linked.data for k in (b"OrchardStartupCheck\0", b"ac-timeout\0", b"mapped-claim\0")),
            "Missing stable-AC startup checks")
    review.peer.check_linked_subtypes(linked, peer_subtype=True)
    review.peer.check_bind_symbols(linked.symbols, relay=True, bind_guard=True, hotspot=True,
                                   late_notice=True, tx_yield=True, child_id=True)
    review.verify_gpu(folder/review.GPU, power_fenced=True)
    mesh.check_start(folder, files)


def main(action, builds):
    require(action in ("prepare", "menu", "publish", "check") and bool(builds) == (action == "prepare"),
            "Only prepare takes two independent station builds")
    lease.platform()
    source, target = mesh.HCI.profile, mesh.START.profile
    original = mesh.inventory(source)
    mesh.check_hci(source, original)
    files = project(original, RADIO)
    if action == "prepare":
        binary, pin = review.paired(builds, review.RADIO, original)
        require(pin == RADIO, "Unexpected radio builds")
        clients()
        if not os.path.lexists(target):
            with tempfile.TemporaryDirectory(dir=target.parent) as temp:
                dest = Path(temp)/"OC"
                for key in files:
                    path = dest/key
                    path.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(binary if key == review.WIFI_BIN else source/key, path, follow_symlinks=False)
                verify(dest, files)
                exchange(dest, target, exclusive=True)
        mesh.check_start(target, files)
        print("Private Start profile verified. No USB changes.")
        return
    verify(target, files)
    for name in CLIENTS:
        helper(name)
    require(mesh.defaults.check() == 0 and mesh.defaults.menu(mesh=True), "Check current startup services")
    if action == "menu":
        mesh.update_menu.install(helper("OrchardWiFi"), restart=False)
        require(mesh.defaults.menu(start=True), "Next-login menu verification failed")
        return
    require(mesh.defaults.menu(start=True), "Missing revised next-login menu")
    identity = mesh.stage_clean.paired()
    mounts = identity[0]
    usb = mounts[0]
    if action == "publish":
        mesh.defaults.check_usb(usb, recommend=False)
        lease.checked_entry(usb, mesh.HCI, original, mesh.check_hci)
        require(mesh.stage_clean.paired() == identity, "Recovery pair changed")
        add_profile(*mounts, mesh.START, files, mesh.check_start)
    require(mesh.defaults.check(usb=usb, start=True) == 0 and mesh.stage_clean.paired() == identity,
            "Start or recovery verification failed")
    print("Start readback passed. No hardware activation, boot selection or reboot.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "menu", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    args = parser.parse_args()
    main(args.action, args.radios)
