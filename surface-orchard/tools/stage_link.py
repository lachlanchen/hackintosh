"""Build a private Link profile or add it to the verified Kingston. Never replace a loader."""
import argparse
from pathlib import Path
import plistlib
import subprocess
import tempfile

import fusion_state as state
from fusion_state import require
import stage_audit as audit
import stage_lease_all as lease
import stage_work as work

LINK = lease.Choice("link",lease.base.MANUAL,"Manual retained station and board checks","-1")
WIFI = "cc663c0f29443312eff6b2435e3049475af141ba16646697c7b0c6f1808fded1"
TREE = "b5571355e8ea109f6514e85d19df3de2f4de9eab9624ba2127825c7e79330c00"


def project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==audit.TREE and
            original.get(radio)==audit.CHANGES[radio] and original[radio]!=WIFI, "Wrong audit reference")
    files=original | {radio:WIFI}
    require(lease.base.fingerprint(files)==TREE, "Unreviewed Link inventory")
    return files


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==TREE and
            lease.inventory(folder)==files, "Different Link profile")


def validate(folder,files):
    ids=(state.AUDIT_GPU_UUID,state.AUDIT_CAMERA_UUID,state.HANDOFF_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True)


def source(build,files):
    require(build.parent==lease.base.ROOT/"build" and build.is_dir() and
            build.resolve(strict=True)==build, "Expected a local radio build directory")
    clock=build/"build/request-clock"
    require(lease.base.plain(clock) and lease.base.digest(clock)==lease.receipt.TOOL,
            "Unexpected station clock helper")
    base=lease.base.RADIO
    folder=build/"build/xcode/Build/Products/Release"/Path(base).name
    require(folder.resolve(strict=True)==folder and
            {base+"/"+k:v for k,v in lease.inventory(folder).items()}==
            {k:v for k,v in files.items() if k.startswith(base+"/")}, "Different station bundle")
    return folder/Path(lease.base.WIFI_BIN).relative_to(base)


def prepare(builds,files):
    first,second=(source(p.absolute(),files) for p in builds)
    require(not first.samefile(second), "Require two independently built station executables")
    target=LINK.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            src=first if name==lease.base.WIFI_BIN else audit.AUDIT.profile/name
            lease.board.checked_copy(src,path,pin)
        validate(dest,files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def media(files,original,publish=False):
    mounted=lease.old.detected_paths()
    before=lease.base.mounted_identity(mounted)
    daily,_=work.manifest()
    def prior():
        work.media(daily)
        lease.checked_entry(mounted[0],audit.AUDIT,original,audit.check)
        require(lease.base.mounted_identity(mounted)==before, "Different recovery drive")
    prior()
    if publish:
        require(work.check_jobs()==0, "Daily startup checks failed")
        audit.checked_helpers()
        lease.add_profile(*mounted,LINK,files,check)
        prior()
    lease.checked_entry(mounted[0],LINK,files,check)
    require(lease.base.mounted_identity(mounted)==before, "Drive changed during readback")
    print("Verified link.cfg: 391 files. Five-second default work.cfg; A for manual testing only.")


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
    require(LINK.profile.parent==audit.AUDIT.profile.parent==lease.GO.profile.parent,
            "Unexpected private root")
    original,_=audit.manifest()
    audit.check(audit.AUDIT.profile,original)
    files=project(original)
    if args.action=="prepare":
        prepare(args.builds,files)
    validate(LINK.profile,files)
    audit.check(audit.AUDIT.profile,original)
    if args.action in ("check","publish"):
        media(files,original,publish=args.action=="publish")
    else:
        print("Verified private Link inputs. No device request or boot change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
