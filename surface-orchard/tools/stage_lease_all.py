"""Review or add one timed Kingston menu. Never replace a profile or write the internal EFI."""
import argparse
from contextlib import contextmanager
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import subprocess
import tempfile

from check_restart import check_picker
from check_startup import radio_job
from fusion_state import BOARD_KEYS, DRAIN_KEYS, GPU_KEYS, LEASE_KEYS, PATH_KEYS, PMU_KEYS, require
from fusion_state import PMU_GPU_UUID, PMU_CAMERA_UUID, PMU_WIFI_UUID
from gp106_imports import LEASE, PMU, check_build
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
NEXT = Choice("next",base.MANUAL,"Timed daily station or extended board survey","-1")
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

PMU_HELPERS = HELPERS.with_name("pmu-helpers-1")
PMU_TOOLS = {
    "request-qualification":"8d2251e1196ea044a9fca03654fd39a85a17a385beee2eecacb0d7d68d30fc86",
    "request-pmu":"6f2e12b83cdb30157d937c4953f7e20203e91864da9476ef20b95f31fadbce50",
}
PMU_CHANGES = paths.gpu_files(PMU) | {
    CAMERA_BIN:"34392d03f1533ab2d4ccac78029a3693b27d3eb3eb1de5fcdf8aa897c7468858",
    base.WIFI_BIN:"45ba05bda23afc4a656817fbea40acc768ef15ce837d42bd84e943070073fde0",
}
PMU_TREE = "7cc1c7d075d8a357cf002425a1b8d475783584e25fd359c6760447341ae18c0a"


def lease_helpers(folder=None, *, pmu=False):
    if folder is None:
        folder=PMU_HELPERS if pmu else HELPERS
    return verified_helpers(folder,PMU_TOOLS if pmu else TOOLS)


def verified_helpers(folder,tools):
    require(folder.resolve(strict=True)==folder and inventory(folder)==tools and
            all(base.plain(folder/k) and os.access(folder/k,os.X_OK) for k in tools),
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


def check_pmu(folder,files):
    require(folder.resolve(strict=True)==folder and base.fingerprint(files)==PMU_TREE and
            inventory(folder)==files,"Different extended board profile")


def validate(folder,files,*,pmu=False):
    verify=check_pmu if pmu else check
    uuids=(PMU_GPU_UUID,PMU_CAMERA_UUID,PMU_WIFI_UUID) if pmu else ()
    validate_bundle(folder,files,verify,uuids,pmu=pmu)


def validate_bundle(folder,files,verify,uuids,*,pmu,audit=False,pace=False,owner=False,mirror=False,span=False,proof=False,step=False,bridge=False,dock=False,one=False,
                    independent=False,policy=False,clock=False,home36=False,wireless=False,share=False,ready=False,
                    peer=False,late=False,visit=False,steady=False,relay=False):
    verify(folder,files)
    require(len(uuids)==(3 if pmu else 0) and (not audit or pmu), "Missing driver identities")
    require(not clock or policy,"Station timing requires the paired policy observer")
    require(not home36 or clock,"Primary 36 requires the clock build")
    require(not wireless or home36,"IEEE 802.11 medium requires the Home build")
    require(not share or wireless,"Early peer requires the wireless build")
    require(not ready or share,"Peer setup requires the early peer")
    require(not peer or ready,"Post-start inspection requires the setup profile")
    require(not late or (peer and policy), "Desktop-only startup requires the reviewed peer station")
    require(sum((visit,steady,relay))<=1 and (not (visit or steady or relay) or late),
            "Select one desktop-only peer station")
    if policy:
        from independent_devices import (CAPTURE_UUID, HOME_UUID, MAP_UUID, PASSIVE_UUID, PEER_UUID, POLICY_UUID,
                                         READY_UUID, RUN_UUID, SHARE_UUID, STEADY_UUID, VISIT_UUID, WIRELESS_UUID)
        from fusion_state import ONE_GPU_UUID
        station=SHARE_UUID if share else WIRELESS_UUID if wireless else HOME_UUID if home36 else MAP_UUID if clock else POLICY_UUID
        if ready:
            station=STEADY_UUID if steady else VISIT_UUID if visit else RUN_UUID if late else PEER_UUID if peer else READY_UUID
        gpu=CAPTURE_UUID if peer else ONE_GPU_UUID
        if relay:
            from independent_devices import POWER_UUID, RELAY_UUID
            gpu,station=POWER_UUID,RELAY_UUID
        require(independent and uuids==(gpu,PASSIVE_UUID,station),
                "Unrecognized policy profile")
    if pmu:
        for name,uuid in zip((board.KEXT+"/Contents/MacOS/"+base.MANUAL,CAMERA_BIN,base.WIFI_BIN),uuids):
            stamp=subprocess.check_output(["/usr/bin/xcrun","dwarfdump","--uuid",folder/name],
                                          text=True,timeout=20).splitlines()
            require(len(stamp)==1 and stamp[0].split()[:3]==["UUID:",uuid,"(x86_64)"],
                    "Driver UUID does not match login observer: "+name)
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/receipt.HID],
                   check=True,capture_output=True,timeout=30)
    base.validation(folder)
    base.libraries(folder,paths=True,roles=True,drain=True,lease=True,pmu=pmu,audit=audit,pace=pace,
                   owner=owner,mirror=mirror,span=span,proof=proof,step=step,bridge=bridge,dock=dock,one=one,
                   independent=independent,policy=policy,share=share,capture=peer and not relay,power_state=relay)
    verify(folder,files)


