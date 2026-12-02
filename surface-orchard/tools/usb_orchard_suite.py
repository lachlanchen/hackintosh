"""Publish one opt-in GRUB menu on the verified Kingston. Never change default boot."""
import argparse
import copy
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from prepare_live_check import disk
from stage_experiments import profiles
from stage_gp106_identity import NAME, candidate
from stage_test_efi import BUNDLE, ROOT, validate_pair
from usb_gpu_visibility import ENTRY, inventory, verify_inputs
from verify_recovery import digest

LABELS = (("full", "Full hardware trial - GPU identity, Wi-Fi names, manual radio"),
          ("wifi", "Wi-Fi and Bluetooth only - normal GPU power settings"),
          ("gpu", "GPU identity only - no experimental radio"))


def configurations(baseline):
    p = profiles(baseline)
    gpu = candidate(baseline, p["gpu-visibility"])
    wifi = p["wifi-names"]
    full = copy.deepcopy(gpu)
    radio, = [e for e in wifi["Kernel"]["Add"] if e["BundlePath"] == BUNDLE]
    full["Kernel"]["Add"].append(copy.deepcopy(radio))
    return {"full": full, "gpu": gpu, "wifi": wifi}


def menu():
    lines = ["set timeout=-1", "set default=0"]
    for key, label in LABELS:
        lines += [f"menuentry '{label}' {{",
                  f"  if chainloader /SB2/orchard/{key}/OpenCore.efi; then", "    boot", "  fi", "}"]
    lines += ["menuentry 'Return to Ubuntu recovery menu' {", "  configfile /boot/grub/grub.cfg", "}"]
    return ("\n".join(lines) + "\n").encode("ascii")


def publish(usb, installed):
    kit, final, shortcut = usb / "SB2", usb / "SB2/orchard", usb / "orchard.cfg"
    if final.exists() or shortcut.exists():
        raise FileExistsError("Existing suite or shortcut; no overwrite")
    part, protected, passive, passive_files = verify_inputs(usb, installed)
    if inventory(kit / "gpu-visibility") != passive_files or (usb / "gpu.cfg").read_bytes() != ENTRY:
        raise ValueError("Previously booted passive profile changed")
    protected[usb / "gpu.cfg"] = digest(usb / "gpu.cfg")
    radio_source, gpu_source = passive.parent / "wifi-names", ROOT / "private/gp106-identity"
    radio_manifest = json.loads((passive.parent / "readback.json").read_bytes())
    wifi_files = {k.split("/", 1)[1]:v for k,v in radio_manifest.items() if k.startswith("wifi-names/")}
    radio_bundle = radio_source / "Kexts" / BUNDLE
    radio_pin = json.loads((ROOT / "results/scan-list/marvell-build-verification.json").read_bytes())
    radio_info = plistlib.loads((radio_bundle / "Contents/Info.plist").read_bytes())
    if (inventory(radio_source) != wifi_files or radio_pin["automatic_firmware_start"] is not False or
            radio_info["IOKitPersonalities"]["MarvellW8897-PCIe"]["MarvellAutoStart"] is not False or
            digest(radio_bundle / "Contents/MacOS/MarvellW8897Kext") != radio_pin["kext_sha256"] or
            radio_pin["kext_sha256"] == "6b05550ea5250fec86ffb91be5968fb297426c3dcf2c7077b4628dc2d18db6d3"):
        raise ValueError("Radio is not the separately built, manual-start scan-list driver")
    baseline = kit / "radio-before.plist"
    configs = configurations(plistlib.loads(baseline.read_bytes()))
    if any(plistlib.loads((p / "config.plist").read_bytes()) != configs[k]
           for k,p in (("wifi",radio_source),("gpu",gpu_source))):
        raise ValueError("Isolated boot configuration mismatch")
    gp = NAME + ".kext"
    gpu_files = passive_files.copy()
    gpu_files.update({"Kexts/" + gp + "/" + k:v for k,v in inventory(gpu_source / "Kexts" / gp).items()})
    gpu_files["config.plist"] = digest(gpu_source / "config.plist")
    if inventory(gpu_source) != gpu_files:
        raise ValueError("Unexpected GPU trial files")
    # The startup daemon must skip an unknown build/UUID before invoking the firmware client.
    if digest(Path("/Library/Application Support/SurfaceOrchard/Radio/start-trial.sh")) != digest(ROOT / "radio/start-trial.sh"):
        raise ValueError("Unrecognized radio startup policy")
    def same_medium():
        now = disk(usb)
        if (any(not part.get(k) or part[k] != now.get(k) for k in ("DeviceIdentifier", "VolumeUUID", "MountPoint"))
                or usb.stat().st_dev != os.stat(now["DeviceNode"]).st_rdev):
            raise ValueError("USB mount identity changed")
    validator = ROOT / "build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate"
    with tempfile.TemporaryDirectory(dir=ROOT / "private") as local:
        full = Path(local) / "full"
        shutil.copytree(gpu_source, full)
        shutil.copytree(radio_bundle, full / "Kexts" / BUNDLE)
        cfg = full / "config.plist"
        cfg.write_bytes(plistlib.dumps(configs["full"], sort_keys=False))
        if not validate_pair(validator, baseline, cfg)["no_additional_validation_errors"]:
            raise ValueError("Full config has new OpenCore validator findings")
        full_files = gpu_files | {k:v for k,v in wifi_files.items() if k.startswith("Kexts/" + BUNDLE + "/")}
        full_files["config.plist"] = digest(cfg)
        if inventory(full) != full_files:
            raise ValueError("Full profile contains unrelated changes")
        expected = {key + "/" + k:v for key, files in (("gpu",gpu_files),("wifi",wifi_files),("full",full_files))
                    for k,v in files.items()}
        same_medium()
        with tempfile.TemporaryDirectory(prefix=".orchard-stage-", dir=kit) as scratch:
            staging = Path(scratch) / "payload"
            for key,p in (("full",full),("wifi",radio_source),("gpu",gpu_source)):
                shutil.copytree(p, staging / key, copy_function=shutil.copyfile)
            subprocess.run(["/bin/sync"], check=True)
            if inventory(staging) != expected:
                raise ValueError("USB readback failed; no boot shortcut published")
            same_medium()
            if any(digest(p) != h for p,h in protected.items()) or final.exists() or shortcut.exists():
                raise ValueError("Recovery files or destination changed")
            staging.rename(final)
            with shortcut.open("xb") as f:
                f.write(menu())
                f.flush()
                os.fsync(f.fileno())
            subprocess.run(["/bin/sync"], check=True)
            same_medium()
            if (shortcut.read_bytes() != menu() or inventory(final) != expected or
                    any(digest(p) != h for p,h in protected.items())):
                raise ValueError("Final readback failed; do not select suite")
    print(f"PASS: {len(expected)} files and /orchard.cfg read back. Default and recovery preserved.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("usb", type=Path)
    p.add_argument("installed", type=Path)
    p.add_argument("reviewed_gpu_bundle", type=Path)
    a = p.parse_args()
    from stage_gp106_identity import stage
    stage(a.reviewed_gpu_bundle.resolve(strict=True))
    publish(a.usb.resolve(strict=True), a.installed.resolve(strict=True))
