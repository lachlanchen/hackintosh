"""Review and optionally add the paired Dock test; never replace a daily loader."""
import argparse
from pathlib import Path
import plistlib
import subprocess
import tempfile

import fusion_state as state
from fusion_state import require
import gp106_imports
import stage_lease_all as lease
import stage_owner as owner
import stage_pace as pace

DOCK = lease.Choice("dock",lease.base.MANUAL,"Board sizing, paired addresses and camera GPIO","-1")
CAMERA = "3b314b45a3788fb04810b88d9906457e424c18a0649bd432cc8a3ffef11648c0"
WIFI = "ddd75488a26781f729efee17236c686eee3626461af0252bb9f704bd0e10146b"
TREE = "e8d1346381edff40d24ffd0a3be18ef53b9d6f40b89c1f6e5d93ef075590feb4"


def project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==owner.BRIDGE_TREE and
            original.get(pace.GPU)==gp106_imports.BRIDGE[1] and original.get(radio)==owner.BRIDGE_WIFI,
            "Wrong Bridge reference")
    changes={pace.GPU:gp106_imports.DOCK[1],radio:WIFI,lease.CAMERA_BIN:CAMERA}
    files=original | changes
    require({k for k,v in files.items() if original.get(k)!=v}==changes.keys() and
            len(files)==391 and lease.base.fingerprint(files)==TREE, "Unexpected Dock inventory")
    return files


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==TREE and
            lease.inventory(folder)==files,"Different Dock profile")


def validate(folder,files):
    ids=(state.DOCK_GPU_UUID,state.DOCK_CAMERA_UUID,state.DOCK_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True,pace=True,owner=True,
                          mirror=True,span=True,proof=True,step=True,bridge=True,dock=True)


def camera(build,files):
    base=lease.base.APP
    bundle=build/Path(base).name
    require(build.parent==lease.base.ROOT/"build" and bundle.resolve(strict=True)==bundle and
            {base+"/"+k:v for k,v in lease.inventory(bundle).items()}==
            {k:v for k,v in files.items() if k.startswith(base+"/")}, "Different camera bundle")
    lease.base.signature(bundle)
    return bundle/Path(lease.CAMERA_BIN).relative_to(base)


def prepare(builds,files):
    inputs={pace.GPU:owner.pair(builds[:2],lambda p:pace.source(p,mode=DOCK.slug)),
            lease.base.WIFI_BIN:owner.pair(builds[2:4],lambda p:pace.link.source(p,files)),
            lease.CAMERA_BIN:owner.pair(builds[4:],lambda p:camera(p,files))}
    target=DOCK.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(inputs.get(name,owner.BRIDGE.profile/name),path,pin)
        validate(dest,files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=6,type=Path,metavar="BUILD",help="GPU GPU RADIO RADIO CAMERA CAMERA")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    prior=owner.BRIDGE
    require(DOCK.profile.parent==prior.profile.parent==lease.GO.profile.parent,"Unexpected private root")
    original=lease.inventory(prior.profile)
    owner.check_bridge(prior.profile,original)
    files=project(original)
    if args.action=="prepare":
        prepare(args.builds,files)
    else:
        validate(DOCK.profile,files)
    owner.check_bridge(prior.profile,original)
    if args.action in ("check","publish"):
        pace.checked_media(files,original,args.action=="publish",DOCK,check,prior,owner.check_bridge)
    else:
        print("Verified private Dock inputs. No driver load or boot change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
