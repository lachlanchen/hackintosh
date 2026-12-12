"""The exact app-only file list and reader, with no signing or packaging operations."""
from hashlib import sha256
from io import BytesIO
import stat
from zipfile import ZipFile

from camera_runtime import EXT, STREAM_RELEASES, VIEWER

BUILD = STREAM_RELEASES[-1]
NAME = f"OrchardCamera-{BUILD}.zip"
MAX_BYTES = 32 * 1024 * 1024
EXT_PATH = EXT.relative_to(VIEWER)
SHARED = {"Info.plist", "embedded.provisionprofile", "_CodeSignature/CodeResources"}
HOST = SHARED | {"PkgInfo", "CodeResources", "Resources/OrchardCamera.icns", "MacOS/OrchardCameraViewer"}
FILES = ({"Contents/" + item for item in HOST} |
         {f"{EXT_PATH.as_posix()}/Contents/{item}" for item in SHARED | {"MacOS/OrchardFrontExtension"}})


def unpack(data, parent, expected):
    """Extract only the exact release, into a new bundle in a private staging directory."""
    if len(data) > MAX_BYTES or sha256(data).hexdigest() != expected:
        raise ValueError("Release checksum mismatch")
    root = parent / VIEWER.name
    with ZipFile(BytesIO(data)) as package:
        paths = {f"{VIEWER.name}/{p}" for p in FILES}
        if len(package.infolist()) != len(paths) or set(package.namelist()) != paths:
            raise ValueError("Unexpected archive member")
        if sum(x.file_size for x in package.infolist()) > MAX_BYTES:
            raise ValueError("Release is too large")
        root.mkdir(mode=0o755)
        for entry in package.infolist():
            if not stat.S_ISREG(entry.external_attr >> 16) or not entry.file_size:
                raise ValueError("Only nonempty regular files allowed")
            path = parent / entry.filename
            path.parent.mkdir(mode=0o755, parents=True, exist_ok=True)
            with path.open("xb") as stream:
                stream.write(package.read(entry))
            path.chmod(0o755 if "/MacOS/" in entry.filename else 0o644)
    return root
