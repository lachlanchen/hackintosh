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
SPAN = lease.Choice("span",lease.base.MANUAL,"Shared EFI image and physical station BARs","-1")
SPAN_WIFI = "e146f5f662f941e1721efb9351a8e42e54950590f9487a5dd014caed682aa492"
SPAN_TREE = "d6bbb9cb8eea9c362a5ba5192a1b203283a7b87f1ed2df3c9d7197567cba7645"
PROOF = lease.Choice("proof",lease.base.MANUAL,"Extension evidence and station startup review","-1")
PROOF_WIFI = "9c81e63b4ab46d3c959b78b0e6bdc6ad50e61685983878708f8647c9911074b3"
PROOF_TREE = "f9c0a27f320167efc2c7f6f9b3003d408cc1396c398dd1c2ae4b0106fba49cdd"
STEP = lease.Choice("step",lease.base.MANUAL,"Data bank chain and station reset defaults","-1")
STEP_WIFI = "d8b802b1beaec25c991efc69f25bae101f66ab2d04ce289f7dd25c30f287e245"
STEP_TREE = "60514e6c0036d634e361195213e8b454f1f23e2a97ecbac1d7ea5a3e160de87f"
BRIDGE = lease.Choice("bridge",lease.base.MANUAL,"Bank review and paired radio startup plan","-1")
BRIDGE_WIFI = "25b4f2782026b07fa294e49c256e6194b5737540ccbe51e38571936981a9aee0"
BRIDGE_TREE = "2422583b8808a193db84a764143d2c36737b1f20fef97bf92ed2cde879fdec48"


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


def span_project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==MIRROR_TREE and
            original.get(pace.GPU)==gp106_imports.MIRROR[1] and original.get(radio)==MIRROR_WIFI,
            "Wrong Mirror reference")
    files=original | {pace.GPU:gp106_imports.SPAN[1],radio:SPAN_WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==SPAN_TREE, "Unexpected Span inventory")
    return files


def check_span(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==SPAN_TREE and
            lease.inventory(folder)==files, "Different Span profile")


def proof_project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==SPAN_TREE and
            original.get(pace.GPU)==gp106_imports.SPAN[1] and original.get(radio)==SPAN_WIFI,
            "Wrong Span reference")
    files=original | {pace.GPU:gp106_imports.PROOF[1],radio:PROOF_WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==PROOF_TREE, "Unexpected Proof inventory")
    return files


def check_proof(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==PROOF_TREE and
            lease.inventory(folder)==files, "Different Proof profile")


def step_project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==PROOF_TREE and
            original.get(pace.GPU)==gp106_imports.PROOF[1] and original.get(radio)==PROOF_WIFI,
            "Wrong Proof reference")
    files=original | {pace.GPU:gp106_imports.STEP[1],radio:STEP_WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==STEP_TREE, "Unexpected Step inventory")
    return files


def check_step(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==STEP_TREE and
            lease.inventory(folder)==files, "Different Step profile")


def bridge_project(original):
    radio=lease.base.WIFI_BIN
    require(len(original)==391 and lease.base.fingerprint(original)==STEP_TREE and
            original.get(pace.GPU)==gp106_imports.STEP[1] and original.get(radio)==STEP_WIFI,
            "Wrong Step reference")
    files=original | {pace.GPU:gp106_imports.BRIDGE[1],radio:BRIDGE_WIFI}
    require({k for k,v in files.items() if original.get(k)!=v}=={pace.GPU,radio} and
            lease.base.fingerprint(files)==BRIDGE_TREE, "Unexpected Bridge inventory")
    return files


def check_bridge(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files)==BRIDGE_TREE and
            lease.inventory(folder)==files, "Different Bridge profile")


