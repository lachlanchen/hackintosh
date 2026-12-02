#!/usr/bin/env python3
"""Artifact checks only: these do not exercise DMA, radio, or kernel lifecycle."""
import argparse
import hashlib
import json
import plistlib
import re
import subprocess
from pathlib import Path


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    args = parser.parse_args()
    source = args.source.resolve()
    kext = source / "build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
    with (kext / "Contents/Info.plist").open("rb") as handle:
        info = plistlib.load(handle)
    personality = info["IOKitPersonalities"]["MarvellW8897-PCIe"]
    check(personality["MarvellAutoStart"] is False, "Firmware autostart must be disabled")
    check(personality["IOPCIPrimaryMatch"] == "0x2b3811ab", "Unexpected PCI match")
    executable = kext / "Contents/MacOS" / info["CFBundleExecutable"]
    objects = list((source / "build/mlan-core").glob("mlan_*.o"))
    check(len(objects) == 27, "Expected 27 compiled MLAN objects")
    for path in [*objects, executable]:
        assembly = subprocess.check_output(["xcrun", "otool", "-tv", str(path)], text=True)
        check("(__TEXT,__text) section" in assembly, f"No code disassembled: {path.name}")
        check(not re.search(r"%(?:[xyz]mm|mm)[0-9]+\b", assembly),
              f"SIMD register use in kernel code: {path.name}")
    firmware = source / "firmware/pcie8897_uapsta.bin"
    digest = hashlib.sha256(firmware.read_bytes()).hexdigest()
    check(digest == "cf4f51f41bd7ef4d7fe65fb76b8a2a0897bc70a0742bc4aea13d93b03fffd03a",
          "Unexpected firmware digest")
    result = {"build_directory": str(source), "kext": str(kext),
              "kext_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
              "firmware_sha256": digest, "mlan_objects_checked": len(objects),
              "no_simd_registers_in_disassembly": True,
              "automatic_firmware_start": False, "pci_match": "11ab:2b38",
              "hardware_tested": False, "installed": False}
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
