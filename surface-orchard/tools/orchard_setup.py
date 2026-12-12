"""Check Surface Orchard devices or update the camera app or menu. No boot changes."""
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

import camera_release as release
import audio_status
from check_restart import camera_state
from orchard_postboot import report
import surface_orchard
import update_camera_app as update
import update_menu

SHA256 = "16df0cc4b2b0355c8dc18ab0ecd40571935fad11a9e5a8c29bcb25a7fc4e70f4"
ARCHIVED = {"8d2fa7552009d1a5e209dda940a149b5588a839ea2320438571afca18f6fc3ea": "8"}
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


def install_camera(path, apply, *, preflight=False):
    if preflight and apply:
        raise ValueError("Preflight cannot install")
    if os.getuid() == 0 or platform.system() != "Darwin" or platform.machine() != "x86_64":
        raise ValueError("Use the Intel macOS desktop without sudo")
    if apply or preflight:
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
            return
        if update.VIEWER.is_symlink():
            raise ValueError("Cannot replace an application symlink")
        if not update.VIEWER.exists():
            first_install(app, team, files, preflight=preflight)
        elif update.release_build(update.EXT) == release.BUILD:
            if update.check(update.VIEWER, team, release.BUILD) != files:
                raise ValueError("Installed app differs at the same build number")
            print("Matching app already installed. No changes.")
        else:
            require_camera(report())
            update.install(app, apply, release=release.BUILD, preflight=preflight)
    if preflight:
        return
    print("Open /Applications/Orchard Camera.app and choose Enable Surface Cameras if not yet active.")
    print("Check with ./orchard cameras. No preview, EFI edit, driver load or reboot.")


def main(argv=None):
    p = argparse.ArgumentParser(prog="./orchard", description=__doc__)
    commands = p.add_subparsers(dest="action")
    checks = {"doctor": [], "cameras": ["--check-cameras"], "startup": ["--check-startup"],
              "gpu": ["--check-gpu"], "airdrop": ["--check-airdrop"]}
    for action in checks:
        commands.add_parser(action, help=f"read-only {action} checks")
    commands.add_parser("audio", help="Bluetooth and audio output counts without peer identifiers")
    commands.add_parser("install-menu", help="build, test and stage an existing Orchard menu for next login")
    station = commands.add_parser("verify-station", help="verify a locally built native Wi-Fi trial without loading it")
    station.add_argument("bundle", type=Path)
    video = commands.add_parser("check-video-boot", help="compare Kingston video.cfg and current drivers")
    video.add_argument("kingston", type=Path)
    video.add_argument("installed_ubuntu", type=Path)
    for action, description in (
        ("verify-camera", "verify a notarized camera ZIP without checking local drivers"),
        ("install-camera", "install or update the camera app; use --check to test readiness only"),
    ):
        cmd = commands.add_parser(action, help=description, description=description)
        cmd.add_argument("archive", type=Path, nargs="?",
                         help=f"{release.NAME} (default: build/releases, then Downloads)")
        if action == "install-camera":
            cmd.add_argument("--check", action="store_true",
                             help="check the archive, idle driver and installation prerequisites without installing")
    args = p.parse_args(argv)
    if args.action == "verify-station":
        from stage_station import verify_build
        verify_build(args.bundle.absolute())
        return 0
    if args.action == "audio":
        audio_status.observe()
        return 0
    if args.action == "install-menu":
        update_menu.build_and_stage()
        return 0
    if args.action == "check-video-boot":
        return surface_orchard.main(["--check-video-boot", str(args.kingston), str(args.installed_ubuntu)])
    if args.action is None or args.action in checks:
        return surface_orchard.main(checks[args.action or "doctor"])
    local = update.ROOT/"build"/"releases"/release.NAME
    package = args.archive or (local if local.exists() else Path.home()/"Downloads"/release.NAME)
    preflight = args.action == "install-camera" and args.check
    install_camera(package, args.action == "install-camera" and not preflight, preflight=preflight)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (ValueError, OSError, BadZipFile, plistlib.InvalidFileException, subprocess.SubprocessError) as exc:
        raise SystemExit("Surface Orchard: " + str(exc))
