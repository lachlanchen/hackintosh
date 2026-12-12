"""Verify a one-build Orchard Camera update. Installation never activates an extension."""
import argparse
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile

from front_camera_identity import verify, verify_release
from normal_camera_warmup import EXT, ROOT, release_build, verify_stream_release
from orchard_postboot import VIEWER, registry
from usb_gpu_visibility import inventory


def check(app, team, build):
    if app.name != VIEWER.name or app.resolve(strict=True) != app:
        raise ValueError("Require the original app bundle without symlinks")
    files = inventory(app)
    extension = app / EXT.relative_to(VIEWER)
    if release_build(extension) != build or verify(extension) != team:
        raise ValueError("Different build or signing team")
    verify_release(extension, team)
    subprocess.run(["/usr/bin/syspolicy_check", "distribution", app], check=True, timeout=90)
    return files


def idle():
    viewer = subprocess.run(["/usr/bin/pgrep", "-f", r"^/.*/Contents/MacOS/OrchardCameraViewer([[:space:]]|$)"],
                            capture_output=True, timeout=5)
    if viewer.returncode != 1 or registry("-c", "OrchardFrontVideoClient", 1):
        raise ValueError("Quit Orchard Camera and stop all camera clients first")


def exchange(left, right, *, exclusive=False):
    rename = ctypes.CDLL(None, use_errno=True).renamex_np
    rename.argtypes = (ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint)
    rename.restype = ctypes.c_int
    if rename(os.fsencode(left), os.fsencode(right), 4 if exclusive else 2):  # RENAME_EXCL / RENAME_SWAP
        error = ctypes.get_errno()
        raise OSError(error, os.strerror(error))


def upgrade_from(build):
    targets = {"4": "5", "5": "6", "6": "7", "7": "8"}
    if build not in targets:
        raise ValueError("Require an existing supported predecessor, no downgrade or reinstall")
    return targets[build]


def install(source, apply, *, release=None):
    if os.getuid() == 0 or subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"],
                                                   text=True).strip() != "24G720":
        raise ValueError("Use the recorded desktop on 24G720 without sudo")
    previous = release_build(EXT)
    target = upgrade_from(previous)
    if release is not None:
        if release != "8" or previous not in ("4", "5", "6", "7"):
            raise ValueError("Unsupported full-release upgrade")
        target = release
    team = verify_stream_release((previous,))
    old = check(VIEWER, team, previous)
    new = check(source, team, target)
    if not apply:
        print("Verified both releases. No changes.")
        return
    idle()
    root = ROOT / "private"
    if (root.resolve(strict=True) != root or root.stat().st_uid != os.getuid()
            or root.stat().st_mode & 0o077 or root.stat().st_dev != VIEWER.stat().st_dev):
        raise ValueError("Require a private backup directory on the application volume")
    dest = Path(tempfile.mkdtemp(dir=root, prefix=f"camera-{previous}-"))
    archive = dest / f"OrchardCamera{previous}.zip"
    stage = dest / VIEWER.name
    def ditto(*args):
        subprocess.run(["/usr/bin/ditto", *args], check=True, timeout=90)
    ditto("-c", "-k", "--sequesterRsrc", "--keepParent", VIEWER, archive)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        ditto("-x", "-k", archive, tmp)
        if check(Path(tmp)/VIEWER.name, team, previous) != old:
            raise ValueError("Rollback archive did not restore cleanly")
    ditto(source, stage)
    if check(stage, team, target) != new or inventory(VIEWER) != old:
        raise ValueError("Application changed during staging")
    if verify_stream_release((previous,)) != team:
        raise ValueError("Active extension changed during staging")
    idle()
    before, staged = VIEWER.lstat(), stage.lstat()
    exchange(VIEWER, stage)
    try:
        if (not os.path.samestat(before, stage.lstat()) or not os.path.samestat(staged, VIEWER.lstat())
                or inventory(stage) != old or check(VIEWER, team, target) != new):
            raise ValueError("Unexpected application readback")
    except BaseException:
        if not os.path.samestat(before, stage.lstat()) or not os.path.samestat(staged, VIEWER.lstat()):
            raise ValueError("Applications changed during update. Inspect the backup at " + str(dest))
        exchange(VIEWER, stage)
        raise
    print(f"Installed build {target}; previous app and rollback archive:", dest)
    print("Activation is separate. No camera was requested.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("app", type=Path)
    p.add_argument("--install", action="store_true")
    args = p.parse_args()
    install(args.app.absolute(), args.install)
