"""Prepare an isolated Pulse successor. No USB, EFI, system service or boot selection changes."""
import argparse
import os
from pathlib import Path
import subprocess

import build_receipt_clients as clients
import boot_power
import boot_bluetooth
import update_hotspot as hotspot
from fusion_state import require
from stage_daily import check_daily_devices, fingerprint
from stage_reply import PULSE_RADIO, flow, lease, mesh, review, wake
from verify_recovery import digest

TREE = mesh.RECEIPT_TREE
HELPERS = {
    "one/request-peer": clients.CLIENTS["request-peer"],
    "one-dialog/peer-consent": clients.CLIENTS["peer-consent"],
    "build/OrchardWiFi": mesh.defaults.RECEIPT_MENU,
    "build/boot-power.*/second/boot-power": boot_power.RECEIPT_PIN,
    "build/host-bluetooth.*/second/boot-bluetooth": boot_bluetooth.RECEIPT_PIN,
    "build/hotspot.*/Orchard Hotspot.app/Contents/MacOS/OrchardHotspot":
        hotspot.TWENTY_THREE[hotspot.BINARY],
}


def check_clients(folder):
    folder = folder.absolute()
    require(folder.parent == review.ROOT / "build" and folder.name.startswith("receipt-clients."),
            "Use a private receipt client build")
    mesh.update_menu.owned(folder, directory=True)
    for pattern, pin in HELPERS.items():
        matches = list(folder.glob(pattern))
        require(len(matches) == 1, "Missing or ambiguous client: " + pattern)
        path = matches[0]
        if path.name == "OrchardHotspot":
            hotspot.check(path.parents[2], hotspot.TWENTY_THREE)
        require(mesh.update_menu.owned(path).st_mode & 0o100 and digest(path) == pin,
                "Unexpected receipt client: " + pattern)
        if path.name.startswith("boot-"):
            first = path.parent.parent / "first" / path.name
            mesh.update_menu.owned(first)
            require(not first.samefile(path) and digest(first) == pin, "Startup builds differ")


def project(original, pin):
    require(len(original) == 392 and fingerprint(original) == mesh.PULSE_TREE and
            original.get(review.WIFI_BIN) == PULSE_RADIO and original.get(review.GPU_BIN) == flow.POWER_LINES[1]
            and pin == clients.RADIO, "Expected Pulse and reviewed receipt radio")
    files = original | {review.WIFI_BIN: pin}
    check_daily_devices("receipt", files)
    require(fingerprint(files) == TREE, "Changed receipt tree")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and fingerprint(files) == TREE and
            mesh.inventory(folder) == files, "Unexpected receipt profile")


def verify(folder, files):
    wake.verify(folder, files, check=check, radio=clients.RADIO, station_uuid=clients.IDENTITY,
                gpu_uuid=mesh.devices.LINES_UUID, lines=True, reply=True, burst=True, tx_receipt=True,
                try_entry=True, wave=True, overlap=True, follow=True, repeat=True, embedded=True,
                receipt_turns=True)


def prepare(radios, desktop):
    source = mesh.PULSE.profile
    require(os.getuid() == os.geteuid() != 0 and
            lease.receipt.cover.checked_workspace() == source.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original desktop")
    check_clients(desktop)
    original = mesh.inventory(source)
    mesh.check_pulse(source, original)
    radio, pin = review.paired(radios, review.RADIO, original)
    files = project(original, pin)
    target = mesh.RECEIPT.profile
    wake.stage(source, target, files, radio, source / review.GPU_BIN, verify)
    mesh.check_pulse(source, original)
    check_clients(desktop)
    print("Private receipt profile and six clients verified. Not installed or booted.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("radios", nargs=2, type=Path)
    parser.add_argument("desktop", type=Path)
    options = parser.parse_args()
    prepare(options.radios, options.desktop)
