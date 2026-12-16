"""Rehearse the read-only domain report in the private all.cfg tree only."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from fusion_state import BOARD_KEYS, GPU_KEYS, PATH_KEYS, require
from gp106_imports import PATHS, check_build
import stage_board_all as board
import stage_fusion as base
import stage_receipt_all as receipt
from stage_front_id import Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory

ALL = Trial("all",base.MANUAL,"GPU domain and station receipt rehearsal","-4")
HELPERS = board.HELPERS.with_name("path-helpers-1")
TOOL = "70099f6d6b2cedaa35cf284db91056c5892091e319ba5d1fc9cf2691db2bf388"
TREE = "080fc1070a95e656c1ff1f010ac77494163982657b41e7bba915d9d57888eb16"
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


def manifest():
    files,data=assemble()
    require(base.fingerprint(files)==TREE, "Unexpected all.cfg engine candidate")
    return files,data


def check(folder,files):
    require(folder.resolve(strict=True)==folder and base.fingerprint(files)==TREE and
            inventory(folder)==files, "Different private GPU candidate")
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/receipt.HID],
                   check=True,timeout=30,capture_output=True)
    base.validation(folder)
    base.libraries(folder,paths=True)
    require(inventory(folder)==files, "GPU candidate changed during review")


def prepare(gpu,files,data):
    gpu=gpu.absolute()
    require(gpu.parent==base.ROOT/"build" and gpu.resolve(strict=True)==gpu,"Expected a local build")
    product=gpu/Path(board.KEXT).name
    check_build("paths",product)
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
                src=product/Path(name).relative_to(board.KEXT) if name in CHANGES else receipt.ALL.profile/name
                board.checked_copy(src,target,pin)
        check(dest,files)
        if not HELPERS.exists():
            exchange(commands,HELPERS,exclusive=True)
        path_helper()
        if not ALL.profile.exists():
            exchange(dest,ALL.profile,exclusive=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    steps=parser.add_subparsers(dest="action",required=True)
    steps.add_parser("check")
    steps.add_parser("prepare").add_argument("gpu",type=Path)
    args=parser.parse_args()
    require(receipt.cover.checked_workspace()==ALL.profile.parent==HELPERS.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Private workspace and exact macOS build required")
    base.verify_stream_release(("11",))
    base.check_helpers()
    board.check_helpers()
    board.old.color_helper()
    receipt.clock_helper()
    files,data=manifest()
    if args.action=="prepare":
        prepare(args.gpu,files,data)
    path_helper()
    check(ALL.profile,files)
    require(manifest()==(files,data),"Private source changed during rehearsal")
    print("Verified 391 private files. No USB, EFI, startup, input or device change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
