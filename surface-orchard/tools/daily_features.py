"""Compare a proposed OpenCore folder with known daily inputs; no hardware requests."""
from hashlib import sha256
import plistlib
import stat

from check_defaults import NORMAL_TREE
from daily_base import NAME, verify
from review_normal_native import NAMES
from review_normal_video import private_folder
from stage_daily import check_daily_devices, direct_profiles, fingerprint
from stage_devices import WLAN
from stage_front_id import CIO2
from stage_lab import IGPU
from stage_native import NATIVE, NORMAL_START, START, TREE
from usb_gpu_visibility import inventory
from surface_bluetooth import BUNDLE as HOST_BT

INDEPENDENT="orchard,independent-station"


def snapshot(folder):
    config = folder/"config.plist"
    if (folder.resolve(strict=True)!=folder or not folder.is_dir() or config.is_symlink()
            or not config.is_file() or not 0<config.stat().st_size<=2**20):
        raise ValueError("Expected an OpenCore folder containing a regular config.plist")
    for path in folder.rglob("*"):
        mode=path.lstat().st_mode
        if not (stat.S_ISREG(mode) or stat.S_ISDIR(mode)):
            raise ValueError("Unexpected link or special file in the proposed profile")
    raw=config.read_bytes()
    data=plistlib.loads(raw)
    if not isinstance(data,dict):
        raise ValueError("Expected an OpenCore dictionary")
    files=inventory(folder)
    if files.get("config.plist")!=sha256(raw).hexdigest():
        raise ValueError("Configuration changed while reading")
    return data,files


def compare(reference,candidate,*,usb):
    """Name the affected inputs. Partial matches never certify a new profile."""
    expected,pins=reference
    cfg,files=candidate

    def same(*keys):
        # Python would otherwise compare a plist Boolean equal to an integer.
        a,b=expected,cfg
        for key in keys:
            if not isinstance(b,dict) or key not in b:
                return False
            a,b=a[key],b[key]
        return plistlib.dumps(a)==plistlib.dumps(b)

    def group(names):
        kernel=cfg.get("Kernel")
        rows=kernel.get("Add") if isinstance(kernel,dict) else None
        if not isinstance(rows,list) or not all(isinstance(r,dict) for r in rows):
            return False
        def selected(records):
            return [r for r in records if str(r.get("BundlePath","")).split("/")[0] in names]
        wanted=selected(expected["Kernel"]["Add"])
        if not wanted or plistlib.dumps(wanted)!=plistlib.dumps(selected(rows)):
            return False
        for name in names:
            prefix="Kexts/"+name+"/"
            def block(source):
                return {k:v for k,v in source.items() if k.startswith(prefix)}
            if not block(pins) or block(pins)!=block(files):
                return False
        return True

    station="MarvellW8897Kext.kext"
    camera="OrchardFrontVideo.kext"
    touch=("BigSurface.kext",)
    if any(k.startswith("Kexts/BigSurfaceHIDDriver.kext/") for k in pins.keys() | files.keys()):
        touch+=("BigSurfaceHIDDriver.kext",)
    if any(k.startswith("Kexts/OrchardStockHID.kext/") for k in pins.keys() | files.keys()):
        touch+=("OrchardStockHID.kext",)
    if not usb:
        station,camera=NAMES[station],NAMES[camera]
    direct=INDEPENDENT in expected["DeviceProperties"]["Add"][WLAN]
    bluetooth=("BlueToolFixup.kext","USBPorts.kext")
    if direct:
        bluetooth+=(HOST_BT,)
    checks={
        "Automatic Marvell station and combo firmware":
            same("DeviceProperties","Add",WLAN) and group((station,)),
        "Dual RGB camera":same("DeviceProperties","Add",CIO2) and group((camera,)),
        "Bluetooth and USB support files":group(bluetooth) and (not direct or same("NVRAM")),
        "Surface touch, input and serial dependencies":group(touch),
        "Independent adapter drivers":group(("RtWlanU.kext","RtWlanU1827.kext")),
        "GPU and memory mapping policy":same("ACPI") and same("NVRAM") and
            same("DeviceProperties","Add",IGPU) and
            same("Kernel","Quirks") and same("DeviceProperties","Delete") and
            (not direct or group(("OrchardGP106Qualification.kext",))),
        "Five-second picker and loader policy":same("Misc","Boot") and same("Misc","Security") and same("UEFI"),
        "Full recorded configuration and payload":files==pins,
    }
    return checks


def desktop_reference(candidate):
    """Select by the complete manifest, never by a volume label or .cfg name."""
    profiles=direct_profiles()
    names=tuple(profiles)
    if "host" not in names:
        raise ValueError("Missing reviewed HS06 baseline")
    pins=names[names.index("host"):]
    digest=fingerprint(candidate[1])
    matches=[name for name in pins if profiles[name][1]==digest]
    if len(matches)>1:
        raise ValueError("Ambiguous automatic desktop profile")
    # An unrecognized build gets a useful component diff, never a pass.
    name=matches[0] if matches else pins[-1]
    trial,pin,_=profiles[name]
    reference=snapshot(trial.profile)
    if (trial.slug!=name or fingerprint(reference[1])!=pin or
            reference[0]["DeviceProperties"]["Add"][WLAN].get(INDEPENDENT)!=b"\1"):
        raise ValueError("Unverified automatic desktop reference")
    check_daily_devices(name,reference[1])
    return reference,name+".cfg (automatic USB desktop, not an internal EFI)"


def audit(folder):
    candidate=snapshot(folder.absolute())
    cfg,_=candidate
    try:
        markers=cfg["DeviceProperties"]["Add"][WLAN]
        if not isinstance(markers,dict) or not isinstance(cfg["Kernel"],dict):
            raise TypeError
    except (KeyError,TypeError):
        print("No complete daily station configuration. Not an automatic Wi-Fi profile.")
        return 77
    if sum(key in markers for key in (START,NORMAL_START,INDEPENDENT))!=1:
        print("Missing or conflicting station markers. Do not boot this candidate.")
        return 77
    usb=NORMAL_START not in markers
    if INDEPENDENT in markers:
        reference,title=desktop_reference(candidate)
    else:
        if usb:
            root=NATIVE.profile
        else:
            daily=private_folder()/NAME
            verify(daily)
            root=daily/"EFI/OC"
        reference=snapshot(root)
        if fingerprint(reference[1])!=(TREE if usb else NORMAL_TREE):
            raise ValueError("Unverified daily reference")
        title="native.cfg (USB)" if usb else "ordinary internal macOS"
    if START in markers:
        from stage_work import HID, project
        if any(name.startswith(HID+"/") for name in candidate[1]):
            files,encoded=project((root/"config.plist").read_bytes(),reference[1])
            reference=plistlib.loads(encoded),files
            title="work.cfg (automatic station and typing guard)"
    elif not usb and any(name.startswith("Kexts/BigSurfaceHIDDriver.kext/") for name in candidate[1]):
        from normal_typing import candidate as guarded
        files,encoded=guarded((root/"config.plist").read_bytes(),reference[1])
        reference=plistlib.loads(encoded),files
        title="ordinary internal macOS with typing guard"
    print("Compared with:",title)
    checks=compare(reference,candidate,usb=usb)
    for label,ok in checks.items():
        print(("  MATCH: " if ok else "  CHECK: ")+label)
    if inventory(folder.absolute())!=candidate[1]:
        raise ValueError("Candidate changed during comparison")
    print("Files only. No boot selection, activation or proof of a live connection.")
    return 0 if all(checks.values()) else 77
