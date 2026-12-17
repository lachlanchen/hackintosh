"""Keep automatic station startup and dual video with the reviewed Type Cover guard."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

from check_defaults import check as check_jobs
from check_restart import check_picker
from fusion_state import require
from stage_daily import add_profile, fingerprint
from stage_front_id import Trial
import stage_lease_all as lease
import stage_native as native
from stage_receipt_all import ALL, HID, SIGNED, cover
from update_camera_app import exchange
from usb_gpu_visibility import inventory


WORK = Trial("work", native.NATIVE.driver, "Automatic station, dual RGB and typing guard", "-1")
TREE = "f397181f314336dbdc329fcd832b730cc398bf26889e8cf8483ba9390f1252a2"


def project(encoded, original):
    """Build on the proven station, never on a manual or mapped configuration."""
    require(len(original)==385 and fingerprint(original)==native.TREE and
            sha256(encoded).hexdigest()==original.get("config.plist"), "Changed native reference")
    data=cover.variant(encoded)
    check_picker(plistlib.loads(data))
    files=original | {HID+"/"+key:value for key,value in SIGNED.items()} | {
        "config.plist":sha256(data).hexdigest()}
    require(len(files)==388 and fingerprint(files)==TREE and
            {name for name,pin in original.items() if files[name]!=pin}=={"config.plist"},
            "Expected only the signed input driver and its exact OpenCore selection")
    return files,data


def manifest():
    encoded,files=native.expected()
    native.check(native.NATIVE.profile,files)
    require(inventory(ALL.profile/HID)==SIGNED, "Different signed Type Cover input")
    return project(encoded,files)


def verify(folder, files):
    require(folder.resolve(strict=True)==folder and fingerprint(files)==TREE and inventory(folder)==files,
            "Unexpected work profile")
    native.check(folder,files)
    subprocess.run(["/usr/bin/codesign","--verify","--strict",folder/HID],
                   check=True,timeout=30,capture_output=True)
    require(inventory(folder)==files, "Profile changed during checks")


def prepare(files, data):
    target=WORK.profile
    require(not target.is_symlink(), "Refuse linked work profile")
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest=Path(tmp)/"OC"
            shutil.copytree(native.NATIVE.profile,dest,symlinks=True,copy_function=shutil.copyfile)
            cfg=dest/"config.plist"
            require(fingerprint(inventory(dest))==native.TREE and cfg.resolve(strict=True)==cfg,
                    "Changed station copy")
            shutil.copytree(ALL.profile/HID,dest/HID,symlinks=True,copy_function=shutil.copyfile)
            cfg.write_bytes(data)
            verify(dest,files)
            exchange(dest,target,exclusive=True)
    verify(target,files)


def media(files, publish=False):
    # Do not assume the internal and external Ubuntu volumes retained their names.
    mounted=lease.old.detected_paths()
    identity=lease.base.mounted_identity(mounted)
    usb=mounted[0]
    previous,config=lease.manifest()
    extended,_=lease.pmu_manifest(previous,config)
    lease.media(previous,False,extended=extended)
    require(lease.base.mounted_identity(mounted)==identity, "Volume identity changed")
    if publish:
        require(check_jobs()==0, "Daily startup checks failed")
        add_profile(*mounted,WORK,files,verify)
        lease.media(previous,False,extended=extended)
    lease.checked_entry(usb,WORK,files,verify)
    require(lease.base.mounted_identity(mounted)==identity, "Volume changed during readback")
    print("Verified work.cfg: 388 files. Automatic station, dual RGB and typing guard.")
    print("USB needs AC, independent en1 and prompt login. No GTX, IR or peer experiment.")


def main(action):
    require(cover.checked_workspace()==WORK.profile.parent and
            subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"]).strip()==b"24G720",
            "Use the recorded 24G720 desktop")
    cover.checked_source(cover.VALIDATOR,cover.VALIDATOR_SHA)
    files,data=manifest()
    if action=="prepare":
        prepare(files,data)
    else:
        verify(WORK.profile,files)
    require(manifest()==(files,data), "Station or typing reference changed")
    if action in ("check","publish"):
        media(files,publish=action=="publish")
    else:
        print("Private work.cfg inputs verified. No boot media or installed job changed.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    parser.add_argument("action",choices=("prepare","review","check","publish"))
    try:
        main(parser.parse_args().action)
    except (OSError,KeyError,TypeError,ValueError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
