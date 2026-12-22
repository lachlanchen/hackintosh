"""Prepare an isolated combined driver trial. Never switch the boot default."""
import argparse
import copy
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from boot_imports import nm, resolve
from camera_runtime import PASSIVE_RELEASES, verify_stream_release
from front_frame_on_mount import volumes
from fusion_state import CAMERA_KEYS, RADIO_KEYS, marks, require
from gp106_imports import verify as verify_gpu
from orchard_postboot import LABEL, MANUAL, ROOT
from prepare_live_check import disk
from review_gpu_mapper import INVENTORY_HELPER, validate_review
from review_normal_video import FINDINGS, normalized_validation
from review_radio_mapper import SURVEY_TREE
from stage_compute import INVENTORY, INVENTORY_TREE, policy, validate
from stage_daily import add_profile, fingerprint
from stage_devices import APP, WLAN, WIFI_BIN, WIFI_INFO
from stage_front_id import CIO2, Trial
from stage_pair import PAIR, fallback
from stage_preview import PREVIEW, TREE as PREVIEW_TREE
from trial_devices import GUARD, IMAGE, IR_PATTERN, IR_STILL, PINS, TOOL
from update_camera_app import exchange
from update_front_scene import signature
from usb_gpu_visibility import inventory, verify_inputs
from verify_native_imports import verify as verify_radio
from verify_recovery import digest

FUSION = Trial("fusion", MANUAL, "Manual GP106, mapped RGB and IR, native station clock", "-1")
RADIO = "Kexts/MarvellW8897Kext.kext"
SERIAL = "Kexts/BigSurface.kext/Contents/PlugIns/VoodooSerial.kext/Contents/MacOS/VoodooSerial"
HELPERS = INVENTORY.with_name("fusion-helpers-3")
TOOLS = {
    "request-qualification": INVENTORY_HELPER,
    "request-clock": "c8c6fd3cccee105a9e239c7450bb9fa812df51a7dc1c220dea5c7f9363eaf412",
    "request-trial": "a7b4477f8cf06d21ad63473a3c1d14e8404c7b83587d1dc6b69d14ab55fee1d8",
}
EXTRA = {
    WIFI_BIN: "4531c3c82bf155968eca4207e1ba506e25d483b3748510e80bb91d4bd1b3267d",
    WIFI_INFO: "f1303156932223718578bcc8343244cb269ca249ef033f2427dd10cdb55093c5",
    APP+"/Contents/Info.plist": "d7ca9fbbab23588c7e3968258869d3b4548f90d6ed148ce4336d48811181a59f",
    APP+"/Contents/_CodeSignature/CodeResources": "6686de10a28a2fe11b36cbb86dcbacc827cfc4ea116b4dabf1845e5aee629e9b",
    APP+"/Contents/MacOS/OrchardFrontVideo": "4d7151af0f58f31c9eaa7e768dfb0eb7b566f9652ab71784ec37d31f9ee7d550",
}
TREE = "f1b9358733f9e5d3cd862bdc178f2060a8a0ca49260387604b20cadb33c23705"


def configuration(source):
    policy(source)
    cfg = copy.deepcopy(source)
    props = cfg["DeviceProperties"]
    entries = cfg["Kernel"]["Add"]
    for path, keys, bundle, detail in (
            (CIO2, CAMERA_KEYS, APP, "Mapped dual video and one guarded passive IR still"),
            (WLAN, RADIO_KEYS, RADIO, "Manual mapped station and clock, no automatic firmware")):
        require(not any(k.casefold()==path.casefold() for k in (*props["Add"],*props["Delete"]))
                and not any(marks(keys).keys() & p.keys() for p in props["Add"].values()),
                "Conflicting device or marker")
        props["Add"][path] = marks(keys)
        row = entries[-1].copy()
        row.update(BundlePath=Path(bundle).name, ExecutablePath="Contents/MacOS/"+Path(bundle).stem,
                   Comment=detail)
        entries.append(row)
    return plistlib.dumps(cfg, sort_keys=False)


def manifest():
    base = inventory(INVENTORY)
    validate(INVENTORY, base, tree=INVENTORY_TREE)
    cfg = configuration(plistlib.loads((INVENTORY/"config.plist").read_bytes()))
    files = base | EXTRA | {"config.plist":sha256(cfg).hexdigest()}
    require(len(files)==388 and fingerprint(files)==TREE, "Unreviewed combined profile")
    return files,cfg

def plain(path):
    return path.resolve(strict=True)==path and path.is_file()


def check_helpers():
    require(HELPERS.resolve(strict=True)==HELPERS and inventory(HELPERS)==TOOLS and
            all(plain(HELPERS/name) and os.access(HELPERS/name,os.X_OK) for name in TOOLS),
            "Combined helper set changed")
    for path in (GUARD, IR_PATTERN, IR_STILL, TOOL, IMAGE):
        require(plain(path) and digest(path)==PINS[path], "Existing camera or radio input changed")


def check(folder, files):
    require(folder.resolve(strict=True)==folder and len(files)==388 and fingerprint(files)==TREE and
            inventory(folder)==files, "Incorrect combined profile")


