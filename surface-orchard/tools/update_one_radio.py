"""Rehearse, update or restore only the Marvell executable on Kingston One T."""
import argparse
import fcntl
from pathlib import Path
import plistlib
import subprocess
import tempfile

from check_defaults import check as check_jobs
from check_restart import route_present
from fusion_state import require
from orchard_postboot import report
from stage_lab import switch_radio
import stage_one as one
from stage_one import lease
from verify_recovery import digest

ORIGINAL=one.ONE.profile
UPDATED=ORIGINAL.with_name(ORIGINAL.name+"-station")
BIN=lease.base.WIFI_BIN


def prepare(builds, original, updated):
    source=one.radio_pair([p.absolute() for p in builds],station=True)[BIN]
    with tempfile.TemporaryDirectory(dir=ORIGINAL.parent) as temp:
        trial=Path(temp)/"one"
        for name,pin in original.items():
            path=trial/name
            path.parent.mkdir(parents=True,exist_ok=True)
            lease.board.checked_copy(ORIGINAL/name,path,pin)
        def check_original():
            one.check(ORIGINAL,original)
        saved=ORIGINAL/BIN
        # The exact FAT replacement and rollback paths, on a private copy.
        switch_radio(trial,source,original,updated[BIN],check_original,backup=saved)
        one.validate(trial,updated)
        switch_radio(trial,saved,updated,original[BIN],check_original,backup=source)
        one.check(trial,original)
        if not UPDATED.exists() and not UPDATED.is_symlink():
            switch_radio(trial,source,original,updated[BIN],check_original,backup=saved)
            one.check(trial,updated)
            lease.exchange(trial,UPDATED,exclusive=True)
        one.check(UPDATED,updated)
    print("Rehearsed One radio update and rollback privately. USB and internal EFI unchanged.")


def on_media(original, updated, rollback):
    paths=lease.old.detected_paths()
    usb=paths[0]
    identity=lease.base.mounted_identity(paths)
    _,protected,_,_=lease.verify_inputs(*paths)
    shortcut=usb/"one.cfg"
    profile=usb/"SB2"/"one"
    require(profile.resolve(strict=True)==profile and profile.stat().st_dev==identity[0][0],
            "Unexpected One location")
    def stable():
        require(lease.base.mounted_identity(paths)==identity and lease.base.plain(shortcut) and
                shortcut.read_bytes()==one.ONE.shortcut and all(digest(p)==h for p,h in protected.items()),
                "Recovery media, menu or loader changed")
    stable()
    before,after,old,new=(updated,original,UPDATED,ORIGINAL) if rollback else (original,updated,ORIGINAL,UPDATED)
    require(before | {BIN:after[BIN]}==after and before[BIN]!=after[BIN],"Expected one radio change")
    one.check(profile,before)
    require(check_jobs(usb=usb)==0 and report().get("ac_power") is True and route_present(),
            "Require verified defaults, AC and the independent adapter")
    switch_radio(profile,new/BIN,before,after[BIN],stable,backup=old/BIN)
    stable()
    one.check(profile,after)
    lease.verify_inputs(*paths)
    stable()
    print("One test radio", "restored" if rollback else "updated",
          "and read back. Work, camera, GPU, boot settings and recovery unchanged.")


def main():
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    commands=parser.add_subparsers(dest="action",required=True)
    commands.add_parser("prepare").add_argument("builds",type=Path,nargs=2,metavar="BUILD")
    for name in ("review","update","rollback"):
        commands.add_parser(name)
    args=parser.parse_args()
    lease.platform()
    one.pace.audit.checked_helpers()
    with (ORIGINAL/"config.plist").open("rb") as guard:
        fcntl.flock(guard,fcntl.LOCK_EX|fcntl.LOCK_NB)
        original=lease.inventory(ORIGINAL)
        updated=one.station_files(original)
        one.validate(ORIGINAL,original)
        if args.action=="prepare":
            return prepare(args.builds,original,updated)
        one.validate(UPDATED,updated)
        if args.action=="review":
            print("Original and revised One profiles verified. No USB access or hardware request.")
            return
        on_media(original,updated,args.action=="rollback")


if __name__=="__main__":
    try:
        main()
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
