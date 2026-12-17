"""Check the Windows NVIDIA driver's own display cache on this Surface only."""

import argparse
from hashlib import sha256
import os
from pathlib import Path
import re
import stat
import sys
import tempfile


DISPLAY = r"SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}"
MATCH = r"PCI\VEN_10DE&DEV_1C20&SUBSYS_00241414"
DESCRIPTION = "NVIDIA GeForce GTX 1060"
BOARD_BYTES = 576 * 1024


def field(api, key, name):
    try:
        value, kind = api.QueryValueEx(key, name)
    except FileNotFoundError:
        return ""
    if kind != api.REG_SZ or not isinstance(value, str) or len(value) > 256:
        return ""
    return value


def observe(api):
    view = api.KEY_WOW64_64KEY
    query = view | api.KEY_QUERY_VALUE
    with api.OpenKey(api.HKEY_LOCAL_MACHINE, DISPLAY, 0, query | api.KEY_ENUMERATE_SUB_KEYS) as root:
        count, _, modified = api.QueryInfoKey(root)
        if count > 512 or field(api, root, "Class").lower() != "display":
            raise ValueError("Unexpected display class")
        selected = []
        for i in range(count):
            name = api.EnumKey(root, i)
            if not re.fullmatch("[0-9]{4}", name):
                continue
            with api.OpenKey(root, name, 0, query) as slot:
                if field(api, slot, "MatchingDeviceId").upper() == MATCH:
                    if field(api, slot, "DriverDesc") != DESCRIPTION:
                        raise ValueError("Unexpected display driver")
                    selected.append(name)
        if len(selected) != 1:
            raise ValueError("Need exactly one Microsoft GTX 1060 display slot")
        with api.OpenKey(root, selected[0], 0, query) as slot:
            before = api.QueryInfoKey(slot)
            if (field(api, slot, "MatchingDeviceId").upper() != MATCH or
                    field(api, slot, "DriverDesc") != DESCRIPTION):
                raise ValueError("Display slot changed")
            label = field(api, slot, "HardwareInformation.BiosString")
            version = re.fullmatch(r"(?:Version *)?(86(?:\.[0-9a-fA-F]{1,2}){4})", label)
            blob = None
            try:
                with api.OpenKey(slot, "Session", 0, query) as session:
                    data, kind = api.QueryValueEx(session, "vbios")
                    if kind != api.REG_BINARY or type(data) is not bytes:
                        raise ValueError("Not a binary display cache")
                    blob = data
            except FileNotFoundError:
                pass
            if before != api.QueryInfoKey(slot) or (count, modified) != api.QueryInfoKey(root)[::2]:
                raise ValueError("Display configuration changed")
        return selected[0], modified, before, version[1] if version else None, blob


def candidate(data):
    # Reject foreign or ambiguous primary images. The macOS parser checks
    # the entire image chain and DEVINIT records separately.
    if not 512 <= len(data) <= 2 * 1024 * 1024 or len(data) % 512:
        raise ValueError("Unsupported display cache size")
    found = 0
    for pos in range(0, len(data), 512):
        if data[pos:pos+2] != b"\x55\xaa":
            continue
        pcir = pos + int.from_bytes(data[pos+24:pos+26], "little")
        if pcir + 24 > len(data) or data[pcir:pcir+4] != b"PCIR" or data[pcir+20]:
            continue
        size = int.from_bytes(data[pcir+16:pcir+18], "little") * 512
        if (found or pcir < pos + 26 or pcir + 24 > pos + size or pos + size > len(data) or
                data[pcir+4:pcir+8] != b"\xde\x10\x20\x1c" or sum(data[pos:pos+size]) & 255):
            raise ValueError("Unexpected primary option ROM")
        found += 1
    if not found:
        raise ValueError("No GP106 primary option ROM")


def save_private(parent, data):
    # Use an exclusive, new local directory rather than the source tree,
    # a synchronized Documents folder or a user-supplied output path.
    for base in [*parent.parents, parent]:
        info = base.lstat()
        attributes = getattr(info, "st_file_attributes", 0)
        if not stat.S_ISDIR(info.st_mode) or attributes & stat.FILE_ATTRIBUTE_REPARSE_POINT:
            raise ValueError("Expected ordinary local directories")
    folder = Path(tempfile.mkdtemp(prefix="Orchard-GP106-", dir=str(parent)))
    dest = folder / "display.rom"
    with dest.open("x+b") as f:
        if f.write(data) != len(data):
            raise OSError("Short write")
        f.flush()
        os.fsync(f.fileno())
        f.seek(0)
        if f.read(len(data) + 1) != data:
            raise OSError("Readback mismatch")
    return folder.name


def check(api, export=False):
    first = observe(api)
    if observe(api) != first:
        raise ValueError("Display observations disagree")
    version, data = first[-2:]
    print("Microsoft GTX 1060. Windows BIOS label:", version or "not reported")
    if data is None:
        print("No cached vbios in the display session. No file saved.")
        return 77
    candidate(data)
    print("Cached bytes:", len(data), "full window length:", len(data) == BOARD_BYTES)
    print("Observed SHA-256:", sha256(data).hexdigest())
    print("Candidate only. Not a trusted reference, driver or firmware approval.")
    if export:
        parent = Path.home() / "AppData" / "Local"
        folder = save_private(parent, data)
        print("Private copy under the user profile: AppData\\Local\\" + folder + "\\display.rom")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--save-private", action="store_true", help="Save one new private copy for offline review")
    args = parser.parse_args()
    if sys.platform != "win32":
        print("For use inside Windows on the Surface Book 2 only. No registry access.")
        return 77
    import winreg
    try:
        return check(winreg, args.save_private)
    except ValueError as exc:
        print("Stopped:", exc)
    except OSError:
        print("Display cache or local storage unavailable. Do not change access permissions.")
    return 77


if __name__ == "__main__":
    sys.exit(main())