def validate(folder,files,*,mirror=False,span=False,proof=False,step=False,bridge=False):
    require(sum((bridge,step,proof,span,mirror))<=1, "Choose one paired profile")
    if bridge:
        ids=(state.BRIDGE_GPU_UUID,state.AUDIT_CAMERA_UUID,state.BRIDGE_WIFI_UUID)
        lease.validate_bundle(folder,files,check_bridge,ids,pmu=True,audit=True,pace=True,
                              owner=True,mirror=True,span=True,proof=True,step=True,bridge=True)
        return
    if step:
        ids=(state.STEP_GPU_UUID,state.AUDIT_CAMERA_UUID,state.STEP_WIFI_UUID)
        lease.validate_bundle(folder,files,check_step,ids,pmu=True,audit=True,pace=True,
                              owner=True,mirror=True,span=True,proof=True,step=True)
        return
    if proof:
        ids=(state.PROOF_GPU_UUID,state.AUDIT_CAMERA_UUID,state.PROOF_WIFI_UUID)
        lease.validate_bundle(folder,files,check_proof,ids,pmu=True,audit=True,pace=True,
                              owner=True,mirror=True,span=True,proof=True)
        return
    if span:
        ids=(state.SPAN_GPU_UUID,state.AUDIT_CAMERA_UUID,state.SPAN_WIFI_UUID)
        lease.validate_bundle(folder,files,check_span,ids,pmu=True,audit=True,pace=True,
                              owner=True,mirror=True,span=True)
        return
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


def pair_profiles(mirror,span,proof=False,step=False,bridge=False):
    require(sum((bridge,step,proof,span,mirror))<=1, "Choose one paired profile")
    if bridge:
        return BRIDGE,check_bridge,STEP,check_step,bridge_project
    if step:
        return STEP,check_step,PROOF,check_proof,step_project
    if proof:
        return PROOF,check_proof,SPAN,check_span,proof_project
    if span:
        return SPAN,check_span,MIRROR,check_mirror,span_project
    if mirror:
        return MIRROR,check_mirror,OWNER,check,mirror_project
    return OWNER,check,pace.PACE,pace.check,project


def prepare(builds,files,*,mirror=False,span=False,proof=False,step=False,bridge=False):
    trial,verify,prior,_,_=pair_profiles(mirror,span,proof,step,bridge)
    inputs={pace.GPU:pair(builds[:2],lambda p:pace.source(p,mode=trial.slug)),
            lease.base.WIFI_BIN:pair(builds[2:],lambda p:pace.link.source(p,files))}
    target=trial.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(inputs.get(name,prior.profile/name),path,pin)
        validate(dest,files,mirror=mirror,span=span,proof=proof,step=step,bridge=bridge)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        verify(target,files)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    modes=parser.add_mutually_exclusive_group()
    modes.add_argument("--bridge",action="store_true",help="review mixed data banks and paired radio startup")
    modes.add_argument("--step",action="store_true",help="test chained banks and paired station defaults")
    modes.add_argument("--proof",action="store_true",help="inspect extension metadata and radio startup")
    modes.add_argument("--span",action="store_true",help="use the physical BAR and shared EFI pair")
    modes.add_argument("--mirror",action="store_true",help="use the full-window and PCI selection pair")
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="GPU GPU RADIO RADIO")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    require(BRIDGE.profile.parent==STEP.profile.parent==PROOF.profile.parent==SPAN.profile.parent==MIRROR.profile.parent==OWNER.profile.parent==pace.PACE.profile.parent==lease.GO.profile.parent,
            "Unexpected private root")
    trial,verify,previous,prior,change=pair_profiles(args.mirror,args.span,args.proof,args.step,args.bridge)
    original=lease.inventory(previous.profile)
    prior(previous.profile,original)
    files=change(original)
    if args.action=="prepare":
        prepare(args.builds,files,mirror=args.mirror,span=args.span,proof=args.proof,step=args.step,bridge=args.bridge)
    else:
        validate(trial.profile,files,mirror=args.mirror,span=args.span,proof=args.proof,step=args.step,bridge=args.bridge)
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
