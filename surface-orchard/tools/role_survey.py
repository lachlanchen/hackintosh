"""Add a read-only firmware role survey to a fresh, isolated station build."""
from hashlib import sha256
from pathlib import Path
import plistlib
import shutil
import subprocess

from verify_native_imports import check_personalities

ROOT=Path(__file__).resolve().parents[1]
MLAN=Path("nxp-mwifiex/mlan")
HOST=Path("Contents/MacOS/MarvellW8897MlanHost.cpp")
INFO=Path("Contents/info.plist")
INPUTS=[INFO,HOST,Path("orchard/NativeGate.inc"),Path("scripts/build_mlan_core.sh")]
INPUTS+=[MLAN/name for name in ("StationObserve.h","StationTimebase.h","PeerAddress.h",
    "PeerCommand.h","mlan_decl.h","mlan_main.h",
    *("mlan_"+s+".c" for s in "init shim cmdevt pcie join txrx sta_event sta_cmdresp".split()))]
REFERENCE="9d2f277056952356e18c4faa81c22753ea6e63b5731b4dc9ff1bd4c9891550c4"
PATCHES=("roles","peer-rx","peer-ports","peer-association","peer-profile","peer-startup","roles-host")
HEADERS=("PeerEvents","PeerProfile","PeerLifetime","PeerStartup","PeerSecondaryHost",
         "PeerQueue","PeerSecondary","RoleMode","RoleLink","RoleSurvey")


def fingerprint(source):
    h=sha256()
    for p in sorted(INPUTS):
        path=source/p
        if path.resolve(strict=True)!=path or not path.is_file():
            raise ValueError("Unexpected source path")
        h.update(str(p).encode()+b"\0"+sha256(path.read_bytes()).digest())
    return h.hexdigest()


def stage(source):
    if (source.resolve(strict=True)!=source or source.parent!=ROOT/"build" or
            not source.name.startswith("marvell.") or (source/"build/xcode").exists() or
            fingerprint(source)!=REFERENCE):
        raise ValueError("Expected a fresh, exact receipt station build")
    info=plistlib.loads((source/INFO).read_bytes())
    check_personalities(info,mapped=True,clock=True,fusion=True)
    for name in (*[s+".h" for s in HEADERS],"RoleOwner.inc"):
        target=source/MLAN/name
        with (ROOT/"radio/peer"/name).open("rb") as src,target.open("xb") as dst:
            shutil.copyfileobj(src,dst)
    for patch in PATCHES:
        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials"/(patch+".patch")],
                       cwd=source,check=True,stdin=subprocess.DEVNULL,timeout=10)
    for match in info["IOKitPersonalities"].values():
        match["IOPropertyMatch"]["orchard,station-roles"]=b"\1"
    check_personalities(info,mapped=True,clock=True,fusion=True,roles=True)
    (source/INFO).write_bytes(plistlib.dumps(info,sort_keys=False))


if __name__=="__main__":
    import sys
    if len(sys.argv)!=2:
        raise SystemExit("Use scripts/build_marvell.sh native-board-roles")
    stage(Path(sys.argv[1]).absolute())
