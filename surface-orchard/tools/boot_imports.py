"""Resolve imports against the recorded Intel boot collection, without loading a kext."""
from pathlib import Path
import plistlib
import re
import subprocess

from native_layout import KERNEL, KERNEL_HASH
from verify_recovery import digest

VERSIONS = {
    "com.apple.kpi.bsd": "24.6.0",
    "com.apple.kpi.mach": "24.6.0",
    "com.apple.kpi.iokit": "24.6.0",
    "com.apple.kpi.libkern": "24.6.0",
    "com.apple.iokit.IOPCIFamily": "2.9",
    "com.apple.iokit.IOHIDFamily": "2.0.0",
    "com.apple.iokit.IOSMBusFamily": "1.1",
    "com.apple.iokit.IOACPIFamily": "1.4",
}


def nm(path, flags):
    raw = subprocess.check_output(["/usr/bin/xcrun", "nm", flags, path], text=True, timeout=60)
    names = raw.splitlines()
    if not names or any(not name or name.strip() != name for name in names):
        raise ValueError("Missing or malformed symbol list: " + Path(path).name)
    return set(names)


def check(report, required, libraries):
    # Apple's resolver follows nested fileset members. nm on the outer KC
    # can report no symbols at all under Xcode 16.
    found = {}
    for line in report.splitlines():
        if ".kc:" not in line:
            continue
        item = re.fullmatch(r"\s*(\S+) in " + re.escape(str(KERNEL)) + r": (\S+) \(([^)]+)\)\s*", line)
        if not item:
            raise ValueError("Unexpected collection or provider record")
        name, owner, version = item.groups()
        if name in found or owner not in libraries or VERSIONS.get(owner) != version:
            raise ValueError("Duplicate import or unqualified provider for " + name)
        found[name] = owner
    if not required or required != found.keys():
        raise ValueError("Boot imports differ: " + ", ".join(sorted(required ^ found.keys())[:5]))
    return found


def resolve(bundle, *, inherited=frozenset()):
    if (subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], text=True, timeout=10).strip() != "24G720"
            or digest(KERNEL) != KERNEL_HASH):
        raise ValueError("Require the reviewed 24G720 boot collection")
    info = plistlib.loads((bundle/"Contents/Info.plist").read_bytes())
    exe = info["CFBundleExecutable"]
    if bundle.name != exe + ".kext" or not re.fullmatch(r"[A-Za-z0-9]+", exe):
        raise ValueError("Unexpected extension name")
    required = nm(bundle/"Contents/MacOS"/exe, "-uj")
    if not inherited <= required:
        raise ValueError("Missing inherited imports")
    report = subprocess.check_output(["/usr/bin/kmutil", "libraries", "-a", "x86_64", "-p", bundle],
                                     text=True, stderr=subprocess.STDOUT, timeout=180)
    return check(report, required - inherited, info["OSBundleLibraries"])
