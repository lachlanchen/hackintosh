"""Check Surface Orchard hardware or install the pinned camera app. No boot changes."""
import argparse
import os
from pathlib import Path
import platform
import stat
import subprocess
import sys
import tempfile
from zipfile import BadZipFile

import camera_release as release
from check_restart import camera_state
from orchard_postboot import report
import surface_orchard
import update_camera_app as update

SHA256 = "8d2fa7552009d1a5e209dda940a149b5588a839ea2320438571afca18f6fc3ea"
QUARANTINE = "com.apple.quarantine"


def require_camera(data):
    if data.get("macos_build") != "24G720":
        raise ValueError("The camera package has only been qualified on 24G720")
    try:
        return camera_state(data, release.BUILD, release.BUILD)
    except ValueError as exc:
        raise ValueError("No idle, supported Orchard camera driver. Stop preview and check docs/CAMERA.md. "
                         "The app cannot install missing kernel support.") from exc


def read_package(path):
    path = path.absolute()
    if path.is_symlink() or not path.is_file():
        raise ValueError("Expected a regular file: " + str(path))
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as stream:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_size > release.MAX_BYTES:
            raise ValueError("Unexpected camera archive size or type")
        # macOS Python does not expose os.getxattr. Preserve quarantine even
        # though decompression is deliberately limited to the signed payload.
        def attributes(*args):
            return subprocess.check_output(["/usr/bin/xattr", *args, path], timeout=10)
        quarantine = None
        if QUARANTINE.encode() in attributes().splitlines():
            quarantine = bytes.fromhex(attributes("-px", QUARANTINE).decode("ascii"))
        if not os.path.samestat(info, path.lstat()):
            raise ValueError("Archive changed during verification")
        return stream.read(release.MAX_BYTES+1), quarantine


def first_install(source, team, files):
    dest = update.VIEWER
    if dest.parent.resolve(strict=True) != dest.parent:
        raise ValueError("Unexpected Applications directory")
    update.idle()
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".orchard-") as folder:
        stage = Path(folder) / dest.name
        subprocess.run(["/usr/bin/ditto", source, stage], check=True, timeout=90)
        if update.check(stage, team, release.BUILD) != files:
            raise ValueError("Staged camera app differs from signed archive")
        require_camera(report())
        update.idle()
        update.exchange(stage, dest, exclusive=True)
        if update.check(dest, team, release.BUILD) != files:
            raise ValueError("Post-install verification failed; leave the extension disabled")


def install_camera(path, apply):
    if os.getuid() == 0 or platform.system() != "Darwin" or platform.machine() != "x86_64":
        raise ValueError("Use the Intel macOS desktop without sudo")
    if apply:
        require_camera(report())
    data, quarantine = read_package(path)
    with tempfile.TemporaryDirectory() as temp:
        app = release.unpack(data, Path(temp).resolve(), SHA256)
        if quarantine is not None:
            subprocess.run(["/usr/bin/xattr", "-wx", QUARANTINE, quarantine.hex(), app],
                           check=True, timeout=10)
        team = update.verify(app / release.EXT_PATH)
        files = update.check(app, team, release.BUILD)
        if not apply:
            print("Verified release digest, signed app and stapled notarization. No installation.")
            return
        if update.VIEWER.is_symlink():
            raise ValueError("Cannot replace an application symlink")
        if not update.VIEWER.exists():
            first_install(app, team, files)
        elif update.release_build(update.EXT) == release.BUILD:
            if update.check(update.VIEWER, team, release.BUILD) != files:
                raise ValueError("Installed app differs at the same build number")
            print("Matching app already installed. No changes.")
        else:
            (update.ROOT/"private").mkdir(mode=0o700, exist_ok=True)
            require_camera(report())
            update.install(app, True, release=release.BUILD)
    print("Open /Applications/Orchard Camera.app and choose Enable Surface Cameras if not yet active.")
    print("Check with ./orchard cameras. No preview, EFI edit, driver load or reboot.")


def main():
    p = argparse.ArgumentParser(prog="./orchard", description=__doc__)
    p.add_argument("action", nargs="?", choices=["doctor", "cameras", "verify-camera", "install-camera"],
                   default="doctor")
    p.add_argument("archive", type=Path, nargs="?")
    args = p.parse_args()
    if args.action in ("doctor", "cameras"):
        if args.archive:
            p.error("an archive is only valid for verify-camera or install-camera")
        sys.argv = [p.prog] + (["--check-cameras"] if args.action == "cameras" else [])
        return surface_orchard.main()
    local = update.ROOT/"build"/"releases"/release.NAME
    package = args.archive or (local if local.exists() else Path.home()/"Downloads"/release.NAME)
    install_camera(package, args.action == "install-camera")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError, BadZipFile, subprocess.SubprocessError) as exc:
        raise SystemExit("Surface Orchard: " + str(exc))
