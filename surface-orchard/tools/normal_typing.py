"""Project the qualified Type Cover driver onto the internal daily profile only."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

import daily_base
import normal_station as station
import stage_work as work
import typing_status
import undo_typing as undo
from check_defaults import NORMAL_TREE, checked_payload, payload_state
from fusion_state import require
from normal_front import new_file
from review_normal_video import checked_source
from usb_gpu_visibility import inventory

STOCK = "Kexts/" + work.cover.PLUGIN
OLDER = "Kexts/OrchardStockHID.kext"
HELPER = "undo_typing.py"
UNDO_PIN = "79a774cb0f2135b7798f592fb146dec3e1dbc9547241223903f5f0e740c6bb08"


def candidate(raw, original):
    files, data = work.guarded_copy(raw, original, 401, NORMAL_TREE, work.REHEARSAL)
    config = plistlib.loads(data)
    rows = config["Kernel"]["Add"]
    stock = plistlib.loads(raw)["Kernel"]["Add"][11]
    require(rows[11]["MinKernel"] == rows[11]["MaxKernel"] == "24.6.0",
            "Unexpected typing guard kernel range")
    # The USB trial targets one kernel. Internal boot must retain stock input
    # outside that exact range, including when booting an older system.
    # ocvalidate rejects duplicate BundlePath entries even for disjoint ranges.
    older = stock | {"BundlePath": OLDER.split("/")[1], "MaxKernel": "24.5.99"}
    rows[11:12] = [older, rows[11], stock | {"MinKernel": "24.6.1"}]
    files.update({OLDER + name[len(STOCK):]: pin for name, pin in original.items()
                  if name.startswith(STOCK + "/")})
    data = plistlib.dumps(config, sort_keys=False)
    files["config.plist"] = sha256(data).hexdigest()
    require(payload_state(files) == "guarded", "Unexpected internal input selection")
    return files, data


def check_kit(kit):
    checked_source(kit/HELPER, UNDO_PIN)
    station.verify_kit(kit)
    return undo.recovery(kit)


def prepare_kit(kit, raw):
    station.verify_kit(kit)
    require(sha256(raw).hexdigest() == undo.station.AFTER, "Not the original daily configuration")
    helper = checked_source(Path(__file__).resolve().with_name(HELPER), UNDO_PIN)
    for name, data in ((undo.BACKUP, raw), (HELPER, helper.read_bytes())):
        require((kit/name).resolve() == kit/name, "Redirected backup destination")
        new_file(kit/name, data)
    check_kit(kit)


def signature(path):
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", path],
                   check=True, capture_output=True, timeout=30)


def stage(root, reference, guard):
    """Publish only complete bundles. Never edit an existing driver."""
    original = inventory(reference/"EFI/OC")
    projected, _ = candidate((reference/"EFI/OC/config.plist").read_bytes(), original)
    expected = original.copy()
    oc = root/"EFI/OC"
    guard()
    if inventory(oc) == projected | {"config.plist": undo.station.AFTER}:
        for name in (OLDER, work.HID):
            signature(oc/name)
        require(checked_payload(root)[1] == "inactive", "Unexpected rollback payload")
        return
    for name, source in ((OLDER, reference/"EFI/OC"/STOCK), (work.HID, work.WORK.profile/work.HID)):
        batch = {key: value for key, value in projected.items() if key.startswith(name + "/")}
        guard()
        existing = inventory(oc)
        if existing == expected:
            require(not (oc/name).exists(), "Unexpected input bundle destination")
            with tempfile.TemporaryDirectory(dir=root, prefix="orchard-input-") as tmp:
                folder = Path(tmp)/Path(name).name
                shutil.copytree(source, folder, symlinks=True, copy_function=shutil.copyfile)
                signature(folder)
                require(inventory(folder) == {k[len(name)+1:]: v for k,v in batch.items()},
                        "Input copy failed readback")
                guard()
                work.exchange(folder, oc/name, exclusive=True)
        expected.update(batch)
        require(inventory(oc) == expected, "Unrecognized files during input staging")
        signature(oc/name)
    require(checked_payload(root)[1] == "inactive", "Expected stock input before switching")


def switch(root, kit, proposal, guard, identity, flush):
    """Only config.plist selects the driver. Recovery never needs a mounted USB."""
    flush()
    require(checked_payload(root)[1] == "inactive" and undo.state(root, kit) == "stock",
            "Unexpected daily selection before switch")
    checked_source(proposal, undo.ACTIVE)
    guard()
    try:
        station.replace_config(root/"EFI/OC/config.plist", proposal, undo.ACTIVE)
        flush()
        identity()
        require(checked_payload(root)[1] == "guarded" and undo.state(root, kit) == "guarded",
                "Input selection failed readback")
        guard()
    except BaseException:
        identity()
        undo.restore(root, kit, station.replace_config)
        flush()
        raise


def add_guard(template, reference):
    """Operate only on the disposable internal workspace before publication."""
    private = work.cover.checked_workspace()
    require(template.resolve(strict=True) == template and template.parent.parent.parent == private
            and template.parent.name == "profiles" and template.name == "internal"
            and template.stat().st_dev == private.stat().st_dev and reference == private/daily_base.NAME,
            "Require an unpublished private daily workspace")
    oc = template/"EFI/OC"
    previous = reference/"EFI/OC/config.plist"
    original, state = checked_payload(template)
    require(state == "original", "Expected a clean daily copy")
    files, data = candidate(previous.read_bytes(), original)
    stage(template, reference, lambda: daily_base.verify(reference))
    cfg = oc/"config.plist"
    require(cfg.stat().st_nlink == 1 and not cfg.samefile(previous), "Linked configuration")
    cfg.write_bytes(data)
    work.cover.checked_source(work.cover.VALIDATOR, work.cover.VALIDATOR_SHA)
    work.cover.compare_validation(previous, cfg)
    for key in files.keys() - original.keys():
        (oc/key).chmod(0o400)
    require(checked_payload(template) == (files, "guarded"), "Candidate changed")
    return files


def rehearse(folder, reference, kit, proposal):
    scratch = folder/"copy"
    shutil.copytree(reference, scratch, symlinks=True, copy_function=shutil.copyfile)
    def guard():
        require(scratch.resolve(strict=True) == scratch and scratch.stat().st_dev == folder.stat().st_dev,
                "Scratch volume changed")
    stage(scratch, reference, guard)
    switch(scratch, kit, proposal, guard, guard, lambda: None)
    undo.restore(scratch, kit, station.replace_config)
    require(checked_payload(scratch)[1] == "inactive", "Failed stock input rollback")
    for name in (OLDER, work.HID):
        work.exchange(scratch/"EFI/OC"/name, folder/Path(name).name, exclusive=True)
    require(inventory(scratch) == inventory(reference), "Rehearsal failed exact restoration")
    print("Private copy: 407 files, both input signatures, selection and exact 401-file rollback passed.")


def run(mode, esp, *, confirmed=False):
    require(mode in ("review", "prepare", "install", "verify"), "Unknown input action")
    installing = mode == "install"
    require(not installing or confirmed is True, "First confirm physical typing, drag, gestures and wake on USB")
    private = work.cover.checked_workspace()
    reference = private/daily_base.NAME
    daily_base.verify(reference)
    require(esp.parent == Path("/Volumes") and esp.resolve(strict=True) == esp and esp.is_mount(),
            "Pass the exact mounted internal EFI")
    require(subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"]).strip() == b"24G720"
            and os.uname().release == "24.6.0", "Unqualified macOS version")
    paths = work.lease.old.detected_paths()
    media = work.lease.base.mounted_identity(paths)
    usb = paths[0]/"SB2"
    pin = station.verify_kit(usb)
    disk = station.disk("disk0s1")

    def identity():
        station.mount_guard(esp, disk, pin, installing)
        require(bool(os.statvfs(esp).f_flag & os.ST_RDONLY) != installing, "Unexpected mount flags")

    def guard():
        identity()
        require(work.lease.base.mounted_identity(paths) == media and station.verify_kit(usb) == pin,
                "Recovery media changed")
        if mode in ("install", "verify"):
            require(check_kit(usb) == pin, "Input recovery kit changed")

    guard()
    work.cover.checked_source(work.cover.VALIDATOR, work.cover.VALIDATOR_SHA)
    work.lease.verify_inputs(*paths)
    work.verify(work.WORK.profile, work.manifest()[0])
    require(work.check_jobs() == 0, "Daily service verification failed")
    guard()
    if mode == "verify":
        require(checked_payload(esp)[1] == "guarded" and undo.state(esp, usb) == "guarded",
                "Expected guarded daily profile")
        for name in (OLDER, work.HID):
            signature(esp/"EFI/OC"/name)
        guard()
        print("Read-only verification: both loaders, 407 files, stock fallback and recovery kit matched.")
        return
    require(undo.station.state(esp, usb) == "station", "Unknown internal selection")
    raw = (reference/"EFI/OC/config.plist").read_bytes()
    _, data = candidate(raw, inventory(reference/"EFI/OC"))
    with tempfile.TemporaryDirectory(dir=private, prefix="review-input-") as scratch:
        folder = Path(scratch)
        local = folder/"rescue"
        local.mkdir()
        for name in (*undo.station.KIT, station.HELPER):
            shutil.copyfile(usb/name, local/name)
        prepare_kit(local, raw)
        proposal = folder/"candidate.plist"
        new_file(proposal, data)
        work.cover.compare_validation(reference/"EFI/OC/config.plist", proposal)
        rehearse(folder, reference, local, proposal)
        require(undo.state(esp, local) == "stock", "Previous input or base files changed")
        daily_base.verify(reference)
        guard()
        if installing:
            require(typing_status.check() == 0, "Expected active USB typing guard")
            power = subprocess.check_output(["/usr/bin/pmset", "-g", "ps"], text=True, timeout=10)
            require("AC Power" in power.splitlines()[0], "Keep AC connected for activation")
            stage(esp, reference, guard)
            switch(esp, local, proposal, guard, identity, station.flush)
            print("Selected typing guard for the next normal boot. No hot swap or restart.")
        else:
            require(checked_payload(esp)[1] in ("original", "inactive"), "Unrecognized daily profile")
            if mode == "prepare":
                prepare_kit(usb, raw)
                station.flush()
                guard()
                require(check_kit(usb) == pin and undo.state(esp, usb) == "stock", "Recovery check failed")
                print("Kingston backup and undo_typing.py verified. Internal EFI remains read-only.")
            else:
                print("Review only. No boot volume changed.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("review", "prepare", "install", "verify"))
    parser.add_argument("esp", type=Path)
    parser.add_argument("--confirmed-input-and-wake", action="store_true")
    args = parser.parse_args()
    try:
        run(args.action, args.esp, confirmed=args.confirmed_input_and_wake)
    except (OSError, ValueError, KeyError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
