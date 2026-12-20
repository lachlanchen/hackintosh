"""Compare an independent local ROM against the released One result. No driver requests."""
import argparse
from hashlib import sha256
from hmac import compare_digest
from pathlib import Path
import re
import subprocess

from check_gp106_vbios import BOARD_BYTES, read_saved
from trial_fusion import baseline, login_snapshot, observe, profile_name, stopped


def reviewed(reference, pin):
    if type(pin) is not str or not re.fullmatch("[a-fA-F0-9]{64}",pin):
        raise ValueError("Supply the independently reviewed SHA-256")
    data = read_saved(reference)
    if len(data)!=BOARD_BYTES or reference.lstat().st_nlink!=1:
        raise ValueError("Require the complete, separate 576 KiB reference")
    digest = sha256(data).digest()
    if not compare_digest(digest,bytes.fromhex(pin)):
        raise ValueError("Reference differs from the supplied SHA-256")
    return digest


def check(reference, pin):
    digest = reviewed(reference, pin)
    login = login_snapshot()
    baseline(login)
    if profile_name(login)!="one.cfg" or stopped(login):
        raise ValueError("Requires this login's unstopped One trial")
    observe(login,board_reference=digest)
    if login_snapshot()!=login or stopped(login):
        raise ValueError("Login changed or trial stopped")
    return "All 576 KiB match the supplied reference digest. No approval, upload or execution."


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    parser.add_argument("--reference-rom",type=Path,required=True)
    parser.add_argument("--reference-sha256",required=True)
    args = parser.parse_args()
    try:
        print(check(args.reference_rom,args.reference_sha256))
    except (ValueError,KeyError,TypeError,RuntimeError,OSError,subprocess.SubprocessError):
        parser.exit(1,"No confirmed reference match. Check reference, pin and current One result.\n")
