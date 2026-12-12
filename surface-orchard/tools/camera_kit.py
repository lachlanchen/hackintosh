"""Build a camera-only offline installer kit. No signing, upload or hardware access."""
import argparse
from hashlib import sha256
from io import BytesIO
import os
from pathlib import Path
import stat
import subprocess
import tempfile
from zipfile import ZIP_STORED, ZipFile, ZipInfo

import camera_archive as release
import camera_setup
from update_camera_app import ROOT

FOLDER = f"OrchardCameraKit-{release.BUILD}"
NAME = FOLDER + ".zip"
MODULES = ("camera_archive", "camera_runtime", "camera_setup", "front_camera_identity", "update_camera_app")
SOURCES = {"install-camera": "scripts/install-camera", "README.txt": "docs/CAMERA-KIT.txt",
           **{f"tools/{m}.py": f"tools/{m}.py" for m in MODULES}}


def committed_sources():
    """Read allowlisted blobs from one commit, never walking the developer's checkout."""
    def git(*args):
        return subprocess.check_output(["/usr/bin/git", *args], cwd=ROOT, timeout=15)
    commit = git("rev-parse", "--verify", "HEAD^{commit}").decode().strip()
    contents = {}
    for target, source in SOURCES.items():
        path = ROOT / source
        blob = git("cat-file", "blob", f"{commit}:./{source}")
        if (not blob or len(blob) > 128 * 1024 or path.resolve(strict=True) != path
                or not path.is_file() or path.read_bytes() != blob):
            raise ValueError("Require committed, unchanged source: " + source)
        contents[target] = blob
    return contents


def build(files, data):
    if set(files) != SOURCES.keys() or sha256(data).hexdigest() != camera_setup.SHA256:
        raise ValueError("Unexpected camera kit contents")
    content = {**files, release.NAME: data}
    content["SHA256SUMS"] = "".join(
        f"{sha256(value).hexdigest()}  {name}\n" for name, value in sorted(content.items())
    ).encode("ascii")
    buf = BytesIO()
    with ZipFile(buf, "w", compression=ZIP_STORED) as package:
        for name, value in sorted(content.items()):
            item = ZipInfo(f"{FOLDER}/{name}", date_time=(2026, 1, 1, 0, 0, 0))
            item.create_system = 3
            item.external_attr = (stat.S_IFREG | (0o755 if name == "install-camera" else 0o644)) << 16
            package.writestr(item, value)
    return buf.getvalue()


def package(source, directory):
    files = committed_sources()
    data = camera_setup.install_camera(source, False)
    kit = build(files, data)
    directory.mkdir(parents=True, exist_ok=True)
    output = directory / NAME
    with tempfile.TemporaryDirectory(dir=directory) as temp:
        staged = Path(temp) / NAME
        staged.write_bytes(kit)
        if staged.read_bytes() != kit:
            raise ValueError("Camera kit readback failed")
        os.link(staged, output)
    print("Camera-only kit:", output)
    print("SHA-256:", sha256(kit).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    package(args.archive.absolute(), args.directory.resolve())
