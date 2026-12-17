"""Compare the USB Type Cover candidate to the actual daily driver. Offline only."""
from collections import Counter
from hashlib import sha256
from pathlib import Path
import plistlib
import re
import shutil
import subprocess
import tempfile

from boot_imports import nm, resolve
from daily_base import NAME, verify
from native_layout import Image, require
from review_normal_video import (FINDINGS, ROOT, VALIDATOR, VALIDATOR_SHA, checked_source,
                                  checked_workspace, normalized_validation, validate_pair)
from stage_daily import fingerprint
from stage_native import NATIVE, TREE
from usb_gpu_visibility import inventory

BUNDLE = "BigSurfaceHIDDriver.kext"
PLUGIN = "BigSurface.kext/Contents/PlugIns/"+BUNDLE
PATH = Path("products/Release")/BUNDLE
EXE = "Contents/MacOS/BigSurfaceHIDDriver"
INFO = "Contents/Info.plist"
COVER = "SurfaceTypeCoverHIDEventDriver"
STOCK = "c48cc43a841919616b50ad77ed37cec8478ea3ec8af49896036ff271adb6c417"
TYPING = "876ffb7ab383f910d3884151611765fc260a96547c77188059b94c1175c1dfee"
METADATA = "0fa7cd8a40bc106d90ab388a0191d385a84b12e5cd8eecb871d1fbcd09bc4336"
RESERVED = ({f"__ZN11IOHIDDevice22_RESERVEDIOHIDDevice{i}Ev" for i in range(12, 18)} |
            {f"__ZN17IOHIDEventService28_RESERVEDIOHIDEventService{i}Ev" for i in range(15, 29)})
SLOTS = {
    253: ("__ZN40VoodooI2CPrecisionTouchpadHIDEventDriver", "13setPowerStateEmP9IOService"),
    322: ("__ZN33VoodooI2CMultitouchHIDEventDriver", "13forwardReportE24VoodooI2CMultitouchEventy"),
}


def methods(path):
    image = Image(path, 11)
    bindings = image.bindings()
    branches = image.bindings(branches=True)
    require(not RESERVED.intersection(branches.values()), "Direct call to a reserved HID method")
    inherited = {addr: symbol for addr, symbol in bindings.items() if symbol in RESERVED}
    require(set(inherited.values()) == RESERVED and len(inherited) == 74, "Unexpected legacy HID pointers")
    tables = {}
    for symbol, start in image.symbols.items():
        item = re.fullmatch(r"__ZTV([0-9]+)([A-Za-z0-9]+)", symbol)
        if not item:
            continue
        name = item[2]
        end = image.symbols.get("__ZTVN"+symbol[5:]+"9MetaClassE", 0)
        count = (end-start)//8-3
        require(len(name) == int(item[1]) and 0 < count <= 329, "Unexpected HID class layout")
        first, entries = image.table(name, count)
        slots = []
        for index, target in enumerate(entries):
            at = first + 8*index
            if at in bindings:
                require(not target, "External method pointer contains an addend")
                slots.append(bindings[at])
                inherited.pop(at, None)
            else:
                labels = image.names.get(target, ())
                require(len(labels) == 1, "Ambiguous local HID method")
                slots.append(next(iter(labels)))
        tables[name] = slots
    require(not inherited and len(tables) == 16 and sum(map(len, tables.values())) == 4018,
            "Unexpected HID tables or unused reserved references")
    return tables


def compare(installed, pristine, typing):
    require(installed == pristine, "Unpatched rebuild differs from the installed HID dispatch")
    expected = {name:list(values) for name, values in installed.items()}
    require(len(expected.get(COVER, ())) == 323, "Unexpected Type Cover layout")
    for index, (parent, method) in SLOTS.items():
        require(expected[COVER][index] == parent+method, "Different inherited Type Cover method")
        expected[COVER][index] = "__ZN30"+COVER+method
    require(expected == typing, "Expected only two Type Cover overrides")

