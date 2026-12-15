"""Update only the optional compute.cfg executable. Never select or run it."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from zipfile import BadZipFile

from check_restart import check_picker, route_present
from front_frame_on_mount import volumes
from normal_front import mounted as check_mount
from normal_station import verify_kit
from prepare_live_check import disk
from review_gpu_mapper import (APPLE, GPU, MANUAL, MANUAL_MARKER, PROFILE, ROOT, TRIAL,
                               VARIABLE, reviewed_copy)
from review_normal_video import FINDINGS, normalized_validation
from stage_daily import fingerprint
from stage_front_id import Trial
from stage_preview import run as check_preview
from update_camera_app import exchange
from update_front_scene import swap_executable
from usb_gpu_visibility import inventory
from verify_recovery import digest

COMPUTE = Trial("compute", MANUAL, "GP106 manual identity and memory qualification", "-1")
TREE = "0ed0ad04f2226eae0f0c674aa930cc195b94acd7db64fa6c7de5be50a0da0956"
PHYSICAL_TREE = "2edf65a8327588f461a57c48299a3c153d69664e623446d6f68fc470635ffa51"
PHYSICAL = COMPUTE.profile.with_name("compute-physical")
CAPACITY_TREE = "7d51edb6c152c84e8946ce08faf623237d8922034a9f513ab0aa7d27ec9db289"
CAPACITY = COMPUTE.profile.with_name("compute-capacity")
INVENTORY_TREE = "4a851429f3ccca5cab72edd64952009264e6d05d054902a62b61646baf9d93f6"
INVENTORY = COMPUTE.profile.with_name("compute-inventory")
KEY = "Kexts/"+MANUAL+".kext/Contents/MacOS/"+MANUAL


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


def validate(folder, files, *, tree=PHYSICAL_TREE):
    if (folder.is_symlink() or len(files)!=383 or tree not in (TREE,PHYSICAL_TREE,CAPACITY_TREE,INVENTORY_TREE) or
            fingerprint(files)!=tree or
            inventory(folder)!=files):
        raise ValueError("Not the reviewed manual-only profile")
    policy(plistlib.loads((folder/"config.plist").read_bytes()))


def selection(*, capacity=False, survey=False):
    if capacity and survey:
        raise ValueError("Select one driver pair")
    if survey:
        return INVENTORY, INVENTORY_TREE, PHYSICAL, PHYSICAL_TREE
    if capacity:
        return CAPACITY, CAPACITY_TREE, PHYSICAL, PHYSICAL_TREE
    return PHYSICAL, PHYSICAL_TREE, COMPUTE.profile, TREE


def prepare(archive, build, *, capacity=False, survey=False):
    target, tree, previous, prior = selection(capacity=capacity, survey=survey)
    with reviewed_copy(archive,build,manual=True,capacity=capacity,survey=survey) as (config,result):
        original = result["baseline"]
        findings = normalized_validation(original["output"], PROFILE/"config.plist")
        if (not result["no_additional_validation_errors"] or original["exit_code"]!=1 or
                sha256(findings.encode()).hexdigest()!=FINDINGS):
            raise ValueError("Different validator findings")
        files = inventory(config.parent)
        validate(config.parent,files,tree=tree)
        if capacity or survey:
            original_files=inventory(previous)
            validate(previous,original_files,tree=prior)
            require_adjacent(original_files,files)
        if not target.exists() and not target.is_symlink():
            with tempfile.TemporaryDirectory(dir=target.parent) as work:
                copy = Path(work)/"checked"
                shutil.copytree(config.parent,copy,symlinks=True,copy_function=shutil.copyfile)
                validate(copy,files,tree=tree)
                exchange(copy,target,exclusive=True)
    validate(target,files,tree=tree)
    print("Private 383-file compute profile verified; three original validator findings. No USB write.")


def require_adjacent(old,new):
    prior, after = fingerprint(old),fingerprint(new)
    if ({prior,after} not in ({TREE,PHYSICAL_TREE},{PHYSICAL_TREE,CAPACITY_TREE},{PHYSICAL_TREE,INVENTORY_TREE}) or
            old.keys()!=new.keys() or
            {k for k in old if old[k]!=new[k]}!={KEY}):
        raise ValueError("Only the reviewed qualification executable can change")
    return prior,after


def transition(folder, old, new, source, backup, guard, sync):
    prior,after=require_adjacent(old,new)
    guard()
    validate(folder,old,tree=prior)
    if digest(source)!=new[KEY] or digest(backup)!=old[KEY]:
        raise ValueError("Missing reviewed source or fallback")
    try:
        swap_executable(folder,source,old[KEY],new[KEY],guard,key=KEY)
        sync()
        guard()
        validate(folder,new,tree=after)
    except BaseException:
        guard()
        if digest(folder/KEY)==new[KEY]:
            swap_executable(folder,backup,new[KEY],old[KEY],guard,key=KEY)
            sync()
            guard()
            validate(folder,old,tree=prior)
        raise


def media(mode, *, capacity=False, survey=False):
    if mode not in ("check","upgrade","rollback"):
        raise ValueError("Unknown media operation")
    origin, current_tree, fallback, prior_tree = selection(capacity=capacity, survey=survey)
    files = inventory(origin)
    validate(origin,files,tree=current_tree)
    mounted = volumes()
    if not mounted:
        raise ValueError("Need distinct verified Kingston and installed recovery volumes")
    stick, installed = mounted
    device = disk(stick)
    storage = (stick.stat().st_dev, installed.stat().st_dev)
    check_preview("check")  # Also verifies native, lab and the original recovery chain.
    if volumes()!=mounted:
        raise ValueError("Recovery media changed")
    shortcut = stick/"compute.cfg"
    target = stick/"SB2/compute"
    def guard():
        if (volumes()!=mounted or (stick.stat().st_dev,installed.stat().st_dev)!=storage or
                shortcut.is_symlink() or shortcut.read_bytes()!=COMPUTE.shortcut or
                target.resolve(strict=True)!=target or target.stat().st_dev!=storage[0]):
            raise ValueError("Changed compute shortcut or media")
        check_mount(stick,device,False)
        verify_kit(stick/"SB2")
    guard()
    previous = inventory(fallback)
    validate(fallback,previous,tree=prior_tree)
    require_adjacent(previous,files)
    if mode=="check":
        original = digest(target/KEY)==previous[KEY]
        validate(target,previous if original else files,tree=prior_tree if original else current_tree)
    else:
        original = mode=="rollback"
        old,new = previous,files
        if original:
            old,new,origin,fallback = new,old,fallback,origin
        with tempfile.TemporaryDirectory(dir=PHYSICAL.parent) as scratch:
            copy = Path(scratch)/"original"
            shutil.copytree(fallback,copy,symlinks=True,copy_function=shutil.copyfile)
            transition(copy,old,new,origin/KEY,fallback/KEY,lambda: None,lambda: None)
            transition(copy,new,old,fallback/KEY,origin/KEY,lambda: None,lambda: None)
        if (not route_present() or b"AC Power" not in
                subprocess.check_output(["/usr/bin/pmset","-g","ps"],timeout=5)):
            raise ValueError("Independent network or AC unavailable")
        transition(target,old,new,origin/KEY,fallback/KEY,guard,
                   lambda: subprocess.run(["/bin/sync"],check=True,timeout=60))
    guard()
    label = {TREE:"old driver (do not activate)",PHYSICAL_TREE:"physical-v2",
             CAPACITY_TREE:"capacity-v1",INVENTORY_TREE:"inventory-v1"}
    print("Verified compute.cfg:", label[prior_tree if original else current_tree],
          "No default, boot variable, hardware or internal EFI change.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action",required=True)
    private = commands.add_parser("prepare",allow_abbrev=False)
    private.add_argument("archive",type=Path)
    private.add_argument("build",type=Path)
    media_commands = [commands.add_parser(action,allow_abbrev=False) for action in ("upgrade","rollback","check")]
    for sub in [private,*media_commands]:
        group=sub.add_mutually_exclusive_group()
        group.add_argument("--capacity",action="store_true",help="physical-v2 / capacity-v1 pair only")
        group.add_argument("--inventory",action="store_true",help="physical-v2 / inventory-v1 pair only")
    args = parser.parse_args()
    folder = COMPUTE.profile.parent
    if (os.getuid()==0 or folder.resolve(strict=True)!=ROOT/"private" or
            folder.stat().st_uid!=os.getuid() or folder.stat().st_mode & 0o077 or
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()!=b"24G720"):
        raise ValueError("Use the original private checkout on the 24G720 desktop")
    if args.action=="prepare":
        prepare(args.archive,args.build.absolute(),capacity=args.capacity,survey=args.inventory)
    else:
        media(args.action,capacity=args.capacity,survey=args.inventory)


if __name__=="__main__":
    try:
        main()
    except (KeyError, OSError, ValueError, BadZipFile, subprocess.SubprocessError,
            plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
