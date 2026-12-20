"""Compare an independent local ROM against the released One result. No driver requests."""
import argparse
from hashlib import sha256
from hmac import compare_digest
from pathlib import Path
import re
import subprocess

from check_gp106_vbios import BOARD_BYTES, read_saved
from trial_fusion import baseline, login_snapshot, observe, profile_name, stopped


EXPANSION_BYTES = 0x80000


def reviewed(reference, pin, *, bank=False):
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
    return digest.digest()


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
    args = parser.parse_args()
    try:
        print(check(args.reference_rom or args.reference_bank,args.reference_sha256,bank=args.reference_bank is not None))
    except (ValueError,KeyError,TypeError,RuntimeError,OSError,subprocess.SubprocessError):
        parser.exit(1,"No confirmed reference match. Check reference, pin and current One result.\n")
