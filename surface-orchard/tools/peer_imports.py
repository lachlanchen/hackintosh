"""Ask kmutil about the peer imports without packaging the controller or any code."""
from hashlib import sha256
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile

from boot_imports import nm
from native_layout import Image, KERNEL, KERNEL_HASH, require
from verify_native_imports import check_symbols
from verify_recovery import digest


def references(names):
    # The linker needs relocations, not the caller. Accept only plain symbol
    # names from the pinned object, never arbitrary assembler input.
    require(names and all(re.fullmatch(r"_[a-zA-Z0-9_]+", s) for s in names),
            "Unexpected peer symbol spelling")
    return ".data\n" + "".join(".quad " + s + "\n" for s in sorted(names))


def check_table(image, required):
    slots = image.bindings()
    require(slots and not image.symbols and not image.bindings(branches=True),
            "Unexpected code or definitions in reference table")
    start = min(slots)
    require(slots == {start+8*i: name for i, name in enumerate(sorted(required))} and
            image.read(start, len(slots)*8) == bytes(len(slots)*8),
            "Different references, order or addends")


def compare(required, station, revision):
    from stage_station import STATION_FILES, WIFI_INFO
    from stage_fusion import EXTRA
    info_file = station.parent.parent/"Info.plist"
    raw = info_file.read_bytes()
    require(info_file.resolve(strict=True) == info_file and sha256(raw).hexdigest() ==
            {12: STATION_FILES, 18: EXTRA}[revision][WIFI_INFO], "Different station declaration")
    libraries = plistlib.loads(raw)["OSBundleLibraries"]
    require(subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], text=True,
                                    timeout=10).strip() == "24G720" and digest(KERNEL) == KERNEL_HASH,
            "Peer imports require the recorded kernel collection")
    name = "OrchardPeerReferences"
    info = dict(CFBundleIdentifier="org.orchard.tests.peer-references", CFBundleExecutable=name,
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
        require(nm(binary, "-ju") == required, "Unexpected peer reference table imports")
        check_table(Image(binary, 11), required)
        raw = subprocess.check_output(["/usr/bin/kmutil", "libraries", "-a", "x86_64", "-p", bundle],
                                      text=True, stderr=subprocess.STDOUT, timeout=300)
        return check_symbols(required, raw, libraries)
