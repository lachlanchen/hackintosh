"""Isolated USB-only Start variant. Never change a running driver or normal boot."""
import argparse
import os
import shutil
import subprocess
import tempfile
from pathlib import Path
from uuid import UUID

import stage_mesh as mesh
import stage_start as start
import station_update as station
from fusion_state import require
from stage_daily import add_profile, fingerprint
from update_camera_app import exchange


def project(original):
    bt = mesh.bt
    require(len(original) == 392 and fingerprint(original) == mesh.START_TREE and
            original.get(bt.PLIST) == mesh.sha256(bt.payload()).hexdigest(), "Unexpected Start source")
    payload = bt.payload(composite=True)
    files = original | {bt.PLIST: mesh.sha256(payload).hexdigest()}
    require(fingerprint(files) == mesh.COMBO_TREE, "Unreviewed USB configuration")
    return files, payload


def prepare(original, files, payload):
    source, target = mesh.START.profile, mesh.COMBO.profile
    start.verify(source, original)
    if not os.path.lexists(target):
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest = Path(tmp)/"OC"
            shutil.copytree(source, dest, symlinks=True, copy_function=shutil.copyfile)
            mesh.check_start(dest, original)
            (dest/mesh.bt.PLIST).write_bytes(payload)
            mesh.check_combo(dest, files)
            mesh.lease.base.validation(dest)
            exchange(dest, target, exclusive=True)
    mesh.check_combo(target, files)


def maintenance():
    # Restricted to the original failed plain boot. Separate from all live
    # preflights: this can authorize only an extra file set on the Kingston.
    defaults = mesh.defaults
    data = station.report()
    boot = UUID(str(data["boot_session"]))
    require(boot.int and station.startup_profile(data) == "normal" and data.get("ac_power") is True and
            data.get("marvell_controller_attached") is True and data.get("marvell_interface_published") is False
            and data.get("marvell_bluetooth_usb") is False and not data.get("compute_trial")
            and not data.get("fusion_trial"), "Need the recorded stopped plain station")
    log, identity = station.claim_tail(data["boot_session"])
    require(station.configuration_stop(log) and station.radio_job(stopped=True) and station.route_present()
            and station.trusted(station.RADIO/station.SCRIPT, station.COMBO_SCRIPT),
            "Need the pre-firmware stop, reviewed startup files and independent network")
    station.installed(station.REGISTRY)
    loaded = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     stderr=subprocess.DEVNULL, timeout=15, text=True)
    require(mesh.bt.plugin_loaded(loaded) and loaded.count(" " + mesh.bt.COMPOSITE + " (1.2) ") == 1
            and not any(defaults.bluetooth_health.crash_count(boot)), "Unexpected USB stack or current bus error")
    require(defaults.menu(start=True) and defaults.login_power() is not False and defaults.touch()
            and defaults.camera_job() and defaults.verify_stream_release(defaults.PASSIVE_RELEASES),
            "Check camera, touch and automatic Wi-Fi services")
    return identity


def main(action):
    require(action in ("prepare", "publish", "check") and
            mesh.lease.receipt.cover.checked_workspace() == mesh.COMBO.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Expected the original desktop on build 24G720")
    original = mesh.inventory(mesh.START.profile)
    files, payload = project(original)
    for name in start.CLIENTS:
        start.helper(name)
    if action == "prepare":
        prepare(original, files, payload)
        print("Private Combo profile verified. Only the HS06 personality file changed.")
        return
    mesh.check_start(mesh.START.profile, original)
    mesh.check_combo(mesh.COMBO.profile, files)
    pair = mesh.stage_clean.paired()
    usb, root = pair[0]
    if action == "publish":
        initial = maintenance()
        mesh.defaults.check_usb(usb, recommend=False)
        mesh.lease.checked_entry(usb, mesh.START, original, mesh.check_start)
        require(mesh.stage_clean.paired() == pair and maintenance() == initial, "Mount or startup changed")
        add_profile(usb, root, mesh.COMBO, files, mesh.check_combo)
    mesh.stage_clean.verify_inputs(usb, root)
    mesh.lease.checked_entry(usb, mesh.COMBO, files, mesh.check_combo)
    mesh.defaults.check_usb(usb, recommend=False)
    require(mesh.stage_clean.paired() == pair, "Recovery identity changed")
    print("Combo, fallback and recovery read back. No hardware trial or boot selection.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "publish", "check"))
    main(parser.parse_args().action)
