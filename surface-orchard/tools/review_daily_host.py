"""Exercise the binding-12 host-only selection on a disposable internal copy."""
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import tempfile

import daily_base
from fusion_state import require
import normal_typing as typing
import review_gpu_mapper as mapper
import stage_mesh as mesh
import stage_work as work
import surface_bluetooth as bt
from usb_gpu_visibility import inventory

CONFIG = "config.plist"
RUNTIME = "Drivers/OpenRuntime.efi"
VARIABLE = "Drivers/" + mapper.VARIABLE
TREE = "b9752c007369f3b0bb709564eef754e62722daa61f6f0d53fc6b7c5753dc2ebc"


def candidate(raw, original, flow):
    """Re-use the reviewed host personality, not the trial's GPU or DMA policy."""
    require(len(flow) == 392 and work.fingerprint(flow) == mesh.FLOW_TREE and
            flow[RUNTIME] == original.get(RUNTIME) and
            flow[bt.PLIST] == sha256(bt.payload(composite=True, host=True)).hexdigest() and
            mapper.HOST_OVERRIDE == mesh.TRANSPORT and
            not ({VARIABLE, bt.PLIST} & original.keys()), "Unexpected runtime or Bluetooth baseline")
    files, guarded = typing.candidate(raw, original)
    p = plistlib.loads(guarded)
    boot, security = p["Misc"]["Boot"], p["Misc"]["Security"]
    rows = [r for r in p["Kernel"]["Add"] if "bluetoolfixup" in r["BundlePath"].lower()]
    require(boot["LauncherOption"] == "Full" and security["AllowSetDefault"] is True and
            not p["Kernel"]["Force"] and len(rows) == 1 and rows[0]["Enabled"] is True and
            rows[0]["BundlePath"] == "BlueToolFixup.kext" and rows[0]["Comment"] == "V2.6.9",
            "Unexpected launcher or plugin")
    boot["LauncherOption"] = "Disabled"
    security["AllowSetDefault"] = False
    rows[0]["Enabled"] = False
    mapper.configure_variables(p, daily_host=True)
    data = bt.extend(plistlib.dumps(p, sort_keys=False), mesh=True)
    result = files | {CONFIG: sha256(data).hexdigest(), VARIABLE: flow[VARIABLE], bt.PLIST: flow[bt.PLIST]}
    require(len(result) == 409 and work.fingerprint(result) == TREE and
            {k for k in original if original[k] != result[k]} == {CONFIG},
            "Expected only the reviewed host additions and Type Cover guard")
    return result, data


def rehearse():
    require(os.getuid() == os.geteuid() != 0, "Use an unprivileged account")
    private = work.cover.checked_workspace()
    reference = private/daily_base.NAME
    profile = mesh.FLOW.profile
    daily_base.verify(reference)
    work.verify(work.WORK.profile, work.manifest()[0])
    flow = inventory(profile)
    mesh.check_flow(profile, flow)
    original = inventory(reference/"EFI/OC")
    current = reference/"EFI/OC"/CONFIG
    expected, data = candidate(current.read_bytes(), original, flow)
    work.cover.checked_source(work.cover.VALIDATOR, work.cover.VALIDATOR_SHA)
    with tempfile.TemporaryDirectory(dir=private, prefix="host-review-") as tmp:
        folder = Path(tmp)
        template = folder/"profiles/internal"
        template.parent.mkdir(mode=0o700)
        shutil.copytree(reference, template, symlinks=True)
        daily_base.verify(template)
        typing.stage(template, reference, lambda: daily_base.verify(reference))
        oc = template/"EFI/OC"
        cfg = oc/CONFIG
        original_cfg = cfg.stat()
        require(original_cfg.st_nlink == 1 and not cfg.samefile(current), "Linked scratch configuration")
        for key in (VARIABLE, bt.PLIST):
            source = work.cover.checked_source(profile/key, flow[key])
            (oc/key).parent.mkdir(parents=True, exist_ok=True)
            typing.new_file(oc/key, source.read_bytes())
        proposal = folder/"candidate.plist"
        typing.new_file(proposal, data)
        work.cover.compare_validation(current, proposal)
        before = inventory(oc)
        require(before == expected | {CONFIG: original[CONFIG]}, "Wrong staging inventory")
        work.exchange(cfg, proposal)
        try:
            require(inventory(oc) == expected, "Unexpected active inventory")
        finally:
            work.exchange(cfg, proposal)
        require(os.path.samestat(original_cfg, cfg.stat()) and inventory(oc) == before,
                "Configuration rollback failed")
        # Removing extra bundles is safe only in this private scratch copy.
        for path in (oc/typing.OLDER, oc/work.HID, oc/"Kexts"/bt.BUNDLE):
            shutil.rmtree(path)
        (oc/VARIABLE).unlink()
        daily_base.verify(template)
    daily_base.verify(reference)
    mesh.check_flow(profile, flow)
    print("Host copy: 409 OC files checked; original 401 and both loaders restored.")
    print("Disposable copy only. No internal EFI, startup job, NVRAM or USB changes.")


if __name__ == "__main__":
    rehearse()