def review_binary(work, reference):
    original, trial = work/"original"/PATH, work/PATH
    require(work.parent == ROOT/"build" and re.fullmatch(r"typecover\.[a-zA-Z0-9]{6}", work.name) and
            work.resolve(strict=True) == work, "Use a local build_typecover.sh --compare directory")
    for folder, pin in ((original, STOCK), (trial, TYPING)):
        require(folder.resolve(strict=True) == folder and inventory(folder) == {EXE:pin, INFO:METADATA},
                "Different Type Cover build or extra files")
    kexts = reference/"EFI/OC/Kexts"
    active = kexts/PLUGIN
    before, candidate = [plistlib.loads((folder/INFO).read_bytes()) for folder in (active, trial)]
    build_keys = {"BuildMachineOSBuild", "DTPlatformBuild", "DTPlatformVersion", "DTSDKBuild",
                  "DTSDKName", "DTXcode", "DTXcodeBuild"}
    require(before.keys() == candidate.keys() and
            all(before[k] == candidate[k] for k in before.keys()-build_keys), "HID plugin policy changed")
    compare(*(methods(p/EXE) for p in (active, original, trial)))
    baseline = nm(active/EXE, "-uj")
    upstream = baseline | {"__ZN6OSData9withBytesEPKvj"}
    require(len(baseline) == 547 and nm(original/EXE, "-uj") == upstream and
            nm(trial/EXE, "-uj") == upstream | {"__ZN8OSString9metaClassE"}, "Unexpected import difference")
    surface = kexts/"BigSurface.kext/Contents"
    parent = nm(surface/"MacOS/BigSurface", "-gjU") & baseline
    serial = nm(surface/"PlugIns/VoodooSerial.kext/Contents/MacOS/VoodooSerial", "-gjU") & baseline
    require(len(parent) == 12 and len(serial) == 5 and not parent & serial,
            "Unrecognized BigSurface or VoodooSerial exports")
    # These 20 unfilled names are reported, not assigned a fabricated provider.
    # A newly resolved reserved name would also change the measured set.
    inherited = parent | serial | RESERVED
    installed = resolve(active, inherited=inherited)
    built = resolve(trial, inherited=inherited)
    require(len(installed) == 510 and len(built) == 512 and
            all(built.get(symbol) == owner for symbol, owner in installed.items()) and
            Counter(built[s] for s in built.keys()-installed.keys()) == {"com.apple.kpi.libkern":2},
            "Changed kernel resolution")
    print("16 classes, 4,018 slots. Only Type Cover forwardReport and setPowerState override the parent.")
    print("549 imports: 512 system, 17 Surface dependencies, 20 legacy reserved names unresolved on both.")
    return trial


def variant(data):
    config = plistlib.loads(data)
    rows = config["Kernel"]["Add"]
    matches = [i for i, row in enumerate(rows) if row["BundlePath"].casefold() == PLUGIN.casefold()]
    require(matches == [11] and not any(row["BundlePath"].casefold() == BUNDLE.casefold() for row in rows),
            "Ambiguous HID plugin")
    row = rows[11]
    require(row["Arch"] == "x86_64" and row["Enabled"] is True and row["BundlePath"] == PLUGIN and
            row["ExecutablePath"] == EXE and row["PlistPath"] == INFO and row["MinKernel"] == row["MaxKernel"] == "",
            "Unexpected HID dependency or version")
    row.update(BundlePath=BUNDLE, MinKernel="24.6.0", MaxKernel="24.6.0")
    return plistlib.dumps(config, sort_keys=False)

def signed_copy(trial, dest):
    """Sign the standalone copy only; leave the nested stock plugin intact."""
    require(trial.resolve(strict=True)==trial and inventory(trial)=={EXE:TYPING,INFO:METADATA},
            "Unexpected Type Cover build")
    shutil.copytree(trial, dest, symlinks=True, copy_function=shutil.copyfile)
    require(inventory(dest) == {EXE:TYPING, INFO:METADATA}, "Unexpected copy of Type Cover build")
    for args in (("--sign", "-", "--timestamp=none"), ("--verify", "--strict")):
        subprocess.run(["/usr/bin/codesign", *args, dest], check=True, capture_output=True, timeout=30)
    extra = inventory(dest)
    require(set(extra) == {EXE, INFO, "Contents/_CodeSignature/CodeResources"} and
            extra[INFO] == METADATA, "Unexpected temporary signature")
    return extra


def compare_validation(current, cfg):
    result = validate_pair(VALIDATOR, current, cfg)
    report = normalized_validation(result["baseline"]["output"], current)
    require(result["no_additional_validation_errors"] and result["baseline"]["exit_code"] == 1 and
            sha256(report.encode()).hexdigest() == FINDINGS, "Unexpected OpenCore finding")


def review(work):
    private = checked_workspace()
    reference = private/NAME
    verify(reference)
    trial = review_binary(work, reference)
    source = NATIVE.profile
    require(source.resolve(strict=True) == source, "Redirected native reference")
    before = inventory(source)
    require(fingerprint(before) == TREE and not (source/"Kexts"/BUNDLE).exists(),
            "Unexpected native trial inputs")
    checked_source(VALIDATOR, VALIDATOR_SHA)
    with tempfile.TemporaryDirectory(prefix="review-cover-", dir=private) as scratch:
        folder = Path(scratch)/"OC"
        shutil.copytree(source, folder, symlinks=True, copy_function=shutil.copyfile)
        require(inventory(folder) == before, "Different scratch profile")
        dest = folder/"Kexts"/BUNDLE
        extra = signed_copy(trial, dest)
        cfg = folder/"config.plist"
        current = source/"config.plist"
        data = variant(current.read_bytes())
        cfg.write_bytes(data)
        compare_validation(current, cfg)
        additions = {"Kexts/"+BUNDLE+"/"+name:pin for name,pin in extra.items()}
        require(inventory(folder) == before | additions | {"config.plist":sha256(data).hexdigest()},
                "Changed a pre-existing profile file")
        shutil.copyfile(current, cfg)
        shutil.rmtree(dest)
        require(inventory(folder) == before and inventory(source) == before, "Profile rollback mismatch")
    verify(reference)
    print("Native station and dual-video copy: 3 inherited validator findings, no new findings. Rolled back.")
    print("No boot media, keyboard access, input driver change or hardware test.")
    return 0
