"""Arm a one-time unprivileged USB publisher; never change a startup disk or request a restart."""
import argparse
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import time

from gp106_aperture import NEW, ROOT, configuration, metadata, publish
from kingston_mount_rule import TARGET
from usb_gpu_visibility import inventory

LABEL = "art.lazying.surface-orchard.stage-timed-gpu"
AGENT = Path.home()/"Library/LaunchAgents"/(LABEL+".plist")
RESULT = ROOT/"private/last-gpu-usb-stage.json"


def job(bundle,installed):
    return dict(Label=LABEL, ProgramArguments=[sys.executable,str(Path(__file__).resolve()),
                "--run",str(bundle),str(installed)],RunAtLoad=True,ProcessType="Background")


def ready():
    return TARGET.is_mount() and (TARGET/"SB2/machine.json").is_file()


def inputs(bundle):
    if bundle.parent.parent != ROOT/"build" or bundle.name != NEW+".kext":
        raise ValueError("Unexpected trial bundle")
    cfg = ROOT/"private/gp106-aperture/config.plist"
    base = ROOT/"private/efi-2026-11-26/EFI/OC/config.plist"
    expected = configuration(plistlib.loads(base.read_bytes()))
    if (plistlib.loads(cfg.read_bytes()) != expected or expected["Misc"]["Boot"]["Timeout"] != 5
            or plistlib.loads((bundle/"Contents/Info.plist").read_bytes()) != metadata()
            or inventory(bundle) != inventory(cfg.parent/"Kexts"/bundle.name)):
        raise ValueError("Timed trial or reviewed kext changed")


def stage(bundle,installed):
    inputs(bundle)
    if not ready():
        raise ValueError("Kingston not uniquely mounted")
    return publish(TARGET,installed,bundle)


def record(status, files=0):
    with tempfile.NamedTemporaryFile("w",dir=RESULT.parent,delete=False) as f:
        json.dump(dict(status=status,verified_usb_files=files,
                       boot_session=subprocess.check_output(["sysctl","-n","kern.bootsessionuuid"],text=True).strip()),f)
    os.replace(f.name,RESULT)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    modes=p.add_mutually_exclusive_group(required=True)
    modes.add_argument("--install",action="store_true")
    modes.add_argument("--run",action="store_true")
    p.add_argument("bundle",type=Path); p.add_argument("installed",type=Path)
    a=p.parse_args()
    if os.getuid()==0:
        raise ValueError("Run as the desktop user only")
    bundle=a.bundle.resolve(strict=True)
    # Do not require the Linux volume to be mounted before launchd starts the job.
    installed=a.installed
    if installed != Path("/Volumes/Ubuntu"):
        raise ValueError("Unexpected installed Ubuntu path")
    config=job(bundle,installed)
    inputs(bundle)
    if a.install:
        if AGENT.exists():
            if AGENT.is_symlink() or plistlib.loads(AGENT.read_bytes()) != config:
                raise ValueError("Existing different login agent")
        else:
            with AGENT.open("xb") as f:
                plistlib.dump(config,f)
        if plistlib.loads(AGENT.read_bytes()) != config:
            raise ValueError("Login job failed verification")
        print("Armed for the next graphical login only; no reboot or boot selection requested.")
        return
    # No sustained polling: mounts can appear just after graphical login.
    for _ in range(30):
        if ready() and (installed/"home/lachlan/Orchard-GPU-Trial/handoff.json").is_file():
            break
        time.sleep(2)
    try:
        count=stage(bundle,installed)
        record("verified",count)
    except (ValueError,OSError,KeyError,subprocess.SubprocessError) as exc:
        record("not verified")
        raise SystemExit(f"STOP: {exc}")
    finally:
        if AGENT.exists() and not AGENT.is_symlink() and plistlib.loads(AGENT.read_bytes()) == config:
            AGENT.unlink()
    print(f"Verified {count} timed GPU USB files. Normal boot unchanged.")


if __name__=="__main__":
    main()