@contextmanager
def candidate(builds,files,data, *, prior, tools, mode):
    """Assemble under a temporary private root; no USB or publication here."""
    require((mode,prior) in (("lease",paths.GUARD.profile),("pmu",GO.profile),("audit",NEXT.profile)),
            "Unknown combined candidate")
    partner="request-"+mode
    require(set(tools)=={"request-qualification",partner} and
            sha256(data).hexdigest()==files.get("config.plist") and
            all(k and k!="." and k==str(Path(k)) and not Path(k).is_absolute() and
                ".." not in Path(k).parts for k in files),
            "Invalid candidate manifest")
    gpu,camera,radio,helpers=builds
    for source in builds:
        require(source.parent==base.ROOT/"build" and source.resolve(strict=True)==source and
                source.is_dir(), "Expected a local build directory")
    sources={
        board.KEXT:gpu/Path(board.KEXT).name,
        base.APP:camera/Path(base.APP).name,
        base.RADIO:radio/"build/xcode/Build/Products/Release"/Path(base.RADIO).name,
    }
    check_build(mode,sources[board.KEXT])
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
        for name,pin in tools.items():
            source=gpu if name=="request-qualification" else helpers
            board.checked_copy(source/name,commands/name,pin)
            (commands/name).chmod(0o700)
        require(inventory(commands)==tools, "Combined helper copy changed")
        for name,pin in files.items():
            target=dest/name
            target.parent.mkdir(parents=True,exist_ok=True)
            if name=="config.plist":
                with target.open("xb") as stream:
                    stream.write(data)
                continue
            src=prior/name
            for prefix,folder in sources.items():
                if name.startswith(prefix+"/"):
                    src=folder/Path(name).relative_to(prefix)
                    break
            board.checked_copy(src,target,pin)
        require(inventory(dest)==files, "Combined candidate copy changed")
        yield dest,commands


def prepare(builds,files,data,*,pmu=False):
    if pmu:
        prior,tools,mode,target,helpers=GO.profile,PMU_TOOLS,"pmu",NEXT.profile,PMU_HELPERS
    else:
        prior,tools,mode,target,helpers=paths.GUARD.profile,TOOLS,"lease",GO.profile,HELPERS
    verify=check_pmu if pmu else check
    with candidate(builds,files,data,prior=prior,tools=tools,mode=mode) as (dest,commands):
        lease_helpers(commands,pmu=pmu)
        validate(dest,files,pmu=pmu)
        if target.exists() or target.is_symlink():
            verify(target,files)
        if not helpers.exists() and not helpers.is_symlink():
            exchange(commands,helpers,exclusive=True)
        lease_helpers(pmu=pmu)
        if not target.exists():
            exchange(dest,target,exclusive=True)
        verify(target,files)


def pmu_manifest(files,data):
    require(base.fingerprint(files)==TREE and files["config.plist"]==sha256(data).hexdigest(),
            "Wrong retained mapper reference")
    keys=GPU_KEYS+BOARD_KEYS+PATH_KEYS+DRAIN_KEYS+LEASE_KEYS
    updated=board.extend_gpu(data,keys,PMU_KEYS)
    check_picker(plistlib.loads(updated))
    proposed=files | PMU_CHANGES | {"config.plist":sha256(updated).hexdigest()}
    require(len(proposed)==391 and
            {k for k,v in files.items() if proposed[k]!=v}==set(PMU_CHANGES)|{"config.plist"} and
            base.fingerprint(proposed)==PMU_TREE, "Unexpected read-only board candidate")
    return proposed,updated


