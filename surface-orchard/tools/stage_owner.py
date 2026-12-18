"""Verify the paired board reader and Marvell owner; publish only as an additive USB trial."""
import argparse
from pathlib import Path
import plistlib
import subprocess
import tempfile

import fusion_state as state
from fusion_state import require
import gp106_imports
import stage_lease_all as lease
import stage_pace as pace

OWNER = lease.Choice("owner",lease.base.MANUAL,"Board directory and station PCI owner","-1")
WIFI = "405ea163152d5676809606793c211c619fde88c273fa99b6e6dde6942091da1c"
TREE = "514723a5f8af4ba6e737218c6afd61e19d18725c87d3e4112668be69a893c79a"


def project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==pace.TREE and
            original.get(pace.GPU)==gp106_imports.PACE[1] and original.get(radio)==pace.link.WIFI,
            "Wrong Pace reference")
    files=original | {pace.GPU:gp106_imports.OWNER[1],radio:WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==TREE, "Unexpected Owner inventory")
    return files


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==TREE and
            lease.inventory(folder)==files, "Different Owner profile")


def validate(folder,files):
    ids=(state.OWNER_GPU_UUID,state.AUDIT_CAMERA_UUID,state.OWNER_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True,pace=True,owner=True)


def pair(builds,source):
    a,b=(source(p.absolute()) for p in builds)
    require(not a.samefile(b), "Require two independent driver builds")
    return a


def prepare(builds,files):
    inputs={pace.GPU:pair(builds[:2],lambda p:pace.source(p,mode="owner")),
            lease.base.WIFI_BIN:pair(builds[2:],lambda p:pace.link.source(p,files))}
    target=OWNER.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(inputs.get(name,pace.PACE.profile/name),path,pin)
        validate(dest,files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU GPU RADIO RADIO")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    require(OWNER.profile.parent==pace.PACE.profile.parent==lease.GO.profile.parent,
            "Unexpected private root")
    original=lease.inventory(pace.PACE.profile)
    pace.check(pace.PACE.profile,original)
    files=project(original)
    if args.action=="prepare":
        prepare(args.builds,files)
    else:
        validate(OWNER.profile,files)
    pace.check(pace.PACE.profile,original)
    if args.action in ("check","publish"):
        pace.checked_media(files,original,args.action=="publish",OWNER,check,pace.PACE,pace.check)
    else:
        print("Verified private Owner inputs. No driver load or boot change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
