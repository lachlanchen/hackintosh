"""Build and check one opt-in Surface profile without replacing any existing loader."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess
import tempfile

import fusion_state as state
from fusion_state import require
import gp106_imports
import stage_dock as dock
import stage_lease_all as lease
import stage_owner as owner
import stage_pace as pace
import surface_bluetooth as bt

ONE = lease.Choice("one",lease.base.MANUAL,"Automatic devices or attended GTX and radio checks","-3")
TREE = "1daf3049d34a3e4ffffad862d5a520077e1f7af788004e851c08d69d837b8912"
STATION_TREE = "ab9090bb32466d8a2e6151a7c09c5ccada1d2432227593664ed86428781a0b47"
STATION_BINARY = "96c6f11e2fb01d844d534b9dc1ea4c70777a3c556d4848625808817e36b6720c"
WIFI = {
    lease.base.WIFI_BIN: "a27ca4309db3ac649e54cb0b3e1748f01affc6735c4e632b918b1b21b9e84074",
    lease.base.WIFI_INFO: "35d4a0a1ad5a8228ed1f09adb5c65ef89442a5c51bfcce60c651acf043aa99f9",
}


def project(original,config):
    require(len(original)==391 and lease.base.fingerprint(original)==dock.TREE and
            original.get(pace.GPU)==gp106_imports.DOCK[1] and
            original.get("config.plist")==sha256(config).hexdigest() and bt.PLIST not in original,
            "Wrong Dock reference")
    cfg=plistlib.loads(bt.extend(config))
    station=cfg["DeviceProperties"]["Add"][lease.base.WLAN]
    require(station.get("orchard,station-roles")==b"\1" and "orchard,peer-home" not in station,
            "Expected a station-only Dock configuration")
    station["orchard,peer-home"]=b"\1"
    lease.check_picker(cfg)
    data=plistlib.dumps(cfg,sort_keys=False)
    changes={pace.GPU:gp106_imports.ONE[1], "config.plist":sha256(data).hexdigest(),
             bt.PLIST:sha256(bt.payload()).hexdigest()} | WIFI
    files=original | changes
    require({k for k,v in files.items() if original.get(k)!=v}==changes.keys() and
            len(files)==392 and lease.base.fingerprint(files)==TREE,"Unexpected One inventory")
    return files,data


def station_files(original):
    require(lease.base.fingerprint(original)==TREE and original.get(lease.base.WIFI_BIN)==WIFI[lease.base.WIFI_BIN],
            "Need the original One rollback profile")
    updated=original | {lease.base.WIFI_BIN:STATION_BINARY}
    require(lease.base.fingerprint(updated)==STATION_TREE,"Unexpected station revision")
    return updated


def check(folder,files):
    require(folder.resolve(strict=True)==folder and lease.base.fingerprint(files) in (TREE,STATION_TREE) and
            lease.inventory(folder)==files,"Different One profile")


def validate(folder,files):
    station=files.get(lease.base.WIFI_BIN)==STATION_BINARY
    ids=(state.ONE_GPU_UUID,state.DOCK_CAMERA_UUID,state.ONE_STATION_UUID if station else state.ONE_WIFI_UUID)
    lease.validate_bundle(folder,files,check,ids,pmu=True,audit=True,pace=True,owner=True,
                          mirror=True,span=True,proof=True,step=True,bridge=True,dock=True,one=True)


def check_installed(folder,original):
    # Called only after checked_media verifies both volumes and the One menu.
    revised=station_files(original)
    require(folder.resolve(strict=True)==folder,"Unexpected One folder")
    current=lease.inventory(folder)
    if current==original:
        return
    require(current==revised,"Different One profile")
    validate(folder,revised)
    print("One: private station address checks selected.")


def radio_pair(builds,*,station=False):
    pins=WIFI | {lease.base.WIFI_BIN:STATION_BINARY} if station else WIFI
    expected={str(Path(k).relative_to("Kexts")):v for k,v in pins.items()}
    for path in builds:
        require(path.parent==lease.base.ROOT/"build" and path.resolve(strict=True)==path and
                path.name.startswith("peer-device.") and lease.inventory(path)==expected,
                "Expected an independently verified local peer build")
    require(len(builds)==2 and all(not (builds[0]/k).samefile(builds[1]/k) for k in expected),
            "Need two independent peer builds")
    return {name:builds[0]/Path(name).relative_to("Kexts") for name in WIFI}


def prepare(builds,files,data):
    gpu=owner.pair(builds[:2],lambda p:pace.source(p,mode=ONE.slug))
    inputs={pace.GPU:gpu} | radio_pair([p.absolute() for p in builds[2:]])
    generated={"config.plist":data,bt.PLIST:bt.payload()}
    target=ONE.profile
    with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
        dest=Path(tmp)/"OC"
        for name,pin in files.items():
            path=dest/name
            path.parent.mkdir(parents=True,exist_ok=True)
            if name in generated:
                with path.open("xb") as out:
                    out.write(generated[name])
            else:
                lease.board.checked_copy(inputs.get(name,dock.DOCK.profile/name),path,pin)
        validate(dest,files)
        if not target.exists() and not target.is_symlink():
            lease.exchange(dest,target,exclusive=True)
        check(target,files)


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    cmd=commands.add_parser("prepare",allow_abbrev=False)
    cmd.add_argument("builds",nargs=4,type=Path,metavar="BUILD",help="Two GP106 builds then two peer builds")
    for name in ("review","publish","check"):
        commands.add_parser(name,allow_abbrev=False)
    args=parser.parse_args()
    lease.platform()
    pace.audit.checked_helpers()
    prior=dock.DOCK
    require(ONE.profile.parent==prior.profile.parent==lease.GO.profile.parent,"Unexpected private root")
    original=lease.inventory(prior.profile)
    dock.check(prior.profile,original)
    files,data=project(original,(prior.profile/"config.plist").read_bytes())
    if args.action=="prepare":
        prepare(args.builds,files,data)
    else:
        validate(ONE.profile,files)
    dock.check(prior.profile,original)
    if args.action in ("check","publish"):
        publish=args.action=="publish"
        pace.checked_media(files,original,publish,ONE,check if publish else check_installed,prior,dock.check)
    else:
        print("Verified private One inputs. No USB, EFI or live device change.")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
