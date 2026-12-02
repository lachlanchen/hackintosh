"""Run the two fixed camera modes and GPU checks together, only on the reviewed trial."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from orchard_postboot import ROOT, report, run


def loaded_uuid(text, bundle):
    ids=re.findall(r"\b"+re.escape(bundle)+r"\s+\([^)]*\)\s+([0-9A-Fa-f-]{36})",text)
    return ids[0].upper() if len(ids)==1 else None


def ready(loaded, observed, expected_uuid):
    return (bool(expected_uuid) and
            loaded_uuid(loaded,"art.lazying.driver.OrchardFrontFrame")==expected_uuid and
            observed["macos_build"]=="24G720" and observed["intel_accelerator_attached"] and
            observed["ac_power"] and observed["front_camera_trial"].get("test_frame")=="idle")


def call(args):
    try:
        proc=subprocess.run(args,capture_output=True,text=True,timeout=45)
    except subprocess.TimeoutExpired:
        return {"exit":124,"message":"test timed out; hardware state unconfirmed"}
    return {"exit":proc.returncode,"message":(proc.stdout+proc.stderr).strip()[:500]}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--test",action="store_true",help="explicit opt-in after checking the physical display")
    a=p.parse_args()
    if os.getuid()==0: raise SystemExit("Run as the desktop user")
    state=report()
    binary=ROOT/"private/camera-batch/Kexts/OrchardFrontFrame.kext/Contents/MacOS/OrchardFrontFrame"
    uuid=run("xcrun","dwarfdump","--uuid",str(binary)).decode().split()[1].upper()
    passed=ready(run("/usr/bin/kmutil","showloaded","--list-only").decode(),state,uuid)
    record={"observations":state,"ready":passed}
    if not a.test or not passed:
        print(json.dumps(record,indent=2))
        return 0 if not a.test else 77
    cmd=["/usr/bin/caffeinate","-is","/usr/bin/sudo","-n",str(ROOT/"build/camera/front-frame")]
    first=record["binned"]=call(cmd+["--probe"])
    # Retry only a clean no-frame/flat-image result, never an uncertain teardown.
    def clean_miss(r):
        return r["exit"]==1 and r["message"] in ("no full frame in burst","complete frame, uniform colour profile")
    if clean_miss(first):
        record["unbinned"]=call(cmd+["--crop"])
    last=record.get("unbinned",first)
    if state["gpu_aperture"]["silicon_verified"] and (last["exit"]==0 or clean_miss(last)):
        record["cuda"]=call([sys.executable,str(ROOT/"gpu/cuda_pascal.py"),"--cubin"])
    record["after"]=report()
    with tempfile.NamedTemporaryFile("w",dir=ROOT/"private",delete=False) as f:
        json.dump(record,f,indent=2)
    os.replace(f.name,ROOT/"private/last-camera-gpu-batch.json")
    print(json.dumps(record,indent=2))
    return 0 if last["exit"]==0 and record.get("cuda",{}).get("exit")==0 else 1


if __name__=="__main__":
    raise SystemExit(main())
