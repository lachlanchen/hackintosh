"""Minimal local trial receipts. These are not inputs to any hardware gate."""
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import stat
import tempfile

from check_gpu import board_note, login_snapshot
from cuda_pascal import surface_endpoint, surface_ports
from fusion_state import (BOARD_UNAVAILABLE, LAYOUT_REFUSALS, no_legacy_service,
                          extension_review, trailer_report, profile_name, rejected_station, require, role_note)
from orchard_postboot import ROOT, gtx_generation, registry, run

FILE=ROOT/"private/last-fusion-result.json"
FIELDS=("board","layout_refusal","extension_kind","pmu_result","mapper_check")
PAIRED=("dock.cfg","one.cfg")
NOTES=("primary-device","primary-class","efi-list","efi-device","efi-class",
       "extension-device","extension-class","aux-device","aux-class",
       "conflicting-primary","conflicting-extension","extension-unverified")


def describe(data):
    from trial_fusion import boundary_note
    keys=set(FIELDS)|{"profile","role","boundary","utc"}
    if type(data) is dict and "footprint" in data:
        keys.add("footprint")
    if type(data) is dict and "initial_roles" in data:
        keys.add("initial_roles")
    require(type(data) is dict and set(data) in (keys, keys|{"layout"}, keys|{"extension_review"},
                                                       keys|{"extension_review","trailer"}),
            "Unexpected trial result")
    profile,role=data["profile"],data["role"]
    require(profile in ("span.cfg","proof.cfg","step.cfg","bridge.cfg",*PAIRED) and type(role) is int and 0<=role<=3,
            "Unknown trial result")
    require(type(data["utc"]) is str,"Missing result time")
    instant=datetime.strptime(data["utc"],"%Y-%m-%dT%H:%M:%SZ")
    board,why,kind,pmu,mapper=(data[k] for k in FIELDS)
    banks=()
    if kind==0x9c and profile in ("bridge.cfg","step.cfg",*PAIRED):
        banks=("extension-version-match",) if profile in ("bridge.cfg",*PAIRED) else ("extension-chain","extension-version-match")
    require(board in (*BOARD_UNAVAILABLE,"layout-checked-and-released","awaiting-inventory","not-applicable")
            and mapper in (None,"private","registered") and
            (mapper is None)==(board=="awaiting-inventory") and
            (why is not None)==(board=="unrecognized-and-released") and
            (why is None or why in LAYOUT_REFUSALS+NOTES+banks) and
            (pmu is not None)==(board=="layout-checked-and-released") and
            pmu in (None,"fits","reset","occupied","insufficient"),"Invalid board result")
    detail={"gpu":"released","board":board,"owner":True,"layout_refusal":why}
    if "layout" in data:
        layout=data["layout"]
        require(pmu and type(layout) in (tuple,list) and len(layout)==3 and
                type(layout[0]) is int and 0<layout[0]<0xffffffff and
                type(layout[1]) is int and 0<layout[1]<=8 and type(layout[2]) is bool,
                "Invalid released board summary")
        detail["layout"]=layout
    if kind is not None:
        require(profile in ("proof.cfg","step.cfg","bridge.cfg",*PAIRED) and why and type(kind) is int and 64<=kind<=255 and
                kind&3!=3 and kind&63!=0x15, "Invalid extension category")
        detail["extension_kind"]=kind
    require(why!="extension-unverified" or kind is not None,"Missing extension evidence")
    if "extension_review" in data:
        detail["bridge"]=profile in ("bridge.cfg",*PAIRED)
        detail["extension_review"]=extension_review(detail,data["extension_review"])
    if "trailer" in data:
        detail["dock"]=profile in PAIRED
        detail["trailer"]=data["trailer"]
        detail["trailer_status"]=trailer_report(detail,data["trailer"])
    specific=(profile=="one.cfg" and why=="extension-version-match" and data.get("extension_review")==0x1b90)
    require(("footprint" in data)==specific, "Missing or unexpected board footprint")
    if specific:
        from board_footprint import validate
        detail.update(one=True,dock=True)
        detail["footprint"]=validate(detail,data["footprint"])
    require(profile not in PAIRED or role!=2, "Paired station cannot publish a shared address")
    require(("initial_roles" in data)==(profile in PAIRED and role==1) and
            ("initial_roles" not in data or type(data["initial_roles"]) is int),
            "Missing or unexpected initial role history")
    lines=[f"Recorded {instant} UTC on {profile}. Historical only; not current device state."]
    if not mapper:
        lines.append("GTX: skipped for station-only checks.")
    else:
        lines.append(f"GTX: 12 host pages released ({mapper} mapper). No GPU execution.")
        if "layout" in detail:
            _,images,preos=detail["layout"]
            lines.append(board_note(detail))
            lines.append(f"Board images: {images}. PRE_OS present: {preos}. PMU: {pmu}.")
        else:
            lines.append(f"Board layout checked. PMU: {pmu}." if pmu else board_note(detail))
    lines.append(("Station result not recorded." if not role else
                  "Paired station startup rejected. No peer link confirmed." if role==3 else role_note(role,data.get("initial_roles"))))
    if data["boundary"] is not None:
        require(role==3 and profile in ("proof.cfg","step.cfg","bridge.cfg",*PAIRED),"Unexpected station boundary")
        lines.append(boundary_note(data["boundary"]))
    lines.append("This report cannot start or authorize a device. No CUDA or AirDrop verification.")
    return "\n".join(lines)


