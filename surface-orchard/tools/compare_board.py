"""Compare an independent local ROM against the released One result. No driver requests."""
import argparse
from hashlib import sha256
from hmac import compare_digest
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile

from check_gp106_vbios import BOARD_BYTES, _unchanged, read_saved
from trial_fusion import baseline, login_snapshot, observe, profile_name, stopped


EXPANSION_BYTES = 0x80000
PACKING = ("table tail", "script tail", "boot status", "source pointers",
           "table span", "instruction transfer", "data transfer", "data alignment", "gap before tables",
           "PRE_OS data word")


def _reference(reference, pin, bank):
    if type(pin) is not str or not re.fullmatch("[a-fA-F0-9]{64}",pin):
        raise ValueError("Supply the independently reviewed SHA-256")
    data = read_saved(reference)
    required = EXPANSION_BYTES if bank else BOARD_BYTES
    if len(data)!=required or reference.lstat().st_nlink!=1:
        raise ValueError(f"Require the complete, separate {required//1024} KiB reference")
    digest = sha256(data)
    if not compare_digest(digest.digest(),bytes.fromhex(pin)):
        raise ValueError("Reference differs from the supplied SHA-256")
    if bank:
        # Test one aperture model only. Never manufacture a larger firmware
        # file, pad a partial image, or feed these bytes to the PMU worker.
        view = memoryview(data)
        half = required//2
        if view[:half] == view[half:] or data[:2]!=b"\x55\xaa":
            raise ValueError("Ambiguous bank period or missing primary header")
        pcir = int.from_bytes(data[0x18:0x1a],"little")
        if (pcir<0x1a or data[pcir:pcir+8]!=b"PCIR\xde\x10\x20\x1c" or
                data[pcir+15]!=3 or data[pcir+20]):
            raise ValueError("Not the primary GP106 display image")
        digest.update(view[:BOARD_BYTES-required])
    return data, digest.digest()


def reviewed(reference, pin, *, bank=False):
    return _reference(reference, pin, bank)[1]


def captured_surface(window, reference, pin, count, *, bank=False, nested=False):
    """Test the actual aperture against an external reference, never enroll it."""
    if type(nested) is not bool or type(bank) is not bool or (nested and count != 2):
        raise ValueError("The nested Surface chain requires exactly two E0 images")
    if type(count) is not int or not 1 <= count <= 5:
        raise ValueError("Expected an independently reviewed E0 count")
    saved, known = window.lstat(), reference.lstat()
    if (not stat.S_ISREG(saved.st_mode) or saved.st_uid != os.getuid() or
            saved.st_mode & 0o077 or saved.st_size != BOARD_BYTES or
            saved.st_nlink != 1 or known.st_nlink != 1 or os.path.samestat(saved, known)):
        raise ValueError("Expected a separate private 576 KiB capture")
    data, _ = _reference(reference, pin, bank)
    body = read_saved(window)
    if not _unchanged(saved, window.lstat()) or not _unchanged(known, reference.lstat()):
        raise ValueError("An input changed during the comparison")
    if (not compare_digest(body[:len(data)], data) or
            not compare_digest(body[len(data):], data[:BOARD_BYTES-len(data)])):
        raise ValueError("Captured board differs from reference or mirror")
    # No device adapter, transfer worker, or generated catalog is linked.
    # Only the separate host predicate sees the candidate pin on stdin.
    header = struct.pack("<IHH32s", len(data), 0x1c00, count, bytes.fromhex(pin))
    root = Path(__file__).resolve().parents[1]
    profile = (["-include", root/"gpu/gp106/NestedProfile.hpp"] if nested else
               ["-DORCHARD_COLD_JOB", "-DORCHARD_COLD_BANK", "-DORCHARD_COLD_SERVICE",
                "-DORCHARD_COLD_SURFACE", "-DORCHARD_DMEM_WORDS"])
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp) / "check-capture"
        subprocess.run(["/usr/bin/clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        *profile,
                        root/"tools/gp106_review_bank.cpp", root/"gpu/gp106/Vbios.cpp",
                        root/"gpu/gp106/BankCatalog.cpp", "-o", binary], check=True, timeout=180)
        subprocess.run([binary], input=header+body, check=True, timeout=30)
    layout = "Nested Surface" if nested else "Cold Surface"
    return ("Captured 576 KiB match the reference" + (" and its 64 KiB mirror" if bank else "") +
            f". {layout} structure agrees, including both 63/89 block bounds. "
            "No provenance, hardware capacity or execution inferred. No catalog changes.")


