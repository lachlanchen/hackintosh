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
MIRROR = lease.Choice("mirror",lease.base.MANUAL,"Full ROM comparison and live station selection","-1")
MIRROR_WIFI = "1788e3e78401f9e221a553f679599fb9f6c3fd274fa704bf5f498f8501c07c38"
MIRROR_TREE = "5e7eee32ec08ad1240e30181d82703ca11d7542509cc635ef3f00477fc349896"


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


def mirror_project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==TREE and
            original.get(pace.GPU)==gp106_imports.OWNER[1] and original.get(radio)==WIFI,
            "Wrong Owner reference")
    files=original | {pace.GPU:gp106_imports.MIRROR[1],radio:MIRROR_WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==MIRROR_TREE, "Unexpected Mirror inventory")
    return files


def check_mirror(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==MIRROR_TREE and
            lease.inventory(folder)==files, "Different Mirror profile")


def validate(folder,files,*,mirror=False):
    if mirror:
        ids=(state.MIRROR_GPU_UUID,state.AUDIT_CAMERA_UUID,state.MIRROR_WIFI_UUID)
        lease.validate_bundle(folder,files,check_mirror,ids,pmu=True,audit=True,pace=True,owner=True,mirror=True)
        return
    ids=(state.OWNER_GPU_UUID,state.AUDIT_CAMERA_UUID,state.OWNER_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True,pace=True,owner=True)


def pair(builds,source):
    a,b=(source(p.absolute()) for p in builds)
    require(not a.samefile(b), "Require two independent driver builds")
    return a


def prepare(builds,files,*,mirror=False):
    trial,prior,verify=(MIRROR,OWNER,check_mirror) if mirror else (OWNER,pace.PACE,check)
    inputs={pace.GPU:pair(builds[:2],lambda p:pace.source(p,mode=trial.slug)),
            lease.base.WIFI_BIN:pair(builds[2:],lambda p:pace.link.source(p,files))}
    target=trial.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(inputs.get(name,prior.profile/name),path,pin)
        validate(dest,files,mirror=mirror)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        verify(target,files)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    parser.add_argument("--mirror",action="store_true",help="use the full-window and PCI selection pair")
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU GPU RADIO RADIO")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    require(MIRROR.profile.parent==OWNER.profile.parent==pace.PACE.profile.parent==lease.GO.profile.parent,
            "Unexpected private root")
    if args.mirror:
        trial,verify,previous,prior,change=MIRROR,check_mirror,OWNER,check,mirror_project
    else:
        trial,verify,previous,prior,change=OWNER,check,pace.PACE,pace.check,project
    original=lease.inventory(previous.profile)
    prior(previous.profile,original)
    files=change(original)
    if args.action=="prepare":
        prepare(args.builds,files,mirror=args.mirror)
    else:
        validate(trial.profile,files,mirror=args.mirror)
    prior(previous.profile,original)
    if args.action in ("check","publish"):
        pace.checked_media(files,original,args.action=="publish",trial,verify,previous,prior)
    else:
        print(f"Verified private {trial.slug} inputs. No driver load or boot change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