def location():
    folder=FILE.parent
    info=folder.stat()
    require(folder.resolve(strict=True)==folder and stat.S_ISDIR(info.st_mode) and
            os.getuid()==os.geteuid()==info.st_uid!=0 and not info.st_mode&0o077,
            "Need the private, user-owned trial directory")
    return folder


def save(row,role,boundary=None):
    data={k:row.get(k) for k in FIELDS}
    if "layout" in row:
        data["layout"]=row["layout"]
    if "extension_review" in row:
        data["extension_review"]=row["extension_review"]
    if "initial_roles" in row:
        data["initial_roles"]=row["initial_roles"]
    if "trailer" in row:
        data["trailer"]=row["trailer"]
    if "footprint" in row:
        data["footprint"]=row["footprint"]
    profile="one.cfg" if row.get("one") else "dock.cfg" if row.get("dock") else "bridge.cfg" if row.get("bridge") else "step.cfg" if row.get("step") else "proof.cfg" if row.get("proof") else "span.cfg"
    data.update(profile=profile,role=role,
                boundary=boundary,utc=datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"))
    text=describe(data)
    with tempfile.TemporaryDirectory(dir=location()) as tmp:
        candidate=Path(tmp)/"report"
        with candidate.open("x",encoding="ascii") as out:
            os.fchmod(out.fileno(),0o600)
            json.dump(data,out,sort_keys=True)
            out.flush()
            os.fsync(out.fileno())
        os.replace(candidate,FILE)
    return text


def record(row,role,boundary=None):
    # Receipt failure must not invalidate a confirmed release or allow a retry.
    if row.get("span") is not True:
        return
    try:
        save(row,role,boundary)
    except (OSError,KeyError,TypeError,ValueError):
        print("Result not saved. Do not repeat a hardware request to recreate it.")
    else:
        print("Local receipt saved. Read after reboot with ./orchard results.")


def stopped_snapshot(login):
    from trial_fusion import baseline, markers, present
    baseline(login)
    stop,pending=markers(login)
    require(present(stop) and not present(pending) and profile_name(login) in ("span.cfg","proof.cfg","step.cfg","bridge.cfg",*PAIRED),
            "Need a stopped station trial without a pending GTX operation")
    loaded=run("/usr/bin/kmutil","showloaded","--list-only").decode()
    roots=registry("-n","RP05")
    bdf,_=surface_endpoint(roots)
    ports=surface_ports(roots)
    row=rejected_station(loaded,ports,bdf,registry("-k","orchard,front-scene-trial",2),
                         registry("-k","orchard,fusion",2),legacy_absent=no_legacy_service(registry))
    require(row["generation"]==login["fusion_generation"] and gtx_generation(ports,bdf)==login["gtx_generation"]
            and row.get("bridge",False) is login.get("fusion_bridge",False)
            and row.get("dock",False) is login.get("fusion_dock",False)
            and row.get("one",False) is login.get("fusion_one",False)
            and row.get("step",False) is login.get("fusion_step",False)
            and row.get("proof",False) is login.get("fusion_proof",False),
            "Different driver lifetime or profile")
    return row


def capture_stopped(login):
    require(type(login) is dict,"Need the same stopped login")
    row=stopped_snapshot(login)
    require(row==stopped_snapshot(login) and login==login_snapshot(),"Trial changed before save")
    return save(row,3,row.get("boundary"))


def show(capture=False):
    location()
    if capture:
        print(capture_stopped(login_snapshot()))
        return 0
    if not os.path.lexists(FILE):
        print("No saved GPU and station result.")
        return 77
    require(stat.S_ISREG(FILE.lstat().st_mode),"Not a regular result file")
    with os.fdopen(os.open(FILE,os.O_RDONLY|os.O_NOFOLLOW|os.O_NONBLOCK),"rb") as source:
        info=os.fstat(source.fileno())
        require(stat.S_ISREG(info.st_mode) and info.st_uid==os.getuid() and info.st_nlink==1
                and not info.st_mode&0o077 and info.st_size<=2048,"Unsafe result file")
        data=json.loads(source.read(2049))
    print(describe(data))
    return 0
