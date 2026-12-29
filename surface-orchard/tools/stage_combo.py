"""USB-only Start variants. Never change a running driver or normal boot."""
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
from fusion_state import automatic_profile, require
from stage_daily import add_profile, fingerprint
from update_camera_app import exchange


def variants():
    return ((mesh.COMBO, mesh.check_combo, mesh.COMBO_TREE),
            (mesh.TWIN, mesh.check_twin, mesh.TWIN_TREE),
            (mesh.PORT, mesh.check_port, mesh.PORT_TREE),
            (mesh.HOST, mesh.check_host, mesh.HOST_TREE))


def project(original, *, twin=False, port=False, host=False):
    bt = mesh.bt
    require(len(original) == 392 and fingerprint(original) == mesh.START_TREE and
            original.get(bt.PLIST) == mesh.sha256(bt.payload()).hexdigest(), "Unexpected Start source")
    payload = bt.payload(composite=True, twin=twin, port=port, host=host)
    files = original | {bt.PLIST: mesh.sha256(payload).hexdigest()}
    expected = variants()[variant_index(twin, port, host)][2]
    require(fingerprint(files) == expected, "Unreviewed USB configuration")
    return files, payload


def variant_index(twin, port, host):
    require(sum((twin, port, host)) <= 1, "Select one transport")
    return next((i for i, flag in enumerate((twin, port, host), 1) if flag), 0)


def prepare(original, files, payload, trial, verify):
    source, target = mesh.START.profile, trial.profile
    start.verify(source, original)
    if not os.path.lexists(target):
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest = Path(tmp)/"OC"
            shutil.copytree(source, dest, symlinks=True, copy_function=shutil.copyfile)
            mesh.check_start(dest, original)
            (dest/mesh.bt.PLIST).write_bytes(payload)
            verify(dest, files)
            mesh.lease.base.validation(dest)
            exchange(dest, target, exclusive=True)
    verify(target, files)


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


def combo_desktop(*, twin=False, port=False):
    from camera_runtime import registry
    from check_airdrop import linked_port
    import boot_power
    data = station.report()
    require(data.get("ac_power") is True and data.get("fusion_trial") == "auto"
            and automatic_profile(data) == "start.cfg"
            and data.get("marvell_interface_published") is True and data.get("marvell_bluetooth_usb") is True
            and station.route_present() and station.radio_job(), "Need a working predecessor station")
    ports = registry("-c", "AppleUSBHostPort", 3)
    require(not (twin and port), "Choose one USB profile")
    expected = (("port", "legacy-compatible") if port else
                ("twin", "matched") if twin else ("composite", "original"))
    require((mesh.bt.selection(ports), mesh.bt.legacy_label(ports, registry("-c", "IOUSBDevice", 1))) == expected,
            "Need the expected predecessor USB views")
    link = linked_port(registry("-c", "MarvellW8897Controller", 6))
    require(link and mesh.defaults.bluetooth_health.check(data["boot_session"]) and
            mesh.defaults.menu(start=True) and mesh.defaults.login_power() is not False and
            mesh.defaults.touch() and mesh.defaults.camera_job() and
            mesh.defaults.verify_stream_release(mesh.defaults.PASSIVE_RELEASES), "Check current desktop services")
    boot_power.run("check")
    if port:
        identity = mesh.bt.port_identity(ports)
        require(identity, "Missing the Port registry pair")
        return data["boot_session"], link, identity
    return data["boot_session"], link


def main(action, *, twin=False, port=False, host=False):
    require(action in ("prepare", "publish", "check") and
            mesh.lease.receipt.cover.checked_workspace() == mesh.COMBO.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Expected the original desktop on build 24G720")
    original = mesh.inventory(mesh.START.profile)
    index = variant_index(twin, port, host)
    files, payload = project(original, twin=twin, port=port, host=host)
    trial, verify, _ = variants()[index]
    if index:
        prior, check_prior, _ = variants()[index-1]
        fallback, _ = project(original, twin=port, port=host)
        check_prior(prior.profile, fallback)
    for name in start.CLIENTS:
        start.helper(name)
    if action == "prepare":
        prepare(original, files, payload, trial, verify)
        print(f"Private {trial.slug} profile verified. Only the HS06 personality file changed.")
        return
    mesh.check_start(mesh.START.profile, original)
    verify(trial.profile, files)
    pair = mesh.stage_clean.paired()
    usb, root = pair[0]
    if action == "publish":
        def gate():
            if host:
                station.installed(station.LOGIN)
                return station.login_guard()
            return combo_desktop(twin=port) if index else maintenance()

        initial = gate()
        mesh.defaults.check_usb(usb, recommend=False)
        mesh.lease.checked_entry(usb, mesh.START, original, mesh.check_start)
        if index:
            mesh.lease.checked_entry(usb, prior, fallback, check_prior)
        require(mesh.stage_clean.paired() == pair and gate() == initial, "Mount or startup changed")
        add_profile(usb, root, trial, files, verify)
    mesh.stage_clean.verify_inputs(usb, root)
    mesh.lease.checked_entry(usb, trial, files, verify)
    mesh.defaults.check_usb(usb, recommend=False)
    require(mesh.stage_clean.paired() == pair, "Recovery identity changed")
    print(f"{trial.slug}, fallback and recovery read back. No hardware trial or boot selection.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "publish", "check"))
    variant = parser.add_mutually_exclusive_group()
    variant.add_argument("--twin", action="store_true", help="Check both HS06 registry views")
    variant.add_argument("--port", action="store_true", help="Test legacy transport selection on HS06")
    variant.add_argument("--host", action="store_true", help="Test HS06 USB host compatibility")
    args = parser.parse_args()
    main(args.action, twin=args.twin, port=args.port, host=args.host)
