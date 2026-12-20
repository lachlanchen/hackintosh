"""Add an opt-in board comparison profile without changing Link or the daily loader."""
import argparse
from pathlib import Path
import plistlib
import subprocess
import tempfile

import fusion_state as state
from fusion_state import require
import gp106_imports
import stage_audit as audit
import stage_lease_all as lease
import stage_link as link
import stage_work as work

PACE = lease.Choice("pace",lease.base.MANUAL,"Timed ROM comparison and retained station","-1")
GPU = lease.board.KEXT+"/Contents/MacOS/"+lease.base.MANUAL
TREE = "7df3092a651dd7a70cd7e4a8329a515bd820761cf7e8588ca8dfc2fbd29186f0"


def project(original):
    require(len(original)==391 and lease.base.fingerprint(original)==link.TREE and
            original.get(GPU)==gp106_imports.AUDIT[1], "Wrong Link reference")
    files=original | {GPU:gp106_imports.PACE[1]}
    require(files!=original and lease.base.fingerprint(files)==TREE, "Unreviewed Pace inventory")
    return files


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==TREE and
            lease.inventory(folder)==files, "Different Pace profile")


def validate(folder,files):
    ids=(state.PACE_GPU_UUID,state.AUDIT_CAMERA_UUID,state.HANDOFF_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True,pace=True)


def source(build,*,mode="pace"):
    require(mode in ("pace","owner","mirror","span","proof","step","bridge","dock","one"),"Unexpected timed GPU build")
    require(build.parent==lease.base.ROOT/"build" and build.is_dir() and
            build.resolve(strict=True)==build, "Expected a local GP106 build")
    helper=build/"request-qualification"
    require(lease.base.plain(helper) and lease.base.digest(helper)==audit.TOOLS[helper.name],
            "Changed request helper")
    bundle=build/Path(lease.board.KEXT).name
    gp106_imports.check_build(mode,bundle)
    return bundle/"Contents/MacOS"/lease.base.MANUAL


def prepare(builds,files):
    first,second=(source(p.absolute()) for p in builds)
    require(not first.samefile(second), "Require two independent GP106 builds")
    target=PACE.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(first if name==GPU else link.LINK.profile/name,path,pin)
        validate(dest,files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def media(files,original,publish=False):
    checked_media(files,original,publish,PACE,check,link.LINK,link.check)


def checked_media(files,original,publish,trial,verify,previous,verify_previous):
    mounted=lease.old.detected_paths()
    before=lease.base.mounted_identity(mounted)
    usb=mounted[0]

    def prior():
        lease.verify_inputs(*mounted)
        audit.default_entry(usb)
        lease.checked_entry(usb,previous,original,verify_previous)
        require(lease.base.mounted_identity(mounted)==before, "Different recovery drive")

    prior()
    if publish:
        require(work.check_jobs()==0, "Daily startup checks failed")
        audit.checked_helpers()
        lease.add_profile(*mounted,trial,files,verify)
        prior()
    lease.checked_entry(usb,trial,files,verify)
    require(lease.base.mounted_identity(mounted)==before, "Drive changed during readback")
    from stage_daily import direct_profiles
    if trial.slug in direct_profiles():
        print(f"Verified {trial.slug}.cfg: {len(files)} files. Direct entry, no hotkey.")
        return
    hotkey = "T" if trial.slug=="one" else "A"
    print(f"Verified {trial.slug}.cfg: {len(files)} files. Five-second default work.cfg; {hotkey} for manual checks.")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=2,type=Path,metavar="BUILD")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    audit.checked_helpers()
    require(PACE.profile.parent==link.LINK.profile.parent==lease.GO.profile.parent,
            "Unexpected private root")
    original=link.project(audit.manifest()[0])
    link.check(link.LINK.profile,original)
    files=project(original)
    if args.action=="prepare":
        prepare(args.builds,files)
    else:
        validate(PACE.profile,files)
    link.check(link.LINK.profile,original)
    if args.action in ("check","publish"):
        media(files,original,publish=args.action=="publish")
    else:
        print("Verified private Pace inputs. No driver load or boot change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
