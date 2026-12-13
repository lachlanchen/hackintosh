"""Prepare the optional SB2 telemetry bundle locally. Does not install anything."""
import argparse
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from boot_imports import nm, resolve
from native_layout import Image, KERNEL
from usb_gpu_visibility import inventory
from verify_recovery import digest
from stage_test_efi import ROOT

PIN = "b32e2e27774115ff081c183167002fc6e572a315e8467b638c5a40990288dbd6"
EXE = "Contents/MacOS/BigSurface"
INFO = "Contents/Info.plist"


# Non-Apple imports supplied by the original Surface profile. Pin each
# executable, not just its bundle identifier or version.
PLUGINS = {
    "Lilu": ("as.vit9696.Lilu", 2, "b99b2ea1996563f51b3682513911aee09086d234c44df7e52052c2f535bc4a75"),
    "VirtualSMC": ("as.vit9696.VirtualSMC", 7, "231d735f3b2208398f0726fac6245149601af7d7cda8870e5b9e3f77f819792c"),
    "VoodooGPIO": ("org.coolstar.VoodooGPIO", 3, "ebe3dfe8c12f1360ee696d5d33affd616510ab999f93a53ae364ac0dda8d3562"),
    "VoodooSerial": ("com.xavier.VoodooSerial", 9, "59332e1fd77d41683b3d272d2510032b7c31f01845d5378725d6548105d09c27"),
}
# The pinned SDK calls these reserved. Check actual slot identity, not a
# blanket exception for every _RESERVED import in the image.
HID_METHODS = (
    "15createInterfaceEj", "16destroyInterfaceEj", "10conformsToEjj",
    "14completeReportEP8OSActionij",
    "19updateElementValuesEPjjjjP15IOHIDCompletionP24IOBufferMemoryDescriptor",
    "17postElementValuesEPjjjjP15IOHIDCompletion",
)
ADDED = {
    "__ZN12IOUserClient18clientHasPrivilegeEPvPKc": "com.apple.kpi.iokit",
    "__ZNK9IOService10isInactiveEv": "com.apple.kpi.iokit",
    "__ZN12OSDictionary12withCapacityEj": "com.apple.kpi.libkern",
    "_kOSBooleanFalse": "com.apple.kpi.libkern",
    "_current_task": "com.apple.kpi.mach",
    "_mach_absolute_time": "com.apple.kpi.mach",
}


def button_slots(image):
    start, slots = image.table("SurfaceButtonDevice", 328)
    bindings = image.bindings()
    result = [bindings.get(start + 8*i) or image.names.get(target) for i, target in enumerate(slots)]
    if not all(result):
        raise ValueError("Unidentified Surface button slot")
    return result


def reserved_buttons(original, current, kernel):
    slots = button_slots(current)
    if slots != button_slots(original):
        raise ValueError("Changed Surface button device methods")
    _, table = kernel.table("IOHIDDevice", 328)
    bindings = list(current.bindings().values())
    reserved = set()
    for offset, method in enumerate(HID_METHODS):
        name = f"__ZN11IOHIDDevice22_RESERVEDIOHIDDevice{12+offset}Ev"
        index = 299 + offset
        if (slots[index] != name or bindings.count(name) != 1 or
                "__ZN11IOHIDDevice" + method not in kernel.family_names(table[index])):
            raise ValueError("Unqualified HID reservation at slot " + str(index))
        reserved.add(name)
    return reserved

def verify_linkage(baseline, built, libraries):
    old, current = baseline/EXE, built/EXE
    exports = nm(old, "-gjU")
    before, after = nm(old, "-uj"), nm(current, "-uj")
    if (len(exports) != 465 or not exports <= nm(current, "-gjU") or
            after != before | ADDED.keys() or before.intersection(ADDED)):
        raise ValueError("Changed baseline exports or unreviewed imports")
    kernel = Image(KERNEL, 12, providers={"com.apple.kernel", "com.apple.iokit.IOHIDFamily"})
    accounted = reserved_buttons(Image(old, 11), Image(current, 11), kernel)
    for name, (owner, count, pin) in PLUGINS.items():
        parent = baseline/"Contents/PlugIns" if name.startswith("Voodoo") else baseline.parent
        folder = parent/(name+".kext")
        exe = folder/"Contents/MacOS"/name
        if (folder.resolve(strict=True) != folder or exe.resolve(strict=True) != exe or
                digest(exe) != pin or owner not in libraries or
                plistlib.loads((folder/INFO).read_bytes()).get("CFBundleIdentifier") != owner):
            raise ValueError("Unexpected Surface provider: " + name)
        symbols = nm(exe, "-gjU") & after
        if len(symbols) != count or not symbols <= before or symbols & accounted:
            raise ValueError("Surface provider mismatch: " + name)
        accounted.update(symbols)
    found = resolve(built, inherited=accounted)
    if len(found) != 437 or any(found.get(k) != v for k, v in ADDED.items()):
        raise ValueError("Unexpected battery provider mapping")
    print("Matched 465 baseline exports, 437 BootKC imports, 21 provider imports and 6 inherited HID slots.")


def stage(built):
    baseline = ROOT/"private/camera-batch/Kexts/BigSurface.kext"
    dest = ROOT/"private/battery-core-events"
    if (dest.exists() or dest.is_symlink() or built.name != "BigSurface.kext" or
            not built.is_relative_to(ROOT/"build") or digest(baseline/EXE) != PIN):
        raise ValueError("Require a local build, the reviewed combined baseline, and a new private destination")
    base_files = inventory(baseline)
    if not any(p.startswith("Contents/PlugIns/") for p in base_files):
        raise ValueError("Missing boot plug-ins")
    old, new = (plistlib.loads((b/INFO).read_bytes()) for b in (baseline, built))
    for key in ("CFBundleVersion","CFBundleExecutable","CFBundleIdentifier","OSBundleLibraries","IOKitPersonalities"):
        if old[key]!=new[key]:
            raise ValueError(f"Core metadata mismatch: {key}")
    code = (built/EXE).read_bytes()
    if not all(key + b"\0" in code for key in (b"OrchardReadPacks", b"OrchardPackEvents")):
        raise ValueError("Core missing event-aware battery reader")
    verify_linkage(baseline, built, new["OSBundleLibraries"])
    old["IOKitPersonalities"]["Surface Serial Hub"].update(OrchardSB2BatteryTrial=True, OrchardPackEvents=True)
    with tempfile.TemporaryDirectory(dir=dest.parent) as td:
        work=Path(td)/"bundle"
        bundle=work/baseline.name
        shutil.copytree(baseline,bundle)
        shutil.copyfile(built/EXE,bundle/EXE)
        if (bundle/EXE).read_bytes() != code:
            raise ValueError("Core changed during verification")
        (bundle/INFO).write_bytes(plistlib.dumps(old,sort_keys=False))
        subprocess.run(["codesign","--force","--sign","-",bundle],check=True)
        subprocess.run(["codesign","--verify","--strict",bundle],check=True)
        final=inventory(bundle)
        allowed={EXE, INFO,"Contents/_CodeSignature/CodeResources"}
        if any(base_files.get(p)!=final.get(p) for p in (set(base_files)|set(final))-allowed):
            raise ValueError("Unexpected change outside the core executable, plist and outer signature")
        if dest.exists() or dest.is_symlink():
            raise FileExistsError(dest)
        work.rename(dest)
    return dest/baseline.name


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("built",type=Path)
    print(stage(p.parse_args().built.resolve(strict=True)))
