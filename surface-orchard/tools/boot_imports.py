"""Resolve imports against the recorded Intel boot collection, without loading a kext."""
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile

from native_layout import Image, KERNEL, KERNEL_HASH, require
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


def verify_platform():
    if (subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], text=True, timeout=10).strip() != "24G720"
            or digest(KERNEL) != KERNEL_HASH):
        raise ValueError("Require the reviewed 24G720 boot collection")


def resolve(bundle, *, inherited=frozenset()):
    verify_platform()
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


def references(names):
    # The linker needs relocations, not the caller. Accept only plain symbol
    # names from the pinned object, never arbitrary assembler input.
    require(names and all(re.fullmatch(r"_[a-zA-Z0-9_]+", s) for s in names),
            "Unexpected symbol spelling")
    return ".data\n" + "".join(".quad " + s + "\n" for s in sorted(names))


def check_table(image, required):
    slots = image.bindings()
    require(slots and not image.symbols and not image.bindings(branches=True),
            "Unexpected code or definitions in reference table")
    start = min(slots)
    require(slots == {start+8*i: name for i, name in enumerate(sorted(required))} and
            image.read(start, len(slots)*8) == bytes(len(slots)*8),
            "Different references, order or addends")


def reference_report(required, libraries):
    """Resolve an object file's dependencies without bundling its executable code."""
    verify_platform()
    name = "OrchardImportReferences"
    info = dict(CFBundleIdentifier="org.orchard.tests.import-references", CFBundleExecutable=name,
                CFBundlePackageType="KEXT", CFBundleVersion="1.0.0", OSBundleLibraries=libraries)
    with tempfile.TemporaryDirectory() as scratch:
        # kmutil treats /var and /private/var as different bundle paths.
        bundle = Path(scratch).resolve(strict=True)/(name+".kext")
        binary = bundle/"Contents/MacOS"/name
        binary.parent.mkdir(parents=True)
        (bundle/"Contents/Info.plist").write_bytes(plistlib.dumps(info))
        subprocess.run(["/usr/bin/xcrun", "clang", "-target", "x86_64-apple-macos15.4",
                        "-nostdlib", "-Wl,-kext", "-x", "assembler", "-", "-o", binary],
                       input=references(required), text=True, check=True, timeout=60)
        require(nm(binary, "-ju") == required, "Unexpected reference table imports")
        check_table(Image(binary, 11), required)
        raw = subprocess.check_output(["/usr/bin/kmutil", "libraries", "-a", "x86_64", "-p", bundle],
                                      text=True, stderr=subprocess.STDOUT, timeout=300)
        return raw
