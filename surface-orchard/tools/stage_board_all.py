"""Rehearse a board-capable all.cfg revision in the private checkout only."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from fusion_state import BOARD_KEYS, GPU_KEYS, marks, require
from gp106_imports import BOARD
from review_gpu_mapper import GPU
import stage_all as old
import stage_fusion as base
from stage_daily import fingerprint
from stage_front_id import Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory
from verify_recovery import digest

ALL = Trial("all",base.MANUAL,"Same all.cfg, conditional GP106 board readback","-2")
HELPERS = base.HELPERS.with_name("board-helpers-1")
TOOLS = {
    "request-board":"b53bea75a2f1409f8e0e6c27a004301306d3659e3080855966e9fd2692df0d84",
    "request-qualification":"215309261947abbd629b4421b23a5f36009e07050b9ba94c0c7b4e33f987eee7",
}
KEXT = "Kexts/"+base.MANUAL+".kext"
TREE = "0685a55c21ac57ef633290e991c6c365f2c20ea0fdc905759fa4fe6206d112e9"
CHANGES = {
    KEXT+"/Contents/Info.plist": BOARD[0],
    KEXT+"/Contents/MacOS/"+base.MANUAL: BOARD[1],
    base.APP+"/Contents/MacOS/OrchardFrontVideo": "15a46d2c99ff16ced7371cecc4e990b22bf7564be7041e304ef5099188768157",
    base.WIFI_BIN: "4c8d869c6931c7ad3db134642a97a3fb6eaa3cddc625bdf821e5b4658954532c",
}


def configuration(data):
    return extend_gpu(data,GPU_KEYS,BOARD_KEYS)


def extend_gpu(data,expected,added):
    return extend_endpoint(data,GPU,expected,added)


def extend_endpoint(data,device,expected,added):
    cfg=plistlib.loads(data)
    props=cfg["DeviceProperties"]
    extra=marks(added)
    require(props["Add"][device]==marks(expected) and
            not any(extra.keys() & entry.keys() for entry in props["Add"].values()) and
            not any(path.casefold()==device.casefold() for path in props["Delete"]),
            "Unexpected device markers")
    props["Add"][device].update(extra)
    return plistlib.dumps(cfg,sort_keys=False)


def manifest():
    prior,data=old.manifest()
    old.check(old.ALL.profile,prior)
    updated=configuration(data)
    files=prior | CHANGES | {"config.plist":sha256(updated).hexdigest()}
    require(ALL.shortcut==old.ALL.shortcut and len(files)==388 and fingerprint(files)==TREE and
            sum(prior.get(k)!=v for k,v in files.items())==5, "Different all.cfg revision")
    return files,updated


def check_helpers(folder=HELPERS):
    require(folder.resolve(strict=True)==folder and inventory(folder)==TOOLS and
            all(base.plain(folder/k) and os.access(folder/k,os.X_OK) for k in TOOLS),
            "Wrong board helpers")
    return folder


def check_build(folder):
    """Compare user-space builds without reading any private profile or device."""
    pins={k:base.TOOLS[k] for k in ("request-trial","request-clock")}
    pins.update({"request-color":old.COLOR,"request-board":TOOLS["request-board"]})
    require(all(base.plain(folder/name) and digest(folder/name)==expected for name,expected in pins.items()),
            "Changed original or board-aware helper binary")
    print("Matched both trial helpers, the station clock and the board handoff.")


def check(folder,files):
    require(folder.resolve(strict=True)==folder and fingerprint(files)==TREE and inventory(folder)==files,
            "Changed board candidate")
    base.validation(folder)
    base.libraries(folder,board=True)
    require(inventory(folder)==files, "Candidate changed during checks")


def checked_copy(source,target,expected):
    require(base.plain(source) and digest(source)==expected, "Unexpected build input")
    with source.open("rb") as src,target.open("xb") as dst:
        shutil.copyfileobj(src,dst)
    require(digest(target)==expected,"Copy mismatch")


def prepare(builds,files,data):
    gpu,camera,radio,helpers=(path.absolute() for path in builds)
    sources={
        KEXT:gpu/Path(KEXT).name, base.APP:camera/Path(base.APP).name,
        base.RADIO:radio/"build/xcode/Build/Products/Release"/Path(base.RADIO).name,
    }
    for prefix,path in sources.items():
        require(path.resolve(strict=True)==path and
                {prefix+"/"+k:v for k,v in inventory(path).items()}==
                {k:v for k,v in files.items() if k.startswith(prefix+"/")}, "Mismatched companion build")
    with tempfile.TemporaryDirectory(dir=ALL.profile.parent) as tmp:
        candidate,commands=Path(tmp)/"profile",Path(tmp)/"tools"
        commands.mkdir(mode=0o700)
        for name,pin in TOOLS.items():
            src=gpu if name=="request-qualification" else helpers
            checked_copy(src/name,commands/name,pin)
            (commands/name).chmod(0o700)
        check_helpers(commands)
        for name,expected in files.items():
            dest=candidate/name
            dest.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with dest.open("xb") as stream:
                    stream.write(data)
                continue
            src=old.ALL.profile/name
            for prefix,folder in sources.items():
                if name.startswith(prefix+"/"):
                    src=folder/Path(name).relative_to(prefix)
                    break
            checked_copy(src,dest,expected)
        check(candidate,files)
        if not HELPERS.exists():
            exchange(commands,HELPERS,exclusive=True)
        check_helpers()
        if not ALL.profile.exists():
            exchange(candidate,ALL.profile,exclusive=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    sub=parser.add_subparsers(dest="action",required=True)
    sub.add_parser("check")
    sub.add_parser("check-build").add_argument("folder",type=Path)
    build=sub.add_parser("prepare")
    for role in ("gpu","camera","radio","helpers"):
        build.add_argument(role,type=Path)
    args=parser.parse_args()
    if args.action=="check-build":
        check_build(args.folder.absolute())
        return
    parent=base.ROOT/"private"
    require(os.getuid()!=0 and parent.resolve(strict=True)==parent and parent.stat().st_uid==os.getuid()
            and not parent.stat().st_mode & 0o077 and ALL.profile.parent==HELPERS.parent==parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Require the private Surface checkout and pinned OS")
    base.verify_stream_release(("11",))
    base.check_helpers()
    old.color_helper()
    files,data=manifest()
    if args.action=="prepare":
        prepare((args.gpu,args.camera,args.radio,args.helpers),files,data)
    check_helpers()
    check(ALL.profile,files)
    require(manifest()==(files,data),"Source changed during rehearsal")
    print("Verified the private 388-file board revision and helpers. No USB, EFI or startup changes.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
