"""Add only the optional compute.cfg on verified recovery media. Never select or run it."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from zipfile import BadZipFile

from check_restart import check_picker
from front_frame_on_mount import volumes
from review_gpu_mapper import (APPLE, GPU, MANUAL, MANUAL_MARKER, PROFILE, ROOT, TRIAL,
                               VARIABLE, reviewed_copy)
from review_normal_video import FINDINGS, normalized_validation
from stage_daily import add_profile, fingerprint
from stage_front_id import Trial
from stage_preview import run as check_preview
from update_camera_app import exchange
from usb_gpu_visibility import inventory

COMPUTE = Trial("compute", MANUAL, "GP106 manual identity and memory qualification", "-1")
TREE = "0ed0ad04f2226eae0f0c674aa930cc195b94acd7db64fa6c7de5be50a0da0956"


def policy(cfg):
    check_picker(cfg)
    boot, security = cfg["Misc"]["Boot"], cfg["Misc"]["Security"]
    variables = cfg["NVRAM"]
    drivers = cfg["UEFI"]["Drivers"]
    early = [(d["Path"], d["Enabled"], d["Arguments"]) for d in drivers if d["LoadEarly"]]
    kexts = cfg["Kernel"]["Add"]
    experiments = [e["BundlePath"] for e in kexts if any(
        s in e["BundlePath"].casefold() for s in ("orchard", "marvell", "gp106"))]
    if (boot["LauncherOption"]!="Disabled" or security["AllowSetDefault"] is not False or
            variables["WriteFlash"] is not False or cfg["UEFI"]["Quirks"]["ForceOcWriteFlash"] is not False or
            variables["LegacyOverwrite"] is not False or variables["LegacySchema"] or
            any(variables["Delete"].values()) or
            any(arg.startswith("dart=") for arg in variables["Add"][APPLE]["boot-args"].split()) or
            early!=[(VARIABLE,True,""),("OpenRuntime.efi",True,"")] or
            any(d["Enabled"] and d["Path"]=="ResetNvramEntry.efi" for d in drivers) or
            cfg["Kernel"]["Quirks"]["DisableIoMapper"] is not False or
            cfg["Kernel"]["Quirks"]["DisableIoMapperMapping"] is not False or
            cfg["DeviceProperties"]["Add"][GPU]!={TRIAL:b"\1",MANUAL_MARKER:b"\1"} or
            experiments!=[MANUAL+".kext"] or kexts[-1]["BundlePath"]!=MANUAL+".kext" or
            kexts[-1]["Enabled"] is not True):
        raise ValueError("Wrong manual probe, concurrent trial, picker or variable policy")


def validate(folder, files):
    if (folder.is_symlink() or len(files)!=383 or fingerprint(files)!=TREE or
            inventory(folder)!=files):
        raise ValueError("Not the reviewed manual-only profile")
    policy(plistlib.loads((folder/"config.plist").read_bytes()))


def prepare(archive, build):
    target = COMPUTE.profile
    with reviewed_copy(archive,build,manual=True) as (config,result):
        original = result["baseline"]
        findings = normalized_validation(original["output"], PROFILE/"config.plist")
        if (not result["no_additional_validation_errors"] or original["exit_code"]!=1 or
                sha256(findings.encode()).hexdigest()!=FINDINGS):
            raise ValueError("Different validator findings")
        files = inventory(config.parent)
        validate(config.parent,files)
        if not target.exists() and not target.is_symlink():
            with tempfile.TemporaryDirectory(dir=target.parent) as work:
                copy = Path(work)/"checked"
                shutil.copytree(config.parent,copy,symlinks=True,copy_function=shutil.copyfile)
                validate(copy,files)
                exchange(copy,target,exclusive=True)
    validate(target,files)
    print("Private 383-file compute profile verified; three original validator findings. No USB write.")


def media(mode):
    if mode not in ("publish","check"):
        raise ValueError("Unknown media operation")
    files = inventory(COMPUTE.profile)
    validate(COMPUTE.profile,files)
    mounted = volumes()
    if not mounted:
        raise ValueError("Need distinct verified Kingston and installed recovery volumes")
    check_preview("check")  # Also verifies native, lab and the original recovery chain.
    if volumes()!=mounted:
        raise ValueError("Recovery media changed")
    stick, installed = mounted
    if mode=="publish":
        add_profile(stick,installed,COMPUTE,files,validate)
    shortcut = stick/"compute.cfg"
    if volumes()!=mounted or shortcut.is_symlink() or shortcut.read_bytes()!=COMPUTE.shortcut:
        raise ValueError("Changed compute shortcut or media")
    validate(stick/"SB2/compute",files)
    print("Verified compute.cfg. No default, boot variable, hardware or internal EFI change.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action",required=True)
    private = commands.add_parser("prepare")
    private.add_argument("archive",type=Path)
    private.add_argument("build",type=Path)
    commands.add_parser("publish")
    commands.add_parser("check")
    args = parser.parse_args()
    folder = COMPUTE.profile.parent
    if (os.getuid()==0 or folder.resolve(strict=True)!=ROOT/"private" or
            folder.stat().st_uid!=os.getuid() or folder.stat().st_mode & 0o077 or
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()!=b"24G720"):
        raise ValueError("Use the original private checkout on the 24G720 desktop")
    if args.action=="prepare":
        prepare(args.archive,args.build.absolute())
    else:
        media(args.action)


if __name__=="__main__":
    try:
        main()
    except (KeyError, OSError, ValueError, BadZipFile, subprocess.SubprocessError,
            plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