def rehearse_pmu(builds,files,data):
    check(GO.profile,files)
    proposed,updated=pmu_manifest(files,data)
    with candidate(builds,proposed,updated,prior=GO.profile,tools=PMU_TOOLS,mode="pmu") as (root,tools):
        subprocess.run(["/usr/bin/codesign","--verify","--strict",root/receipt.HID],
                       check=True,capture_output=True,timeout=30)
        base.validation(root)
        base.libraries(root,paths=True,roles=True,drain=True,lease=True,pmu=True)
        require(inventory(root)==proposed and inventory(tools)==PMU_TOOLS,
                "Temporary candidate changed during review")
    check(GO.profile,files)
    print("Rehearsed 391 files and both PMU helpers. Temporary copy removed. No hardware request.")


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


def checked_entry(usb,trial,files,verify):
    shortcut=usb/(trial.slug+".cfg")
    require(base.plain(shortcut) and shortcut.read_bytes()==trial.shortcut,"Changed "+trial.slug+" menu")
    verify(usb/"SB2"/trial.slug,files)


def media(files,publish,*,extended=None):
    if publish:
        from check_defaults import check as daily_jobs
        require(daily_jobs()==0, "Daily startup checks failed. Nothing published.")
    mounted=(Path("/Volumes/ubuntu"),Path("/Volumes/Surface-Installed-Ubuntu")) if publish else old.detected_paths()
    before=base.mounted_identity(mounted)
    usb=mounted[0]
    existing(usb)
    if extended is not None:
        checked_entry(usb,GO,files,check)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed")
    if publish:
        if extended is None:
            add_profile(*mounted,GO,files,check)
        else:
            lease_helpers(pmu=True)
            add_profile(*mounted,NEXT,extended,check_pmu)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed during verification")
    verify_inputs(*mounted)
    checked_entry(usb,GO,files,check)
    if extended is not None:
        checked_entry(usb,NEXT,extended,check_pmu)
    existing(usb)
    require(base.mounted_identity(mounted)==before,"Recovery volume changed after readback")
    print("Verified go.cfg, its 391 test files, the 385 daily files and earlier entries. No default changed.")
    if extended is not None:
        print("Verified next.cfg and its 391 files. Only the manual A selection uses the PMU survey.")


def platform(*, hci_staging=False):
    require(receipt.cover.checked_workspace()==GO.profile.parent==HELPERS.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Require the original workspace on the recorded Surface")
    base.verify_stream_release(base.PASSIVE_RELEASES)
    base.check_helpers()
    receipt.clock_helper()
    observer=Path.home()/"Library/LaunchAgents"/(base.LABEL+".plist")
    from check_defaults import hci_staging_dispatch
    ready = hci_staging_dispatch() if hci_staging else radio_job()
    require(ready and base.plain(observer) and
            plistlib.loads(observer.read_bytes())["ProgramArguments"][1:]==
            [str(base.ROOT/"tools/orchard_postboot.py"),"--on-login"] and
            not (GO.profile.parent/"open-viewer-next-boot").exists(),
            "Need the existing daily station job and idle login observer")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    for name in ("prepare","rehearse-pmu","prepare-pmu"):
        build=commands.add_parser(name,allow_abbrev=False)
        build.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU CAMERA RADIO HELPERS")
    for name in ("review","publish","check","review-pmu","publish-pmu","check-pmu"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    platform()
    files,data=manifest()
    if args.action=="prepare":
        prepare([p.absolute() for p in args.builds],files,data)
    else:
        validate(GO.profile,files)
    lease_helpers()
    extended=None
    if args.action=="rehearse-pmu":
        rehearse_pmu([p.absolute() for p in args.builds],files,data)
    elif args.action.endswith("-pmu"):
        require(NEXT.profile.parent==PMU_HELPERS.parent==GO.profile.parent,"Changed private root")
        extended,updated=pmu_manifest(files,data)
        if args.action=="prepare-pmu":
            prepare([p.absolute() for p in args.builds],extended,updated,pmu=True)
        else:
            validate(NEXT.profile,extended,pmu=True)
        lease_helpers(pmu=True)
        check(GO.profile,files)
        require(pmu_manifest(files,data)==(extended,updated),"Extended reference changed")
    require(manifest()==(files,data),"Reference changed during review")
    if args.action in ("publish","check","publish-pmu","check-pmu"):
        media(files,args.action in ("publish","publish-pmu"),extended=extended)
    else:
        print("Verified private candidate and local helpers. No media or startup change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
