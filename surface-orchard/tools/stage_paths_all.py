"""Rehearse the GPU domain and optional radio role surveys in private copies of all.cfg."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from fusion_state import BOARD_KEYS, GPU_KEYS, PATH_KEYS, RADIO_KEYS, ROLE_KEYS, require
from gp106_imports import PATHS, check_build
import stage_board_all as board
import stage_fusion as base
import stage_receipt_all as receipt
from stage_front_id import Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory

ALL = Trial("all",base.MANUAL,"GPU domain and station receipt rehearsal","-4")
ROLES = Trial("all",base.MANUAL,"GPU domain and firmware role rehearsal","-5")
HELPERS = board.HELPERS.with_name("path-helpers-1")
TOOL = "70099f6d6b2cedaa35cf284db91056c5892091e319ba5d1fc9cf2691db2bf388"
TREE = "080fc1070a95e656c1ff1f010ac77494163982657b41e7bba915d9d57888eb16"
ROLE_TREE = "88128669e5a877f13924b0e4515476d8bc38220c585e525605ec13c028dabc6e"
RADIO = {
    base.WIFI_INFO:"f2bd080413936c2798f4c7751071829dc0b2157a78b94a0249c5ba426103ac45",
    base.WIFI_BIN:"3f515b5f6ff2b6d3329d5a5d5e5264b24c73a966868fec4683c423ffda93d196",
}
CHANGES = {
    board.KEXT+"/Contents/Info.plist":PATHS[0],
    board.KEXT+"/Contents/MacOS/"+base.MANUAL:PATHS[1],
}


def path_helper(folder=HELPERS):
    tool=folder/"request-qualification"
    require(folder.resolve(strict=True)==folder and inventory(folder)=={tool.name:TOOL} and
            base.plain(tool) and os.access(tool,os.X_OK), "Different engine helper")
    return tool


def assemble():
    original,config=receipt.manifest()
    prior=receipt.ALL.profile
    require(prior.resolve(strict=True)==prior and inventory(prior)==original and
            receipt.ALL.shortcut==ALL.shortcut, "Different private receipt reference")
    data=board.extend_gpu(config,GPU_KEYS+BOARD_KEYS,PATH_KEYS)
    files=original | CHANGES | {"config.plist":sha256(data).hexdigest()}
    require(len(files)==391 and {k for k,v in original.items() if files[k]!=v}==
            set(CHANGES)|{"config.plist"}, "Unexpected input, radio or camera change")
    return files,data


def manifest(*,roles=False):
    files,data=assemble()
    require(base.fingerprint(files)==TREE, "Unexpected all.cfg engine candidate")
    if roles:
        data=board.extend_endpoint(data,base.WLAN,RADIO_KEYS,ROLE_KEYS)
        candidate=files | RADIO | {"config.plist":sha256(data).hexdigest()}
        require(ROLES.shortcut==ALL.shortcut and len(candidate)==391 and
                {k for k,v in files.items() if candidate[k]!=v}==set(RADIO)|{"config.plist"} and
                base.fingerprint(candidate)==ROLE_TREE, "Unexpected all.cfg role candidate")
        return candidate,data
    return files,data


def check(folder,files,*,roles=False):
    require(folder.resolve(strict=True)==folder and base.fingerprint(files)==(ROLE_TREE if roles else TREE) and
            inventory(folder)==files, "Different private GPU candidate")
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/receipt.HID],
                   check=True,timeout=30,capture_output=True)
    base.validation(folder)
    base.libraries(folder,paths=True,roles=roles)
    require(inventory(folder)==files, "GPU candidate changed during review")


def prepare(gpu,files,data,*,radio=None):
    gpu=gpu.absolute()
    require(gpu.parent==base.ROOT/"build" and gpu.resolve(strict=True)==gpu,"Expected a local build")
    product=gpu/Path(board.KEXT).name
    check_build("paths",product)
    profile=ALL.profile
    if radio is not None:
        radio=radio.absolute()
        wifi=radio/"build/xcode/Build/Products/Release"/Path(base.RADIO).name
        require(radio.parent==base.ROOT/"build" and wifi.resolve(strict=True)==wifi and
                {base.RADIO+"/"+k:v for k,v in inventory(wifi).items()}==RADIO and
                base.plain(radio/"build/request-clock") and
                base.digest(radio/"build/request-clock")==receipt.TOOL,"Different role build or clock helper")
        profile=ROLES.profile
    with tempfile.TemporaryDirectory(dir=ALL.profile.parent) as work:
        dest,commands=Path(work)/"OC",Path(work)/"tools"
        commands.mkdir(mode=0o700)
        tool=commands/"request-qualification"
        board.checked_copy(gpu/tool.name,tool,TOOL)
        tool.chmod(0o700)
        path_helper(commands)
        for name,pin in files.items():
            target=dest/name
            target.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with target.open("xb") as stream:
                    stream.write(data)
            else:
                src=receipt.ALL.profile/name
                if name in CHANGES:
                    src=product/Path(name).relative_to(board.KEXT)
                elif radio is not None and name in RADIO:
                    src=wifi/Path(name).relative_to(base.RADIO)
                board.checked_copy(src,target,pin)
        check(dest,files,roles=radio is not None)
        if not HELPERS.exists():
            exchange(commands,HELPERS,exclusive=True)
        path_helper()
        if not profile.exists():
            exchange(dest,profile,exclusive=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    steps=parser.add_subparsers(dest="action",required=True)
    steps.add_parser("check",allow_abbrev=False).add_argument("--roles",action="store_true")
    build=steps.add_parser("prepare",allow_abbrev=False)
    build.add_argument("gpu",type=Path)
    build.add_argument("--roles",type=Path,metavar="RADIO_BUILD")
    args=parser.parse_args()
    roles=bool(args.roles)
    require(receipt.cover.checked_workspace()==ALL.profile.parent==ROLES.profile.parent==HELPERS.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Private workspace and exact macOS build required")
    base.verify_stream_release(("11",))
    base.check_helpers()
    board.check_helpers()
    board.old.color_helper()
    receipt.clock_helper()
    files,data=manifest(roles=roles)
    if args.action=="prepare":
        prepare(args.gpu,files,data,radio=args.roles)
    path_helper()
    check(ROLES.profile if roles else ALL.profile,files,roles=roles)
    require(manifest(roles=roles)==(files,data),"Private source changed during rehearsal")
    print("Verified 391 private files. No USB, EFI, startup, input or device change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
