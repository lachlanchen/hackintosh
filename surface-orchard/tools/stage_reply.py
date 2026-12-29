"""Build an optional Reply entry; keep Flow's GPU, daily devices and recovery paths."""
import argparse
import os
from pathlib import Path
import subprocess

from fusion_state import require
from stage_daily import check_daily_devices, fingerprint
import stage_flow as flow

mesh, review, lease, wake = flow.mesh, flow.review, flow.lease, flow.wake
RADIO = "cbdbca3f173934bf7e40eb774abc07d2d881bb2d75845b1b679d345ffc067a3e"
CLIENTS = {"request-peer": "d58fba32821e549cd7e35adfdb9180642ba74adee4d9e052d3bc6396f24b3173",
           "peer-consent": "37bcfc7a874fa20e2f8c2e3c64d5a5a29d2144920964f6894c4d6c19c8b6bbbe",
           "OrchardWiFi": mesh.defaults.REPLY_MENU}
DESKTOP = mesh.REPLY.profile.parent / "reply-clients-1"


def project(original, station):
    require(len(original) == 392 and fingerprint(original) == mesh.FLOW_TREE and
            original.get(review.WIFI_BIN) == flow.RADIO and station == RADIO and
            original.get(review.GPU_BIN) == flow.POWER_LINES[1], "Need Flow and the reviewed Reply build")
    files = original | {review.WIFI_BIN: station}
    check_daily_devices("reply", files)
    require(fingerprint(files) == mesh.REPLY_TREE, "Unexpected Reply projection")
    return files


def helper(name):
    return wake.helper(name, root=DESKTOP, pins=CLIENTS)


def verify(folder, files):
    wake.verify(folder, files, check=mesh.check_reply, radio=RADIO, station_uuid=mesh.devices.REPLY_UUID,
                gpu_uuid=mesh.devices.LINES_UUID, lines=True, reply=True)


def main(action, radios=None):
    source, target = mesh.FLOW.profile, mesh.REPLY.profile
    require(os.getuid() == os.geteuid() != 0 and action in ("prepare", "private", "publish", "check") and
            (len(radios or ()) == 2 if action == "prepare" else radios is None) and
            lease.receipt.cover.checked_workspace() == target.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original desktop; supply two builds only for preparation")
    original = mesh.inventory(source)
    mesh.check_flow(source, original)
    if action == "prepare":
        station, pin = review.paired(radios, review.RADIO, original)
        files = project(original, pin)
        wake.stage(source, target, files, station, source / review.GPU_BIN, verify)
        mesh.check_flow(source, original)
        wake.clients(folder=DESKTOP, pins=CLIENTS, identity=mesh.devices.REPLY_UUID, durable=True)
    else:
        files = project(original, RADIO)
        verify(target, files)
    wake.desktop_files(profile="reply.cfg", lines=True)
    if action in ("check", "publish"):
        import flow_startup
        flow.join.publish_pair(original, files, write=action == "publish", startup=flow_startup,
                               fallback=mesh.FLOW, target=mesh.REPLY, ready=flow_startup.reply_ready)
    else:
        print("Reply: 391 files unchanged from Flow. Radio and desktop clients verified. No USB change.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "private", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    options = parser.parse_args()
    main(options.action, options.radios)