def libraries(folder, *, board=False, paths=False, roles=False,drain=False,lease=False,pmu=False,
              audit=False,pace=False,owner=False,mirror=False,span=False,proof=False,step=False,bridge=False,dock=False,one=False,
              independent=False, policy=False, share=False, capture=False, power_state=False):
    require(not roles or paths,"Role survey requires the combined engine build")
    require(not drain or roles,"Power window requires the role survey")
    require(not lease or drain,"Retained mapper requires the power-aware reader")
    require(not pmu or lease,"PMU companion requires the retained mapper")
    require(not audit or pmu,"Board audit requires the PMU reader")
    require(not pace or audit,"Timed board reads require the audit")
    require(not owner or pace,"Station owner requires the timed board")
    require(not mirror or owner,"Mirror requires the station owner checks")
    require(not bridge or step,"Bridge requires paired defaults")
    require(not dock or bridge,"Dock requires Bridge")
    require(not one or dock,"One requires Dock")
    require(not independent or one,"Independent station requires One")
    require(not policy or independent,"Manual policy read requires independent startup")
    require(not share or policy,"Early peer requires the reviewed policy profile")
    require(not capture or (share and independent and one),"Capture requires independent startup")
    require(not power_state or (share and independent and one and not capture),
            "Status requires independent startup without a ROM reader")
    require(not step or proof,"Step requires startup review")
    require(not proof or span,"Proof requires physical station BARs")
    require(not span or mirror,"Span requires full-window checks")
    signature(folder/APP)
    verify_gpu(folder/"Kexts"/(MANUAL+".kext"), survey=not (board or paths), board=board,
               paths=paths and not drain, drain=drain and not lease, lease=lease and not pmu,
               pmu=pmu and not audit,audit=audit and not pace,pace=pace and not owner,
               owner=owner and not mirror,mirror=mirror and not span,span=span and not proof,proof=proof and not step,
               step=step and not bridge,bridge=bridge and not dock,dock=dock and not one,
               one=one and not (capture or power_state),capture=capture,power_state=power_state)
    radio = verify_radio(folder/RADIO, mapped=True, clock=True, fusion=True, roles=roles, peer=one,
                         independent=independent)
    symbols = nm(folder/APP/"Contents/MacOS/OrchardFrontVideo","-uj")
    serial = {s for s in symbols if "Voodoo" in s}
    camera_count=383 if independent else 385 if dock else 386
    require(len(serial)==3 and serial<=nm(folder/SERIAL,"-gjU") and
            len(resolve(folder/APP,inherited=serial))==camera_count and
            radio==(1084 if share else 1081 if independent and not policy else 1082 if one else 940 if span else 941),
            "Unconfirmed driver imports")
    print(f"Checked GPU, mapped camera ({camera_count} Apple + 3 serial) and radio ({radio}) imports.")

def prepare(builds, files, data):
    gpu,cam,wifi,helper = builds
    sources = {APP:cam/Path(APP).name, RADIO:wifi/"build/xcode/Build/Products/Release"/Path(RADIO).name}
    commands = {"request-qualification":gpu/"request-qualification",
                "request-clock":helper/"request-clock", "request-trial":helper/"request-trial"}
    for name,path in commands.items():
        require(plain(path) and digest(path)==TOOLS[name], "Unexpected local helper")
    for name,source in sources.items():
        require(source.resolve(strict=True)==source and
                {name+"/"+k:v for k,v in inventory(source).items()}==
                {k:v for k,v in EXTRA.items() if k.startswith(name+"/")}, "Unexpected driver inputs")
    with tempfile.TemporaryDirectory(dir=INVENTORY.parent) as work:
        dest,local = Path(work)/"candidate",Path(work)/"manual"
        dest.mkdir()
        local.mkdir(mode=0o700)
        for key in files:
            if key=="config.plist":
                with (dest/key).open("xb") as handle:
                    handle.write(data)
            elif key not in EXTRA:
                (dest/key).parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(INVENTORY/key,dest/key,follow_symlinks=False)
        for name,source in sources.items():
            shutil.copytree(source,dest/name,symlinks=True,copy_function=shutil.copyfile)
        for name,source in commands.items():
            shutil.copyfile(source,local/name,follow_symlinks=False)
            require(plain(local/name), "Unexpected helper copy")
            (local/name).chmod(0o700)
        check(dest,files)
        libraries(dest)
        validation(dest)
        check(dest,files)
        require(inventory(local)==TOOLS, "Helper copy mismatch")
        if not HELPERS.exists():
            exchange(local,HELPERS,exclusive=True)
        check_helpers()
        if not FUSION.profile.exists():
            exchange(dest,FUSION.profile,exclusive=True)
    check(FUSION.profile,files)


def validation(dest):
    config = INVENTORY/"config.plist"
    result = validate_review(config,dest/"config.plist")
    original = result["baseline"]
    messages = normalized_validation(original["output"],config)
    require(result["no_additional_validation_errors"] and original["exit_code"]==1 and
            sha256(messages.encode()).hexdigest()==FINDINGS,"Changed OpenCore diagnostics")
    print("Unchanged inherited MOD diagnostics; both stock-schema projections passed.")

