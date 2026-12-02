"""One-shot, unprivileged publisher for the reviewed front-frame USB trial."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile

from prepare_live_check import disk
from stage_front_id import BURST, ROOT, publish, stage

LABEL = "art.lazying.surface-orchard.stage-front-burst"
AGENT = Path.home()/"Library/LaunchAgents"/(LABEL+".plist")
RECORD = ROOT/"private/front-burst-usb-status.json"


def fingerprint(files):
    return hashlib.sha256(json.dumps(files, sort_keys=True).encode()).hexdigest()


def volumes():
    listing = plistlib.loads(subprocess.check_output(["diskutil","list","-plist","physical"]))
    usb, installed = [], []
    for item in listing["AllDisksAndPartitions"]:
        for row in [item, *item.get("Partitions",[])]:
            if row.get("VolumeName","").casefold() != "ubuntu":
                continue
            info = disk(row["DeviceIdentifier"])
            path = Path(info.get("MountPoint") or "/")
            if path == Path("/") or path.stat().st_dev != os.stat(info["DeviceNode"]).st_rdev:
                continue
            if info.get("FilesystemType")=="msdos" and info.get("BusProtocol")=="USB":
                if disk(info["ParentWholeDisk"]).get("MediaName")=="DataTraveler 3.0": usb.append(path)
            elif info.get("FilesystemType")=="ufsd_ExtFS" and info.get("Internal") is True:
                installed.append(path)
    return (usb[0],installed[0]) if len(usb)==len(installed)==1 else None


def report(status, pin):
    with tempfile.NamedTemporaryFile("w", dir=RECORD.parent, delete=False) as f:
        json.dump(dict(status=status, profile_sha256=pin),f)
    os.replace(f.name, RECORD)


def main():
    p=argparse.ArgumentParser(description=__doc__)
    g=p.add_mutually_exclusive_group(required=True)
    g.add_argument("--arm",action="store_true")
    g.add_argument("--run",metavar="PROFILE_SHA256")
    a=p.parse_args()
    if not os.getuid(): raise ValueError("Run as the desktop user")
    if a.arm:
        pin=fingerprint(stage(BURST))
        job=dict(Label=LABEL,ProgramArguments=[sys.executable,str(Path(__file__).resolve()),"--run",pin],
                 StartOnMount=True,RunAtLoad=True,ProcessType="Background")
        if AGENT.exists():
            if AGENT.is_symlink() or plistlib.loads(AGENT.read_bytes())!=job:
                raise ValueError("Another job is present; refusing to replace it")
        else:
            with AGENT.open("xb") as f: plistlib.dump(job,f)
        domain=f"gui/{os.getuid()}"
        if subprocess.run(["launchctl","print",domain+"/"+LABEL],capture_output=True).returncode:
            subprocess.run(["launchctl","bootstrap",domain,str(AGENT)],check=True)
        return
    if RECORD.exists():
        prev=json.loads(RECORD.read_text())
        if prev.get("status")=="verified" and prev.get("profile_sha256")==a.run: return
    paths=volumes()
    if not paths:
        report("waiting for separate mounted Kingston and recovery volumes",a.run)
        return
    try:
        expected=stage(BURST)
        if fingerprint(expected)!=a.run: raise ValueError("Reviewed profile changed")
        publish(*paths,expected,BURST)
    except Exception:
        report("verification failed; do not boot front-frame",a.run)
        raise
    report("verified",a.run)
    subprocess.run(["/usr/bin/osascript","-e",
        'display notification "Kingston verified. The optional front-burst.cfg trial is ready." with title "Orchard Camera"'],
        check=False,timeout=10)
    # Stop future logins from loading this job; subsequent mount notifications
    # in this login do nothing once the matching success record exists.
    if not AGENT.is_symlink() and AGENT.exists():
        argv=plistlib.loads(AGENT.read_bytes()).get("ProgramArguments",[])
        if argv==[sys.executable,str(Path(__file__).resolve()),"--run",a.run]: AGENT.unlink()


if __name__=="__main__":
    main()