def offline_layout(reference, pin, product, count, *, bank=False, surface=False):
    if (type(product) is not int or not 0<product<0xffff or product==0x1c20 or
            type(surface) is not bool or (surface and product!=0x1c00) or
            type(count) is not int or not 1<=count<=5):
        raise ValueError("Invalid extension product or E0 bank count")
    data, _ = _reference(reference, pin, bank)
    header = struct.pack("<IHH32s",len(data),product,count,bytes.fromhex(pin))
    # Build only the bounded reader. Neither upstream driver code nor
    # Orchard's PMU recorder is linked into the private-image process.
    root = Path(__file__).resolve().parents[1]
    with tempfile.TemporaryDirectory() as tmp:
        binary = Path(tmp)/"check-bank"
        mode = ["-DORCHARD_SURFACE_REPORT"] if surface else []
        subprocess.run(["/usr/bin/clang++","-std=c++17","-Wall","-Wextra","-Werror",*mode,
                        "-O1","-fsanitize=address,undefined","-fno-sanitize-recover=all",
                        "-DORCHARD_BANK_REPLAY","-DORCHARD_DMEM_WORDS",
                        root/"tools/gp106_review_bank.cpp",root/"gpu/gp106/Vbios.cpp",
                        "-o",binary], check=True,timeout=180)
        out = subprocess.run([binary],input=header+data,stdout=subprocess.PIPE,
                             check=True,timeout=30).stdout
    notes = ""
    if surface:
        imem,dmem,preos,flags = struct.unpack("<IIII",out)
        if flags >= 1<<len(PACKING) or (flags & 512 and not preos):
            raise ValueError("Unknown packing result")
        found = [label for bit,label in enumerate(PACKING) if flags&(1<<bit)]
        label = "Program" if flags & 512 else "DEVINIT"
        notes = label + " packing concerns: " + (", ".join(found) or "none of the checked cases") + ". "
    else:
        imem,dmem,preos = struct.unpack("<III",out)
    if not (1<=imem<=256 and 1<=dmem<=256 and preos in (0,1)):
        raise ValueError("Invalid layout report")
    result = ("Surface structure only; strict layout rejected (zero BIT product)"
              if surface else "Reference layout only")
    return (f"{result}: PRE_OS {'present' if preos else 'absent'}, "
            f"minimum {imem} IMEM and {dmem} DMEM blocks of 256 bytes. "
            f"{notes}No live comparison, capacity check, enrollment or firmware execution.")


def check(reference, pin, *, bank=False):
    digest = reviewed(reference, pin, bank=bank)
    login = login_snapshot()
    baseline(login)
    if profile_name(login)!="one.cfg" or stopped(login):
        raise ValueError("Requires this login's unstopped One trial")
    observe(login,board_reference=digest)
    if login_snapshot()!=login or stopped(login):
        raise ValueError("Login changed or trial stopped")
    if bank:
        return ("All 576 KiB match a 512 KiB reference followed by its first 64 KiB. "
                "Bank comparison only. No approval, upload or execution.")
    return "All 576 KiB match the supplied reference digest. No approval, upload or execution."


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--reference-rom",type=Path,help="Independent full 576 KiB reference")
    source.add_argument("--reference-bank",type=Path,help="Test a repeating 512 KiB expansion ROM against all 576 KiB")
    parser.add_argument("--reference-sha256",required=True)
    parser.add_argument("--captured-window", type=Path, metavar="BOARD.ROM",
                        help="With --offline-surface or --offline-nested: verify the full physical capture")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--offline-layout",nargs=2,type=lambda s:int(s,0),metavar=("PRODUCT","COUNT"),
                      help="Only check a saved reference using the reviewed E0 product and bank count")
    mode.add_argument("--offline-surface",type=int,choices=range(1,6),metavar="COUNT",
                      help="Compare the observed Surface structure only; specify the independent E0 bank count")
    mode.add_argument("--offline-nested",action="store_true",
                      help="Check the nested two-E0 Surface chain against an independent reference")
    args = parser.parse_args()
    if args.offline_nested and args.captured_window is None:
        parser.error("--offline-nested requires --captured-window")
    if args.captured_window is not None and args.offline_surface is None and not args.offline_nested:
        parser.error("--captured-window requires --offline-surface COUNT or --offline-nested")
    try:
        ref = args.reference_rom or args.reference_bank
        bank = args.reference_bank is not None
        if args.captured_window is not None:
            count = 2 if args.offline_nested else args.offline_surface
            print(captured_surface(args.captured_window, ref, args.reference_sha256, count,
                                   bank=bank, nested=args.offline_nested))
        elif args.offline_surface is not None:
            print(offline_layout(ref,args.reference_sha256,0x1c00,args.offline_surface,bank=bank,surface=True))
        elif args.offline_layout:
            print(offline_layout(ref,args.reference_sha256,*args.offline_layout,bank=bank))
        else:
            print(check(ref,args.reference_sha256,bank=bank))
    except (ValueError,KeyError,TypeError,RuntimeError,OSError,subprocess.SubprocessError,struct.error):
        if args.captured_window is not None:
            parser.exit(1,"No verified capture and cold layout match. No driver request or enrollment.\n")
        if args.offline_surface is not None:
            parser.exit(1,"No Surface structure match. No driver request or approval.\n")
        if args.offline_layout:
            parser.exit(1,"No verified reference layout. Check build tools, complete reference and review inputs.\n")
        parser.exit(1,"No confirmed reference match. Check reference, pin and current One result.\n")