def protected(usb):
    fallback(usb)
    for profile, pin in ((PAIR,SURVEY_TREE),(PREVIEW,PREVIEW_TREE)):
        shortcut = usb/(profile.slug+".cfg")
        folder = usb/"SB2"/profile.slug
        require(plain(shortcut) and shortcut.read_bytes()==profile.shortcut and
                folder.resolve(strict=True)==folder and fingerprint(inventory(folder))==pin,
                "Separate paired or passive entry changed")


def volume_identity(path, *, internal):
    kind,bus = ("ufsd_ExtFS","PCI-Express") if internal else ("msdos","USB")
    require(path.parent==Path("/Volumes") and path.resolve(strict=True)==path and path.is_mount(),
            "Need a direct mounted volume")
    info = disk(path)
    node = info.get("DeviceNode")
    require(info.get("MountPoint")==str(path) and info.get("Internal") is internal and
            info.get("BusProtocol")==bus and info.get("FilesystemType")==kind and
            info.get("VolumeName","").casefold()=="ubuntu" and node and
            path.stat().st_dev==os.stat(node).st_rdev,
            "Volume name, bus or actual mount device disagrees")
    if internal:
        require(info.get("VolumeUUID") and os.statvfs(path).f_flag & os.ST_RDONLY,
                "Internal Ubuntu must already be mounted read-only")
    else:
        parent = disk(info["ParentWholeDisk"])
        require(parent.get("Removable") is True and parent.get("MediaName")=="DataTraveler 3.0",
                "Need the known removable Kingston")
    return path.stat().st_dev,info.get("VolumeUUID")


def mounted_identity(paths):
    """Read-only alternative when a global StorageKit listing stalls at login."""
    require(len(paths)==2, "Specify the Kingston and the read-only internal recovery volume")
    ids = (volume_identity(paths[0],internal=False),volume_identity(paths[1],internal=True))
    require(ids[0][0]!=ids[1][0], "Overlapping mount points")
    return ids


def readback(mode,files,paths=None):
    require(mode in ("check","publish") and (paths is None or mode=="check"),
            "Explicit mount points are read-only checks, never publication inputs")
    mounted = volumes() if paths is None else paths
    require(mounted, "Need separate Kingston and installed Ubuntu volumes")
    before = mounted_identity(mounted) if paths is not None else None

    def unchanged():
        if paths is None:
            return volumes()==mounted
        return mounted_identity(mounted)==before

    usb,installed = mounted
    verify_inputs(usb,installed)
    protected(usb)
    require(unchanged(), "Recovery media changed")
    if mode=="publish":
        add_profile(usb,installed,FUSION,files,check)
    shortcut = usb/"fusion.cfg"
    require(unchanged() and plain(shortcut) and shortcut.read_bytes()==FUSION.shortcut,
            "Combined shortcut or volume mismatch")
    check(usb/"SB2"/FUSION.slug,files)
    protected(usb)
    verify_inputs(usb,installed)
    require(unchanged(), "Mount changed during readback")
    print("Verified fusion.cfg, 388 files and original compute, pair, preview and recovery inputs.")


def run(mode, builds, paths=None):
    require(paths is None or (mode=="check" and not builds),
            "Use --volumes with check only")
    private = ROOT/"private"
    require(os.getuid()!=0 and private.resolve(strict=True)==private and private.stat().st_uid==os.getuid()
            and not private.stat().st_mode & 0o077 and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Require the private checkout on 24G720")
    files, data = manifest()
    verify_stream_release(PASSIVE_RELEASES)
    observer = Path.home()/"Library/LaunchAgents"/(LABEL+".plist")
    require(plain(observer) and plistlib.loads(observer.read_bytes())["ProgramArguments"][1:]==
            [str(ROOT/"tools/orchard_postboot.py"),"--on-login"] and
            not (private/"open-viewer-next-boot").exists(), "Need the idle read-only trial observer")
    if mode=="prepare":
        require(len(builds)==4,"Specify GPU, mapped video, fusion radio and transition helper builds")
        prepare(builds,files,data)
        print("Private fusion trial prepared and verified. No USB access.")
        return
    require(not builds and mode in ("review","publish","check"), "Unexpected operation")
    check_helpers()
    check(FUSION.profile,files)
    validation(FUSION.profile)
    libraries(FUSION.profile)
    if mode=="review":
        print("Private fusion profile verified. No USB access.")
        return
    readback(mode,files,paths)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("mode", choices=("prepare","review","publish","check"))
    parser.add_argument("--volumes",nargs=2,type=Path,metavar=("KINGSTON","INTERNAL"),
                        help="check only: two existing, separate mounts; internal must be read-only")
    parser.add_argument("builds", nargs="*", type=Path)
    args = parser.parse_args()
    try:
        run(args.mode,[p.absolute() for p in args.builds],args.volumes)
    except (ValueError, OSError, KeyError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        parser.exit(1,"Stopped: "+str(exc)+"\n")
