"""Build/check the optional devices.cfg payload. Never overwrite a profile or default."""
import argparse
import copy
import hashlib
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from check_restart import check_picker, route_present, verify_media
from normal_camera_warmup import DUAL_RELEASES, verify_stream_release
from orchard_postboot import ROOT, report
from stage_calibration import compare, require_calibration
from stage_front_id import DUAL, DUAL_SHA, SCENE, Trial, publish_verified
from stage_test_efi import validate_pair
from update_front_scene import KEY, signature
from usb_gpu_visibility import inventory, verify_inputs
from verify_recovery import digest
from verify_native_imports import verify as verify_imports

DEVICES = Trial("devices", DUAL.driver, "Surface RGB video and manual infrared ID")
WLAN = "PciRoot(0x0)/Pci(0x1C,0x0)/Pci(0x0,0x0)"
RADIO = "Kexts/MarvellW8897Kext.kext/Contents/"
APP = "Kexts/OrchardFrontVideo.kext"
WIFI_INFO = RADIO+"Info.plist"
WIFI_BIN = RADIO+"MacOS/MarvellW8897Kext"
BASE_PINS = {
    KEY: DUAL_SHA,
    "config.plist":"a2f2a77999cfc07196b9d75dfdd6d27ddfd6a28fea03d6f0cbedc52b5e15592e",
    WIFI_BIN:"6b05550ea5250fec86ffb91be5968fb297426c3dcf2c7077b4628dc2d18db6d3",
    WIFI_INFO:"18d85effe00a27e1291664e8d5881f72a673cff1dd6a70db31105fc7c2f7a2e4",
}
REPLACE = {
    KEY:"0a52649363b23d437ff2908b719855ce64dab991c1e87b61ec854c8b1dd9df1c",
    WIFI_BIN:"6940f1f9df294dc7df6bd0fdc331326a132bc694c6d4c1dc5ffe95908a9236cf",
    WIFI_INFO:"460d7ca899e3254422852b3ff770bb1457949492a80b66eed9637f0f89d94765",
}


def settings(original):
    check_picker(original)
    cfg=copy.deepcopy(original)
    props=cfg["DeviceProperties"]["Add"]
    entries=cfg["Kernel"]["Add"]
    radio,camera=entries[-2:]
    if (any(k.casefold()==WLAN.casefold() or "orchard,native-wifi-ready" in v for k,v in props.items())
            or radio["BundlePath"]!="MarvellW8897Kext.kext" or camera["BundlePath"]!="OrchardFrontVideo.kext"
            or any(e["Arch"]!="x86_64" or e["MinKernel"]!="24.6.0" or e["MaxKernel"]!="24.6.0"
                   or e["Enabled"] is not True for e in (radio,camera))
            or cfg["Misc"]["Boot"]["LauncherOption"]!="Disabled"
            or cfg["Misc"]["Security"]["AllowSetDefault"] is not False
            or not any(e["Path"]=="SSDT-RMDGPU.aml" and e["Enabled"] is True for e in cfg["ACPI"]["Add"])):
        raise ValueError("Unexpected wireless, display, driver or boot configuration")
    props[WLAN]={"orchard,native-wifi-trial":b"\x01"}
    radio["Comment"]="Marvell Wi-Fi 24G720: manual class check, attach and firmware"
    camera["Comment"]=DEVICES.comment
    return plistlib.dumps(cfg,sort_keys=False)


def expected(base,encoded):
    if len(base)!=385 or any(base.get(k)!=v for k,v in BASE_PINS.items()):
        raise ValueError("Expected the already qualified video profile")
    return {**base,**REPLACE,"config.plist":hashlib.sha256(encoded).hexdigest()}


def validate(folder,files):
    if inventory(folder)!=files:
        raise ValueError("Payload differs outside the four approved files")
    signature(folder/APP)
    check=validate_pair(ROOT/"build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate",
                        DUAL.profile/"config.plist",folder/"config.plist")
    if not check["no_additional_validation_errors"]:
        raise ValueError("New OpenCore validation findings")


def stage(camera,wifi):
    base=inventory(DUAL.profile)
    compare(inventory(SCENE.profile),base,DUAL)
    encoded=settings(plistlib.loads((DUAL.profile/"config.plist").read_bytes()))
    files=expected(base,encoded)
    paths={KEY:camera/"Contents/MacOS/OrchardFrontVideo", WIFI_BIN:wifi/"Contents/MacOS/MarvellW8897Kext",
           WIFI_INFO:wifi/"Contents/Info.plist"}
    for key,source in paths.items():
        if source.is_symlink() or digest(source)!=REPLACE[key]:
            raise ValueError("Unrecognized build: "+key)
    signature(camera)
    if not DEVICES.profile.exists():
        count=verify_imports(wifi)
        print("Matched Wi-Fi imports:",count,flush=True)
        with tempfile.TemporaryDirectory(dir=DEVICES.profile.parent) as tmp:
            candidate=Path(tmp)/"devices"
            shutil.copytree(DUAL.profile,candidate,copy_function=shutil.copyfile)
            for key,source in paths.items():
                shutil.copyfile(source,candidate/key)
            (candidate/"config.plist").write_bytes(encoded)
            validate(candidate,files)
            if DEVICES.profile.exists(): raise FileExistsError("Profile appeared")
            candidate.rename(DEVICES.profile)
    validate(DEVICES.profile,files)
    return files


def media(usb,installed,files,write):
    verify_media(usb,installed,DUAL)
    folder=usb/"SB2"/DEVICES.slug
    shortcut=usb/(DEVICES.slug+".cfg")
    if write:
        if folder.exists() or shortcut.exists():
            raise FileExistsError("Use --check; never overwrite devices.cfg")
        part,protected,_,_=verify_inputs(usb,installed)
        before=inventory(usb/"SB2")
        scripts={f:digest(f) for f in usb.glob("*.cfg")}
        require_calibration(report())
        if not route_present():
            raise ValueError("Independent en1 connection not confirmed")
        publish_verified(usb,part,protected,DEVICES,files)
        after=inventory(usb/"SB2")
        if (after!={**before,**{"devices/"+k:v for k,v in files.items()}}
                or {f:digest(f) for f in usb.glob("*.cfg")}!={**scripts,shortcut:digest(shortcut)}):
            raise ValueError("Recovery inventory changed")
        print(f"Preserved all {len(before)} previous SB2 files and {len(scripts)} shortcuts.")
    if shortcut.read_bytes()!=DEVICES.shortcut:
        raise ValueError("Unexpected devices shortcut")
    validate(folder,files)
    print("Verified devices.cfg and rescue. No activation, default change or reboot.")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("camera",type=Path)
    parser.add_argument("wifi",type=Path)
    group=parser.add_mutually_exclusive_group()
    for option in ("usb","check"):
        group.add_argument("--"+option,nargs=2,type=Path,metavar=("KINGSTON","INSTALLED_UBUNTU"))
    args=parser.parse_args()
    if args.usb:
        parser.error("The original native Wi-Fi build panicked at attach. Use --check for readback only.")
    if os.getuid()==0 or subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"],text=True).strip()!="24G720":
        raise ValueError("Run unprivileged on the verified 24G720 build")
    verify_stream_release(DUAL_RELEASES)
    files=stage(args.camera.resolve(strict=True),args.wifi.resolve(strict=True))
    print("Private devices trial verified: four approved changes, unchanged Intel display and 5 s picker.")
    if args.usb or args.check:
        paths=[p.resolve(strict=True) for p in (args.usb or args.check)]
        media(*paths,files,bool(args.usb))


if __name__=="__main__":
    main()
