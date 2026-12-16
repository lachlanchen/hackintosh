"""All-device USB trial. No internal mount, default change or automatic hardware test."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile

import stage_fusion as base
from fusion_state import STATION_KEYS, marks, require
from stage_daily import add_profile, fingerprint
from stage_front_id import CIO2, Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest

ALL = Trial("all",base.MANUAL,"Manual inventory, IR, station and signed RGB return","-1")
HELPER = base.HELPERS.with_name("station-video-1")/"request-color"
COLOR = "c2e56913766c2f1d73f2283248029952af3cfb9e278341abe8b8dc3a0b1ddb89"
TREE = "e68bacaaaaaebf98eecba170352685df6489f5b577fdd42f70fa1f2de7faf4cf"
CHANGES = {
    base.APP+"/Contents/Info.plist": "efaaa2c0f9f2a3e9fbf8b055b5d86b37bd6514a2361d1d378d1a22fef4eeb91e",
    base.APP+"/Contents/MacOS/OrchardFrontVideo": "c8dd25ef66fc06e8c5fa5c8dde07d9fb952ec45d9c077cfd00cc0236cba32e41",
}


def manifest():
    original, data = base.manifest()
    cfg = plistlib.loads(data)
    camera = cfg["DeviceProperties"]["Add"][CIO2]
    require(camera==marks(base.CAMERA_KEYS), "Unexpected camera markers")
    camera.update(marks(STATION_KEYS))
    data = plistlib.dumps(cfg,sort_keys=False)
    files = original | CHANGES | {"config.plist":sha256(data).hexdigest()}
    require(len(files)==388 and fingerprint(files)==TREE, "All-device profile changed")
    return files,data


def check(folder, files):
    require(folder.resolve(strict=True)==folder and fingerprint(files)==TREE and inventory(folder)==files,
            "All-device tree differs from the recorded files")


def color_helper():
    require(base.plain(HELPER) and os.access(HELPER,os.X_OK) and digest(HELPER)==COLOR,
            "Changed station video helper")
    return HELPER


def prepare(camera,helper,files,data):
    camera=camera/Path(base.APP).name
    helper=helper/"request-color"
    require(camera.resolve(strict=True)==camera and base.plain(helper) and digest(helper)==COLOR,
            "Unexpected input path or helper")
    require({base.APP+"/"+k:v for k,v in inventory(camera).items()}==
            {k:v for k,v in files.items() if k.startswith(base.APP+"/")}, "Wrong camera release")
    base.check(base.FUSION.profile,base.manifest()[0])
    with tempfile.TemporaryDirectory(dir=ALL.profile.parent) as tmp:
        target=Path(tmp)/"candidate"
        local=Path(tmp)/"manual"
        local.mkdir(mode=0o700)
        shutil.copyfile(helper,local/HELPER.name,follow_symlinks=False)
        (local/HELPER.name).chmod(0o700)
        require(digest(local/HELPER.name)==COLOR, "Changed helper copy")
        for name in files:
            dest=target/name
            dest.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with dest.open("xb") as f:
                    f.write(data)
            else:
                source=(camera/Path(name).relative_to(base.APP) if name.startswith(base.APP+"/")
                        else base.FUSION.profile/name)
                require(base.plain(source),"Changed private input")
                shutil.copyfile(source,dest,follow_symlinks=False)
        check(target,files)
        base.validation(target)
        base.libraries(target)
        check(target,files)
        if not HELPER.parent.exists():
            exchange(local,HELPER.parent,exclusive=True)
        color_helper()
        if not ALL.profile.exists():
            exchange(target,ALL.profile,exclusive=True)
    check(ALL.profile,files)
    print("Reviewed private all.cfg and station video helper. No USB access.")


def existing(usb):
    base.protected(usb)
    require(base.plain(usb/"fusion.cfg") and (usb/"fusion.cfg").read_bytes()==base.FUSION.shortcut,
            "Unexpected original Fusion shortcut")
    base.check(usb/"SB2"/base.FUSION.slug,base.manifest()[0])


def detected_paths():
    """Find only local Ubuntu mount candidates. Do not ask StorageKit to list disks."""
    found={}
    for path in Path("/Volumes").iterdir():
        if not re.fullmatch(r"(?:surface-installed-)?ubuntu(?: [0-9]+)?",path.name.casefold()):
            continue
        if path.is_symlink() or not path.is_mount():
            continue
        part=base.disk(path)
        internal=part.get("Internal")
        mount=Path(part.get("MountPoint") or "/")
        require(type(internal) is bool and internal not in found and
                str(mount).casefold()==str(path).casefold() and mount.stat().st_dev==path.stat().st_dev,
                "Ambiguous Ubuntu mounts. Use check --volumes USB INTERNAL for two separate devices.")
        found[internal]=mount
    require(len(found)==2, "Need two separate Ubuntu mounts. A shared name may hide one. "
            "check --usb-only PATH checks the Kingston profile only.")
    return found[False],found[True]


def profile_only(files,usb):
    before=base.volume_identity(usb,internal=False)
    shortcut=usb/"all.cfg"
    require(base.plain(shortcut) and shortcut.read_bytes()==ALL.shortcut,"Changed all.cfg shortcut")
    check(usb/"SB2"/ALL.slug,files)
    existing(usb)
    require(before==base.volume_identity(usb,internal=False),"USB changed during profile check")
    print("Partial: verified Kingston all.cfg, all 388 files and earlier profiles. "
          "Internal recovery NOT checked. Not a hardware preflight.")
    return 77


def media(files,publish,paths=None):
    require(not publish or paths is None, "Alternate mounts are read-only checks")
    if publish:
        paths=(Path("/Volumes/ubuntu"),Path("/Volumes/Surface-Installed-Ubuntu"))
    elif paths is None:
        paths=detected_paths()
    before=base.mounted_identity(paths)
    usb=paths[0]
    existing(usb)
    require(base.mounted_identity(paths)==before, "Recovery device changed")
    if publish:
        add_profile(*paths,ALL,files,check)
    require(base.mounted_identity(paths)==before, "Recovery device changed during verification")
    verify_inputs(*paths)
    shortcut=usb/"all.cfg"
    require(base.plain(shortcut) and shortcut.read_bytes()==ALL.shortcut,"Changed all.cfg shortcut")
    check(usb/"SB2"/ALL.slug,files)
    existing(usb)
    require(base.mounted_identity(paths)==before, "Recovery device changed after readback")
    print("Verified all.cfg, all 388 files and the previous profiles. No defaults changed.")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    modes=parser.add_subparsers(dest="action",required=True)
    local=modes.add_parser("prepare")
    local.add_argument("camera",type=Path)
    local.add_argument("helper",type=Path)
    modes.add_parser("publish")
    review=modes.add_parser("check",allow_abbrev=False)
    selection=review.add_mutually_exclusive_group()
    selection.add_argument("--volumes",nargs=2,type=Path,metavar=("USB","INTERNAL"))
    selection.add_argument("--usb-only",type=Path,metavar="PATH",
                           help="Profile readback only; returns 77 without checking the internal backup")
    args=parser.parse_args()
    parent=base.ROOT/"private"
    require(os.getuid()!=0 and parent.resolve(strict=True)==parent and parent.stat().st_uid==os.getuid()
            and not parent.stat().st_mode & 0o077 and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Require recorded Surface and original checkout")
    base.verify_stream_release(("11",))
    base.check_helpers()
    observer=Path.home()/"Library/LaunchAgents"/(base.LABEL+".plist")
    require(base.plain(observer) and plistlib.loads(observer.read_bytes())["ProgramArguments"][1:]==
            [str(base.ROOT/"tools/orchard_postboot.py"),"--on-login"] and
            not (parent/"open-viewer-next-boot").exists(),"Need the existing idle trial observer")
    files,data=manifest()
    if args.action=="prepare":
        prepare(args.camera.absolute(),args.helper.absolute(),files,data)
        return
    color_helper()
    check(ALL.profile,files)
    base.validation(ALL.profile)
    base.libraries(ALL.profile)
    if args.action=="check" and args.usb_only is not None:
        return profile_only(files,args.usb_only)
    media(files,args.action=="publish",getattr(args,"volumes",None))


if __name__=="__main__":
    try:
        raise SystemExit(main())
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
