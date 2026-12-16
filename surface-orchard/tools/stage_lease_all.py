"""Review or add one timed Kingston menu. Never replace a profile or write the internal EFI."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from check_restart import check_picker
from check_startup import radio_job
from fusion_state import BOARD_KEYS, DRAIN_KEYS, GPU_KEYS, LEASE_KEYS, PATH_KEYS, require
from gp106_imports import LEASE, check_build
import stage_all as old
import stage_board_all as board
from stage_daily import add_profile
from stage_front_id import Choice
import stage_fusion as base
import stage_native as daily
import stage_paths_all as paths
import stage_receipt_all as receipt
from update_camera_app import exchange
from usb_gpu_visibility import inventory, verify_inputs

GO = Choice("go",base.MANUAL,"Timed daily station or direct mapper checks","-2")
HELPERS = paths.HELPERS.with_name("lease-helpers-2")
TOOLS = {
    "request-qualification":"35620710f1b5643142193dd1e3277752ff4043bdb84b8ed3f804072be81ca20c",
    "request-lease":"42f00fc7cc0b5da053fa56bad136002aa64a0eab4ae82ff6df99a74869f54984",
}
CAMERA_BIN = base.APP+"/Contents/MacOS/OrchardFrontVideo"
CHANGES = paths.gpu_files(LEASE) | {
    CAMERA_BIN:"4fdadd8a78ef1bf40ca127576dcdc81377814b4f50f22a42a090653bd0dcf951",
    base.WIFI_BIN:"cd94b3cc2634d5be43c1601a4295ea9d9b1f2ac7b671746fb7465b25c46156d1",
}
TREE = "2c36da1d2bc97cb75538297017fcd64f950beb7a2c2b88d3291ed75159bf5ffb"


def lease_helpers(folder=None):
    folder=HELPERS if folder is None else folder
    require(folder.resolve(strict=True)==folder and inventory(folder)==TOOLS and
            all(base.plain(folder/k) and os.access(folder/k,os.X_OK) for k in TOOLS),
            "Wrong direct mapper helpers")
    return folder


def manifest():
    original,data=paths.manifest(roles=True,drain=True)
    previous=paths.GUARD.profile
    require(previous.resolve(strict=True)==previous and inventory(previous)==original,
            "Different private power-aware reference")
    data=board.extend_gpu(data,GPU_KEYS+BOARD_KEYS+PATH_KEYS+DRAIN_KEYS,LEASE_KEYS)
    check_picker(plistlib.loads(data))
    files=original | CHANGES | {"config.plist":sha256(data).hexdigest()}
    require(len(files)==391 and {k for k,v in original.items() if files[k]!=v}==
            set(CHANGES)|{"config.plist"} and base.fingerprint(files)==TREE,
            "Unexpected combined driver or configuration change")
    return files,data


def check(folder,files):
    require(folder.resolve(strict=True)==folder and base.fingerprint(files)==TREE and
            inventory(folder)==files, "Different direct mapper profile")


def validate(folder,files):
    check(folder,files)
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/receipt.HID],
                   check=True,capture_output=True,timeout=30)
    base.validation(folder)
    base.libraries(folder,paths=True,roles=True,drain=True,lease=True)
    check(folder,files)


def prepare(builds,files,data):
    gpu,camera,radio,helpers=builds
    for source in builds:
        require(source.parent==base.ROOT/"build" and source.resolve(strict=True)==source and
                source.is_dir(), "Expected a local build directory")
    sources={
        board.KEXT:gpu/Path(board.KEXT).name,
        base.APP:camera/Path(base.APP).name,
        base.RADIO:radio/"build/xcode/Build/Products/Release"/Path(base.RADIO).name,
    }
    check_build("lease",sources[board.KEXT])
    board.check_build(helpers)
    clock=radio/"build/request-clock"
    require(base.plain(clock) and base.digest(clock)==receipt.TOOL,"Wrong station clock helper")
    for name,folder in sources.items():
        require(folder.resolve(strict=True)==folder and
                {name+"/"+k:v for k,v in inventory(folder).items()}==
                {k:v for k,v in files.items() if k.startswith(name+"/")}, "Wrong companion: "+name)
    with tempfile.TemporaryDirectory(dir=GO.profile.parent) as work:
        dest,commands=Path(work)/"OC",Path(work)/"tools"
        commands.mkdir(mode=0o700)
        for name,pin in TOOLS.items():
            source=gpu if name=="request-qualification" else helpers
            board.checked_copy(source/name,commands/name,pin)
            (commands/name).chmod(0o700)
        lease_helpers(commands)
        for name,pin in files.items():
            target=dest/name
            target.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with target.open("xb") as stream:
                    stream.write(data)
                continue
            src=paths.GUARD.profile/name
            for prefix,folder in sources.items():
                if name.startswith(prefix+"/"):
                    src=folder/Path(name).relative_to(prefix)
                    break
            board.checked_copy(src,target,pin)
        validate(dest,files)
        if not HELPERS.exists():
            exchange(commands,HELPERS,exclusive=True)
        lease_helpers()
        if not GO.profile.exists():
            exchange(dest,GO.profile,exclusive=True)
        check(GO.profile,files)


def existing(usb):
    old.existing(usb)
    for trial in (old.ALL,daily.NATIVE):
        shortcut=usb/(trial.slug+".cfg")
        require(base.plain(shortcut) and shortcut.read_bytes()==trial.shortcut,
                "Changed earlier shortcut: "+trial.slug)
    old.check(usb/"SB2"/old.ALL.slug,old.manifest()[0])
    native=usb/"SB2"/daily.NATIVE.slug
    data,files=daily.expected()
    check_picker(plistlib.loads(data))
    require(native.resolve(strict=True)==native and base.fingerprint(files)==daily.TREE,
            "Unexpected default target")
    daily.check(native,files)


def media(files,publish):
    if publish:
        from check_defaults import check as daily_jobs
        require(daily_jobs()==0, "Daily startup checks failed. Nothing published.")
    mounted=(Path("/Volumes/ubuntu"),Path("/Volumes/Surface-Installed-Ubuntu")) if publish else old.detected_paths()
    before=base.mounted_identity(mounted)
    usb=mounted[0]
    existing(usb)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed")
    if publish:
        add_profile(*mounted,GO,files,check)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed during verification")
    verify_inputs(*mounted)
    shortcut=usb/(GO.slug+".cfg")
    require(base.plain(shortcut) and shortcut.read_bytes()==GO.shortcut,"Changed timed menu")
    check(usb/"SB2"/GO.slug,files)
    existing(usb)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed after readback")
    print("Verified go.cfg, its 391 test files, the 385 daily files and earlier entries. No default changed.")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    build=commands.add_parser("prepare",allow_abbrev=False)
    build.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU CAMERA RADIO HELPERS")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    require(receipt.cover.checked_workspace()==GO.profile.parent==HELPERS.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Require the original workspace on the recorded Surface")
    base.verify_stream_release(("11",))
    base.check_helpers()
    receipt.clock_helper()
    observer=Path.home()/"Library/LaunchAgents"/(base.LABEL+".plist")
    require(radio_job() and base.plain(observer) and
            plistlib.loads(observer.read_bytes())["ProgramArguments"][1:]==
            [str(base.ROOT/"tools/orchard_postboot.py"),"--on-login"] and
            not (GO.profile.parent/"open-viewer-next-boot").exists(),
            "Need the existing daily station job and idle login observer")
    files,data=manifest()
    if args.action=="prepare":
        prepare([p.absolute() for p in args.builds],files,data)
    else:
        validate(GO.profile,files)
    lease_helpers()
    require(manifest()==(files,data),"Reference changed during review")
    if args.action in ("publish","check"):
        media(files,args.action=="publish")
    else:
        print("Verified private candidate and local helpers. No media or startup change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
