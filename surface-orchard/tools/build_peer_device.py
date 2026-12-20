"""Private SB2 peer candidate, never install, request power or write boot media."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import tempfile
from uuid import UUID

from check_peer_final import BASE, ROOT, check, finish, regular, require, reviewed, uuid
from native_layout import Image
from verify_native_imports import check_personalities, verify

SOURCE_INFO = "f2bd080413936c2798f4c7751071829dc0b2157a78b94a0249c5ba426103ac45"
POLICY = dict(mapped=True,clock=True,fusion=True,roles=True)


def personality(original):
    require(sha256(original).hexdigest()==SOURCE_INFO, "Unconfirmed Dock personality")
    info=plistlib.loads(original)
    check_personalities(info,**POLICY)
    for p in info["IOKitPersonalities"].values():
        p["IOPropertyMatch"]["orchard,peer-home"]=b"\x01"
    check_personalities(info,peer=True,**POLICY)
    return plistlib.dumps(info)


def build(source,reference,audit,threads,*,private_station=False):
    _,board=reviewed(source,audit)
    parent=ROOT/"build"
    require(board.kind=="dock" and parent.resolve(strict=True)==parent and
            os.getuid()==os.geteuid()!=0, "Use the local, unprivileged Dock checkout")
    info=personality(regular(board.root/BASE/"Info.plist"))
    with tempfile.TemporaryDirectory(dir=parent,prefix="peer-private.") as tmp:
        path=Path(tmp)
        check(source,reference,path,threads=threads,slow_host=True,board_source=audit,device=True,
              private_station=private_station)
        binary=finish(source,board,path,device=True)
        bundle=path/"MarvellW8897Kext.kext"
        dest=bundle/"Contents/MacOS/MarvellW8897Kext"
        dest.parent.mkdir(parents=True)
        with (bundle/"Contents/Info.plist").open("xb") as output:
            output.write(info)
        with dest.open("xb") as output:
            output.write(binary)
        dest.chmod(0o700)
        require(verify(bundle,peer=True,**POLICY)==1082 and regular(dest)==binary
                and regular(bundle/"Contents/Info.plist")==info, "Changed bundle or unresolved dependencies")
        print("Peer marker plist:",sha256(info).hexdigest())
        print("Peer build UUID:",str(UUID(bytes=uuid(Image(dest,11)))).upper())
        out=Path(tempfile.mkdtemp(dir=parent,prefix="peer-device."))
        bundle.rename(out/bundle.name)
        print("Private candidate:",out.name,"No driver loaded or boot change.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    for name in ("fusion","reference","dock"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--thread-sanitizer",action="store_true")
    parser.add_argument("--private-station",action="store_true",
                        help="Use paired station SET/GET evidence for the first peer address observation")
    opts=parser.parse_args()
    build(*(p.resolve(strict=True) for p in (opts.fusion,opts.reference,opts.dock)),opts.thread_sanitizer,
          private_station=opts.private_station)
