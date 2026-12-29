"""Build and verify the optional Join profile. Never start a device or choose a boot."""
import argparse
import os
from pathlib import Path
import subprocess

from fusion_state import require
from gp106_imports import POWER_LIMITS
import stage_wake as wake
from stage_daily import add_profile, fingerprint

mesh, review, lease = wake.mesh, wake.review, wake.lease
RADIO = "6813372e9c679141274bee7bae7e35a11e7b808eeee527bb0253571d30f28f3e"
CLIENTS = {"request-peer": "0f03073b04cfe3236d23726f00069f2c79ab23f8daab2b3154b9f46b5d072ecf",
           "peer-consent": "2daa35c0009fb309860f36ce1a698395bef6bd6eb932094da622ef091f320947",
           "OrchardWiFi": mesh.defaults.JOIN_MENU}
DESKTOP = mesh.JOIN.profile.parent / "join-clients-1"


def project(original, station, gpu):
    require(len(original) == 392 and fingerprint(original) == mesh.WAKE_TREE and
            original.get(review.WIFI_BIN) == wake.RADIO and original.get(review.GPU_BIN) == wake.POWER_SETTLE[1]
            and station == RADIO and gpu == POWER_LIMITS[1], "Need Wake and the two reviewed builds")
    files = original | {review.WIFI_BIN: station, review.GPU_BIN: gpu}
    require(fingerprint(files) == mesh.JOIN_TREE, "Unexpected Join projection")
    return files


def helper(name):
    return wake.helper(name, root=DESKTOP, pins=CLIENTS)


def verify(folder, files):
    wake.verify(folder, files, check=mesh.check_join, radio=RADIO, station_uuid=mesh.devices.JOIN_UUID,
                gpu_uuid=mesh.devices.LIMITS_UUID, limits=True)


def publish(original, files, *, write):
    import join_startup as startup
    publish_pair(original, files, write=write, startup=startup, fallback=mesh.WAKE, target=mesh.JOIN)


def publish_pair(original, files, *, write, startup, fallback, target, ready=None):
    ready = ready or startup.ready
    from stage_daily import automatic_chain, direct_profiles
    profiles = direct_profiles()
    require(automatic_chain(profiles).get(target.slug) == fallback.slug and
            profiles[target.slug][0] == target and profiles[fallback.slug][0] == fallback,
            "Unexpected desktop upgrade path")
    check_target = profiles[target.slug][2]
    check_fallback = profiles[fallback.slug][2]
    ready()
    pair = mesh.stage_clean.paired()
    mounts = pair[0]
    usb = mounts[0]
    mesh.stage_clean.verify_inputs(*mounts)
    mesh.defaults.check_usb(usb, recommend=False)
    lease.checked_entry(usb, fallback, original, check_fallback)
    if write:
        before = startup.live()
        ready()
        require(mesh.stage_clean.paired() == pair and startup.live() == before,
                "Running profile or recovery media changed")
        add_profile(*mounts, target, files, check_target)
        mesh.defaults.check_usb(usb, recommend=False)
    lease.checked_entry(usb, target, files, check_target)
    mesh.defaults.check_usb(usb, recommend=False, live=target.slug + ".cfg")
    mesh.stage_clean.verify_inputs(*mounts)
    require(mesh.stage_clean.paired() == pair, "Recovery pair changed")
    ready()
    print(f"{target.slug}, {fallback.slug} and recovery files verified. No boot selection, live permission or reboot.")


def main(action, radios=None, boards=None):
    require(os.getuid() == os.geteuid() != 0 and action in ("prepare", "private", "publish", "check") and
            bool(radios) == bool(boards) == (action == "prepare") and
            lease.receipt.cover.checked_workspace() == mesh.JOIN.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original desktop and two build pairs for preparation only")
    original = mesh.inventory(mesh.WAKE.profile)
    mesh.check_wake(mesh.WAKE.profile, original)
    if action == "prepare":
        station, pin = review.paired(radios, review.RADIO, original)
        gpu, board = review.paired(boards, review.GPU, original)
        files = project(original, pin, board)
        wake.stage(mesh.WAKE.profile, mesh.JOIN.profile, files, station, gpu, verify)
        mesh.check_wake(mesh.WAKE.profile, original)
        wake.clients(folder=DESKTOP, pins=CLIENTS, identity=mesh.devices.JOIN_UUID)
        print("Join: matched both independent builds of both drivers. Private only.")
    else:
        files = project(original, RADIO, POWER_LIMITS[1])
        verify(mesh.JOIN.profile, files)
    wake.desktop_files(profile="join.cfg", limits=True)
    if action in ("check", "publish"):
        publish(original, files, write=action == "publish")
    else:
        print("Join: 392 files and desktop clients verified. No USB or system changes.")


def cli(description, entry):
    parser = argparse.ArgumentParser(description=description, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "private", "publish", "check"))
    parser.add_argument("--radios", nargs=2, type=Path)
    parser.add_argument("--boards", nargs=2, type=Path)
    args = parser.parse_args()
    entry(args.action, args.radios, args.boards)


if __name__ == "__main__":
    cli(__doc__, main)
