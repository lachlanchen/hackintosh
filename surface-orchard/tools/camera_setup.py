"""Check the included Orchard Camera release or explicitly install it. No boot changes."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import platform
import stat
import subprocess
import plistlib
import shutil
import tempfile
from zipfile import BadZipFile

import camera_archive as release
from camera_runtime import camera_report as report, camera_state
import update_camera_app as update

SHA256 = "afc10e7a1d51ce73b1c45b23f64fb7282b525a56444a0dac85bbac080f24698f"
ARCHIVED = {
    "8d2fa7552009d1a5e209dda940a149b5588a839ea2320438571afca18f6fc3ea": "8",
    "16df0cc4b2b0355c8dc18ab0ecd40571935fad11a9e5a8c29bcb25a7fc4e70f4": "9",
    "486d3f7ea572ff27a48bfd25f07a2bb02a88c5450408ad08fbfa829a91c82033": "10",
    "e1bda46c978afd3636e81681926fa2451ffdcd88b77dd704a5c66dce3aca3265": "11",
    "ddb4be66774f15e9dd9f684a023c4cde6ac2097eb54f20b1d88045f8faf8c6a1": "12",
    "2f70a3f68eb39ee95e384ab44a6d21015f04e83ab7c36bd922f7ed8c180b461b": "13",
    "fad9d227e2fe8740ea65867ecda09c4caecd0bf6426064c8729aa0780316eee4": "14",
}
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


def first_install(source, team, files, *, preflight=False):
    dest = update.VIEWER
    update.check_destination()
    if preflight:
        print(f"Ready for first install of build {release.BUILD}. No changes.")
        return
    with tempfile.TemporaryDirectory(dir=dest.parent, prefix=".orchard-") as folder:
        stage = Path(folder) / dest.name
        subprocess.run(["/usr/bin/ditto", source, stage], check=True, timeout=90)
        if update.check(stage, team, release.BUILD) != files:
            raise ValueError("Staged camera app differs from signed archive")
        require_camera(report())
        update.idle()
        staged = stage.lstat()
        update.exchange(stage, dest, exclusive=True)
        try:
            if (not os.path.samestat(staged, dest.lstat())
                    or update.check(dest, team, release.BUILD) != files):
                raise ValueError("Post-install verification failed; leave the extension disabled")
        except BaseException:
            # A concurrent replacement belongs to someone else. Never swap
            # it into a temporary directory that will be deleted on exit.
            if not os.path.samestat(staged, dest.lstat()) or update.inventory(dest) != files:
                raise ValueError("Application changed after install. Review it before activation.")
            # The name may also change during the rename. Recheck in a
            # private holding folder outside the automatically cleaned stage.
            holding = Path(tempfile.mkdtemp(dir=dest.parent, prefix=".orchard-review-"))
            recovered = holding / dest.name
            update.exchange(dest, recovered, exclusive=True)
            if not os.path.samestat(staged, recovered.lstat()) or update.inventory(recovered) != files:
                raise ValueError("Concurrent application change. Review the retained copy at " + str(recovered))
            shutil.rmtree(holding)
            raise


def install_camera(path, apply, *, preflight=False, independent=False):
    if preflight and apply:
        raise ValueError("Preflight cannot install")
    if os.getuid() == 0 or platform.system() != "Darwin" or platform.machine() != "x86_64":
        raise ValueError("Use the Intel macOS desktop without sudo")
    guard = None
    if independent:
        # Full checkout only, never the standalone kit or a first install.
        if not (apply or preflight) or release.BUILD != "15":
            raise ValueError("Independent update is limited to build 15")
        from independent_infrared import update_guard
        guard = update_guard()
    elif apply or preflight:
        require_camera(report())
    data, quarantine = read_package(path)
    digest = sha256(data).hexdigest()
    previous = ARCHIVED.get(digest)
    if previous and (apply or preflight):
        raise ValueError(f"Build {previous} is verification-only. Use {release.NAME} for installation.")
    build = previous or release.BUILD
    with tempfile.TemporaryDirectory() as temp:
        app = release.unpack(data, Path(temp).resolve(), digest if previous else SHA256)
        if quarantine is not None:
            subprocess.run(["/usr/bin/xattr", "-wx", QUARANTINE, quarantine.hex(), app],
                           check=True, timeout=10)
        team = update.verify(app / release.EXT_PATH)
        files = update.check(app, team, build)
        if not apply and not preflight:
            print(f"Verified build {build} digest, signed app and stapled notarization. No installation.")
            return data
        if update.VIEWER.is_symlink():
            raise ValueError("Cannot replace an application symlink")
        if not update.VIEWER.exists():
            if guard is not None:
                raise ValueError("No original viewer to upgrade")
            first_install(app, team, files, preflight=preflight)
        elif update.release_build(update.EXT) == release.BUILD:
            if guard is not None:
                guard()
            if update.check(update.VIEWER, team, release.BUILD) != files:
                raise ValueError("Installed app differs at the same build number")
            print("Matching app already installed. No changes.")
        elif guard is not None:
            guard()
            update.install(app, apply, preflight=preflight, guard=guard)
        else:
            require_camera(report())
            update.install(app, apply, release=release.BUILD, preflight=preflight)
    if preflight:
        return
    print("Open /Applications/Orchard Camera.app and choose Enable Surface Cameras if not yet active.")
    print("No preview, EFI edit, driver load or reboot.")


def main(argv=None):
    parser = argparse.ArgumentParser(prog="./install-camera", description=__doc__, allow_abbrev=False)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--check", action="store_true", help="check app and local prerequisites (default)")
    mode.add_argument("--verify", action="store_true", help="verify the app without a sensor driver")
    mode.add_argument("--install", action="store_true", help="install or update the app without activating it")
    args = parser.parse_args(argv)
    install_camera(update.ROOT / release.NAME, args.install, preflight=not (args.install or args.verify))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError, BadZipFile, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        raise SystemExit("Surface Orchard: " + str(exc))
