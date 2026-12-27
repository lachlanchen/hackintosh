"""Optional Kingston-only isolation of the Bluetooth plugin. No system or default edits."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from uuid import UUID

import after_restart as audit
import bluetooth_health
import recovery_separate as recovery
import stage_work as work
from check_restart import check_picker
from fusion_state import require
from stage_daily import add_profile, fingerprint
from stage_front_id import Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory, verify_inputs


CLEAN = Trial("clean", work.WORK.driver, "Work without BlueToolFixup", "-1")
TREE = "df6d5721892b3b56ca1824080c64a5a1e0cca07461f583576850188d99a64b1b"
PLUGIN = "as.acidanthera.BlueToolFixup"


def project(files, encoded):
    require(len(files) == 388 and fingerprint(files) == work.TREE and
            sha256(encoded).hexdigest() == files.get("config.plist"), "Expected the recorded Work source")
    cfg = plistlib.loads(encoded)
    check_picker(cfg)
    kernel = cfg["Kernel"]
    rows = [row for row in kernel["Add"] if "bluetoolfixup" in row["BundlePath"].lower()]
    require(not kernel["Force"] and len(rows) == 1 and rows[0]["BundlePath"] == "BlueToolFixup.kext"
            and rows[0]["Enabled"] is True and rows[0]["Comment"] == "V2.6.9",
            "Missing or ambiguous Bluetooth plugin")
    rows[0]["Enabled"] = False
    proposal = plistlib.dumps(cfg, sort_keys=False)
    updated = files | {"config.plist": sha256(proposal).hexdigest()}
    require(fingerprint(updated) == TREE, "Unexpected Bluetooth isolation payload")
    return updated, proposal


def verify(folder, files):
    require(folder.resolve(strict=True) == folder and fingerprint(files) == TREE and
            inventory(folder) == files, "Unexpected clean profile")
    work.native.check(folder, files)
    work.cover.compare_validation(work.WORK.profile/"config.plist", folder/"config.plist")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", folder/work.HID],
                   check=True, timeout=30, capture_output=True)
    require(inventory(folder) == files, "Isolation profile changed during verification")


def prepare(files, proposal):
    target = CLEAN.profile
    require(not target.is_symlink(), "Refuse linked clean profile")
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest = Path(tmp)/"OC"
            shutil.copytree(work.WORK.profile, dest, symlinks=True, copy_function=shutil.copyfile)
            require(fingerprint(inventory(dest)) == work.TREE, "Changed Work copy")
            (dest/"config.plist").write_bytes(proposal)
            verify(dest, files)
            exchange(dest, target, exclusive=True)
    verify(target, files)


def plugin_loaded(output):
    # Missing or incomplete kernel inventory is not evidence of a clean boot.
    lines = output.splitlines()
    require(sum(" as.vit9696.Lilu (1.7.2) " in line for line in lines) == 1 and
            any(" art.lazying.driver.OrchardFrontVideo " in line for line in lines) and
            not any("BTLEAdvFixup" in line for line in lines), "Unrecognized extension inventory")
    rows = [line for line in lines if PLUGIN in line]
    require(not rows or (len(rows) == 1 and f" {PLUGIN} (2.6.9) " in rows[0]),
            "Unexpected Bluetooth plugin version")
    return bool(rows)


def station(*, before):
    data = audit.report()
    boot = UUID(str(data["boot_session"]))
    require(boot.int and audit.native.startup_profile(data) == "native" and
            not data.get("fusion_trial") and not data.get("compute_trial"),
            "Expected the USB station, not plain macOS or a hardware trial")
    rows = audit.native.registry("-c", audit.typing_status.CLASS, 1)
    require(audit.typing_status.status(rows)[0] == 0 and rows[0]["QuietTimeAfterTyping"] == 400,
            "Expected the Work typing guard")
    output = subprocess.check_output(["/usr/bin/kmutil", "showloaded", "--list-only"],
                                     stderr=subprocess.DEVNULL, timeout=15, text=True)
    require(plugin_loaded(output) == before, "Bluetooth plugin state does not match this step")
    record = CLEAN.profile.parent/"before-clean.sha256"
    if before:
        require(bluetooth_health.signature() == "invalid" and not any(bluetooth_health.crash_count(boot)),
                "Expected the Work signature discrepancy without a current Bluetooth bus error")
        require(audit.defaults.dispatch() and audit.defaults.menu() and audit.defaults.login_power() is not False
                and audit.defaults.camera_job() and audit.camera.verify_stream_release(audit.camera.PASSIVE_RELEASES)
                and audit.defaults.touch(), "Check daily startup before maintenance")
    require(audit.baseline(record, boot, before) == before, "Expected a different boot after isolation")
    return data, boot


def paired():
    rows, pair = recovery.media.scan()
    key = recovery.identify(rows, pair)
    recovery.pin(CLEAN.profile.parent/"recovery-pair-v1", key[0], remember=False)
    require(recovery.plan(pair) is None, "Separate the two recovery mounts first")
    mounts = tuple(Path(v["MountPoint"]) for v in pair)
    return mounts, key, work.lease.base.mounted_identity(mounts)


def media(files, publish):
    identity = paired()
    mounts = identity[0]
    usb = mounts[0]
    if publish:
        audit.defaults.check_usb(usb, recommend=False)
        station(before=True)
        require(paired() == identity, "Recovery pair changed before publication")
        add_profile(*mounts, CLEAN, files, verify)
    verify_inputs(*mounts)
    work.lease.checked_entry(usb, CLEAN, files, verify)
    audit.defaults.check_usb(usb, recommend=False)
    require(paired() == identity, "Recovery pair changed during readback")
    print("Verified clean.cfg, Work and recovery. Bluetooth power without the plugin remains untested.")


def main(action):
    require(work.cover.checked_workspace() == CLEAN.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720",
            "Use the original 24G720 desktop")
    if action == "after":
        data, boot = station(before=False)
        print("Different USB station boot, 400 ms guard, BlueToolFixup absent.")
        return audit.observe(data, boot, prepare=False)
    work.cover.checked_source(work.cover.VALIDATOR, work.cover.VALIDATOR_SHA)
    original, encoded = work.manifest()
    work.verify(work.WORK.profile, original)
    files, proposal = project(original, encoded)
    if action == "prepare":
        prepare(files, proposal)
        print("Private clean profile verified. No boot media changed.")
    else:
        require(action in ("check", "publish"), "Unknown maintenance action")
        verify(CLEAN.profile, files)
        media(files, action == "publish")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "publish", "check", "after"))
    try:
        raise SystemExit(main(parser.parse_args().action))
    except audit.ERRORS as exc:
        raise SystemExit("Stopped: " + str(exc))
