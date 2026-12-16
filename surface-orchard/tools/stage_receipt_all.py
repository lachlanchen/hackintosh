"""Rehearse the opt-in station receipt and typing changes. Private copies only."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from fusion_state import require
import review_typecover as cover
import stage_board_all as board
import stage_fusion as base
from stage_front_id import Trial
from update_camera_app import exchange
from usb_gpu_visibility import inventory
from verify_recovery import digest

ALL = Trial("all",base.MANUAL,"Board, station receipt and Type Cover rehearsal","-3")
HELPERS = board.HELPERS.with_name("receipt-helpers-1")
TOOL = "15db9ea611771f15c1421d44b166f82a6117962e307bdfc0295e9a40e76af834"
WIFI = "c99869eb40df7c763fe16fd3381738fe799ca9ef98d5077988c1fc4265bda0c7"
TREE = "a1226538d9dc3423eb0cebc7571aeff78a06be6f362b12b7452c55a7f8ba18f5"
HID = "Kexts/"+cover.BUNDLE
SIGNED = {
    cover.INFO:cover.METADATA,
    cover.EXE:"895da7e55ac3f27570f82b3cbfafa5fc67cc7c9e85d59460081577d736fea0f1",
    "Contents/_CodeSignature/CodeResources":"6686de10a28a2fe11b36cbb86dcbacc827cfc4ea116b4dabf1845e5aee629e9b",
}


def clock_helper(folder=HELPERS):
    tool=folder/"request-clock"
    require(folder.resolve(strict=True)==folder and inventory(folder)=={tool.name:TOOL} and
            base.plain(tool) and os.access(tool,os.X_OK), "Different receipt helper")
    return tool


def manifest():
    original,config=board.manifest()
    require(board.ALL.profile.resolve(strict=True)==board.ALL.profile and
            inventory(board.ALL.profile)==original and board.ALL.shortcut==ALL.shortcut,
            "Different private board reference")
    data=cover.variant(config)
    files=original | {base.WIFI_BIN:WIFI,"config.plist":sha256(data).hexdigest()}
    files.update({HID+"/"+k:v for k,v in SIGNED.items()})
    require(len(files)==391 and base.fingerprint(files)==TREE and
            {k for k,v in original.items() if files[k]!=v}=={base.WIFI_BIN,"config.plist"},
            "Unexpected input, radio or boot change")
    return files,data


def check(folder,files):
    require(folder.resolve(strict=True)==folder and base.fingerprint(files)==TREE and
            inventory(folder)==files, "Different private station candidate")
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/HID],
                   check=True,timeout=30,capture_output=True)
    base.validation(folder)
    base.libraries(folder,board=True)
    require(inventory(folder)==files,"Station candidate changed during review")


def prepare(radio,keyboard,files,data):
    radio=radio.absolute()
    product=radio/"build/xcode/Build/Products/Release"/Path(base.RADIO).name
    require(radio.parent==base.ROOT/"build" and product.resolve(strict=True)==product and
            {base.RADIO+"/"+k:v for k,v in inventory(product).items()}==
            {k:v for k,v in files.items() if k.startswith(base.RADIO+"/")} and
            digest(radio/"build/request-clock")==TOOL, "Different station build")
    daily=cover.checked_workspace()/cover.NAME
    cover.verify(daily)
    parent=Path("Kexts/BigSurface.kext")
    require(inventory(daily/"EFI/OC"/parent)==inventory(board.ALL.profile/parent),
            "The HID parent or dependencies differ from the daily reference")
    trial=cover.review_binary(keyboard.absolute(),daily)
    with tempfile.TemporaryDirectory(dir=ALL.profile.parent) as work:
        dest,commands=Path(work)/"OC",Path(work)/"tools"
        commands.mkdir(mode=0o700)
        tool=commands/"request-clock"
        board.checked_copy(radio/"build/request-clock",tool,TOOL)
        tool.chmod(0o700)
        clock_helper(commands)
        for name,pin in files.items():
            if name.startswith(HID+"/"):
                continue
            target=dest/name
            target.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with target.open("xb") as stream:
                    stream.write(data)
            else:
                src=product/Path(name).relative_to(base.RADIO) if name==base.WIFI_BIN else board.ALL.profile/name
                board.checked_copy(src,target,pin)
        require(cover.signed_copy(trial,dest/HID)==SIGNED,"Non-reproducible input plugin")
        check(dest,files)
        cover.verify(daily)
        if not HELPERS.exists():
            exchange(commands,HELPERS,exclusive=True)
        clock_helper()
        if not ALL.profile.exists():
            exchange(dest,ALL.profile,exclusive=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    steps=parser.add_subparsers(dest="action",required=True)
    steps.add_parser("check")
    build=steps.add_parser("prepare")
    build.add_argument("radio",type=Path)
    build.add_argument("keyboard",type=Path)
    args=parser.parse_args()
    private=cover.checked_workspace()
    require(private==ALL.profile.parent==HELPERS.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Private workspace and exact macOS build required")
    base.verify_stream_release(("11",))
    base.check_helpers()
    board.check_helpers()
    board.old.color_helper()
    files,data=manifest()
    if args.action=="prepare":
        prepare(args.radio,args.keyboard,files,data)
    clock_helper()
    check(ALL.profile,files)
    require(manifest()==(files,data),"Private source changed during rehearsal")
    print("Verified 391 private files. No USB, EFI, startup, input or radio change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
