"""Prepare or verify the opt-in board audit, with work.cfg as the automatic path."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess

import fusion_state as state
from fusion_state import require
import gp106_imports
import stage_lease_all as lease
import stage_work as work

AUDIT = lease.Choice("audit",lease.base.MANUAL,"Station without GTX, or read-only GTX diagnostics","-1")
HELPERS = lease.HELPERS.with_name("audit-helpers-1")
TOOLS = {
    "request-qualification":"8094fbd02f40f9560b23acbe2c872d96297e585bb4170c8a9890b6e607a0a472",
    "request-audit":"7bc88e2c86a12a7510989a17b641730ca7c40ce0de8d3b32a6899de333ffec20",
}
CHANGES = lease.paths.gpu_files(gp106_imports.AUDIT) | {
    lease.CAMERA_BIN:"ceb0fd085d90bee4a3825337f98b43c8a6f53302c1fa3e9e88308c61a53f70d9",
    lease.base.WIFI_BIN:"f3667f025b9143e55b0cceac187194dcf4e0074af5934048dbbed1b9b1d86868",
}
TREE = "bdd93e55dadc9599314fb76727e89b00dd570619757d04188e0d1ff634d15de0"


def checked_helpers(folder=HELPERS):
    return lease.verified_helpers(folder,TOOLS)


def project(files,data):
    require(len(files)==391 and lease.base.fingerprint(files)==lease.PMU_TREE and
            files.get("config.plist")==sha256(data).hexdigest(), "Wrong board reference")
    keys=state.GPU_KEYS+state.BOARD_KEYS+state.PATH_KEYS+state.DRAIN_KEYS+state.LEASE_KEYS+state.PMU_KEYS
    updated=lease.board.extend_gpu(data,keys,state.AUDIT_KEYS)
    lease.check_picker(plistlib.loads(updated))
    proposed=files | CHANGES | {"config.plist":sha256(updated).hexdigest()}
    require(len(proposed)==391 and {k for k,v in files.items() if proposed[k]!=v}==
            set(CHANGES)|{"config.plist"} and lease.base.fingerprint(proposed)==TREE,
            "Unexpected change to the three audit drivers or their selection")
    return proposed,updated


def manifest():
    files,data=lease.pmu_manifest(*lease.manifest())
    lease.check_pmu(lease.NEXT.profile,files)
    return project(files,data)


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==TREE and
            lease.inventory(folder)==files, "Different audit profile")


def validate(folder,files):
    uuids=(state.AUDIT_GPU_UUID,state.AUDIT_CAMERA_UUID,state.AUDIT_WIFI_UUID)
    lease.validate_bundle(folder,files,check,uuids,pmu=True,audit=True)


def prepare(builds,files,data):
    target=AUDIT.profile
    with lease.candidate(builds,files,data,prior=lease.NEXT.profile,tools=TOOLS,mode="audit") as (dest,cmds):
        checked_helpers(cmds)
        validate(dest,files)
        if target.exists() or target.is_symlink():
            check(target,files)
        if not HELPERS.exists() and not HELPERS.is_symlink():
            lease.exchange(cmds,HELPERS,exclusive=True)
        checked_helpers()
        if not target.exists():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def default_entry(usb):
    files,_=work.manifest()
    lease.checked_entry(usb,work.WORK,files,work.verify)


def media(files,publish=False):
    mounted=lease.old.detected_paths()
    before=lease.base.mounted_identity(mounted)
    daily,_=work.manifest()
    work.media(daily)
    require(lease.base.mounted_identity(mounted)==before, "Different recovery drive")
    if publish:
        require(work.check_jobs()==0, "Daily startup checks failed")
        checked_helpers()
        lease.add_profile(*mounted,AUDIT,files,check)
        work.media(daily)
    require(lease.base.mounted_identity(mounted)==before, "Drive changed during checks")
    lease.checked_entry(mounted[0],AUDIT,files,check)
    require(lease.base.mounted_identity(mounted)==before, "Drive changed during readback")
    print("Verified audit.cfg: 391 test files. Timeout uses work.cfg; A requires manual checks.")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    build=commands.add_parser("prepare",allow_abbrev=False)
    build.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU CAMERA RADIO HELPERS")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    require(AUDIT.profile.parent==HELPERS.parent==lease.NEXT.profile.parent, "Unexpected private root")
    files,data=manifest()
    if args.action=="prepare":
        prepare([p.absolute() for p in args.builds],files,data)
    validate(AUDIT.profile,files)
    checked_helpers()
    require(manifest()==(files,data), "Board reference changed during verification")
    if args.action in ("check","publish"):
        media(files,publish=args.action=="publish")
    else:
        print("Verified private audit inputs. No publication, startup change or device request.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
