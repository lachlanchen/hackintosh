"""Verify a one-build Orchard Camera update. Installation never activates an extension."""
import argparse
import ctypes
from hashlib import sha256
import os
from pathlib import Path
import stat
import subprocess
import tempfile

from camera_runtime import EXT, STREAM_RELEASES, VIEWER, registry, release_build, verify_stream_release
from front_camera_identity import verify, verify_release

ROOT = Path(__file__).resolve().parents[1]


def inventory(root):
    """Hash complete bundles relative to open directories, never following links."""
    result = {}
    flags = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
    def walk(folder, prefix):
        for name in os.listdir(folder):
            info = os.stat(name, dir_fd=folder, follow_symlinks=False)
            is_dir = stat.S_ISDIR(info.st_mode)
            if not is_dir and not stat.S_ISREG(info.st_mode):
                raise ValueError("Unexpected non-regular file in camera application")
            fd = os.open(name, flags | (os.O_DIRECTORY if is_dir else 0), dir_fd=folder)
            try:
                if not os.path.samestat(info, os.fstat(fd)):
                    raise ValueError("Camera application changed during verification")
                if is_dir:
                    walk(fd, prefix + name + "/")
                else:
                    digest = sha256()
                    for chunk in iter(lambda: os.read(fd, 1024 * 1024), b""):
                        digest.update(chunk)
                    result[prefix + name] = digest.hexdigest()
            finally:
                os.close(fd)
    fd = os.open(root, flags | os.O_DIRECTORY)
    try:
        walk(fd, "")
    finally:
        os.close(fd)
    return result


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
    if build not in STREAM_RELEASES[:-1]:
        raise ValueError("Require an existing supported predecessor, no downgrade or reinstall")
    return STREAM_RELEASES[STREAM_RELEASES.index(build) + 1]


def check_destination():
    parent = VIEWER.parent
    if parent.resolve(strict=True) != parent or not os.access(parent, os.W_OK | os.X_OK):
        raise ValueError("Require a writable Applications directory without symlinks")
    idle()


def backup_root(*, create):
    root = ROOT / "private"
    if root.is_symlink():
        raise ValueError("Cannot use a backup directory symlink")
    if create:
        root.mkdir(mode=0o700, exist_ok=True)
    directory = root if create or root.exists() else ROOT
    if (directory.resolve(strict=True) != directory or not directory.is_dir()
            or directory.stat().st_dev != VIEWER.stat().st_dev
            or not os.access(directory, os.W_OK | os.X_OK)
            or (directory == root and (root.stat().st_uid != os.getuid()
                                       or root.stat().st_mode & 0o077))):
        raise ValueError("Require a writable private backup directory on the application volume")
    return root


def install(source, apply, *, release=None, preflight=False, guard=None):
    if preflight and apply:
        raise ValueError("Preflight cannot install")
    if os.getuid() == 0 or subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"],
                                                   text=True).strip() != "24G720":
        raise ValueError("Use the recorded desktop on 24G720 without sudo")
    previous = release_build(EXT)
    target = upgrade_from(previous)
    if release is not None:
        if release != STREAM_RELEASES[-1]:
            raise ValueError("Unsupported full-release upgrade")
        target = release
    team = verify_stream_release((previous,))
    old = check(VIEWER, team, previous)
    new = check(source, team, target)
    if not apply and not preflight:
        print("Verified both releases. No changes.")
        return
    check_destination()
    root = backup_root(create=apply)
    if preflight:
        if guard is not None:
            guard()
        print(f"Ready to upgrade build {previous} to {target}. No changes.")
        return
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
    if guard is not None:
        guard()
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
