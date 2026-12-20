"""Stage an optional read-only ROM cache check outside every boot profile."""
import argparse
from contextlib import contextmanager
from hashlib import sha256
import os
from pathlib import Path
import stat
import subprocess

import check_gp106_cache as cache
from fusion_state import require

PINS = {"cache.efi": (20992, cache.APP_HASH),
        "check": (175, "3b502fb83fd3b452d30b6ee3c8533db3aa77a37172d0c9aaf8ab06a4a8c68ff0")}


def verified_app(builds, pin):
    root = cache.ROOT / "build"
    require(len(builds) == 2 and root.resolve(strict=True) == root, "Need two independent local builds")
    apps = []
    seen = set()
    for source in builds:
        path = source.absolute()
        require(path.resolve(strict=True) == path and path.name == "Cache.efi" and
                path.parent.parent == root and path.parent.name.startswith("gp106-app."),
                "Expected the individual --keep outputs")
        info = path.stat()
        require(stat.S_ISREG(info.st_mode) and info.st_uid == os.getuid() and info.st_nlink == 1 and
                info.st_size == pin[0] and info.st_dev == root.stat().st_dev and
                info.st_ino not in seen, "Need two distinct ordinary build files")
        seen.add(info.st_ino)
        data = path.read_bytes()
        cache.verify(data)
        apps.append(data)
    require(apps[0] == apps[1] and sha256(apps[0]).hexdigest() == pin[1], "Unconfirmed EFI builds")
    return apps[0]


def payloads(builds):
    return {"cache.efi": verified_app(builds, PINS["cache.efi"]), "check": cache.CLOCK_CHECK}


def verify_bytes(name, data):
    require((len(data), sha256(data).hexdigest()) == PINS[name], "Unreviewed file: " + name)


@contextmanager
def folder(name, device, parent=None):
    fd = os.open(name, os.O_DIRECTORY | os.O_RDONLY | os.O_NOFOLLOW, dir_fd=parent)
    try:
        require(os.fstat(fd).st_dev == device, "Unexpected filesystem")
        yield fd
    finally:
        os.close(fd)


def read_pair(fd, device):
    require(set(os.listdir(fd)) == set(PINS), "Unexpected or incomplete GPU check folder")
    for name, (size, _) in PINS.items():
        source = os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK, dir_fd=fd)
        with os.fdopen(source, "rb") as stream:
            s = os.fstat(source)
            require(stat.S_ISREG(s.st_mode) and s.st_dev == device and s.st_size == size,
                    "Unexpected cache check file")
            verify_bytes(name, stream.read(size + 1))


def inspect(usb, device):
    with folder(usb, device) as root, folder("gpu", device, root) as fd:
        read_pair(fd, device)


def add(usb, device, files, unchanged):
    require(set(files) == set(PINS), "Need only the two reviewed files")
    for name in PINS:
        verify_bytes(name, files[name])
    unchanged()
    with folder(usb, device) as root:
        # A partial check must never replace a boot path. Create the
        # executable first and the manually invoked GRUB command last.
        os.mkdir("gpu", mode=0o700, dir_fd=root)
        with folder("gpu", device, root) as fd:
            for name in PINS:
                unchanged()
                out = os.open(name, os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW,
                              0o600, dir_fd=fd)
                with os.fdopen(out, "wb") as stream:
                    require(stream.write(files[name]) == PINS[name][0], "Incomplete file")
                    stream.flush()
                    os.fsync(out)
            read_pair(fd, device)
    subprocess.run(["/bin/sync"], check=True, timeout=90)
    unchanged()
    inspect(usb, device)


def stage(builds):
    from check_defaults import check_usb
    from stage_sync import CLOCK, check_clock, lease
    from usb_gpu_visibility import verify_inputs

    require(os.getuid() and os.geteuid(), "Run unprivileged as the desktop user")
    files = payloads(builds) if builds else None
    lease.platform()
    mounts = lease.old.detected_paths()
    ids = lease.base.mounted_identity(mounts)
    usb = mounts[0]
    device = ids[0][0]
    require(ids[0][1] and ids[1][1], "Missing volume identity")
    original = lease.inventory(CLOCK.profile)
    check_clock(CLOCK.profile, original)
    recovery = verify_inputs(*mounts)[1]
    check_usb(usb)

    def unchanged():
        require(lease.base.mounted_identity(mounts) == ids, "Recovery media changed")
        lease.checked_entry(usb, CLOCK, original, check_clock)

    unchanged()
    if files is not None:
        add(usb, device, files, unchanged)
    inspect(usb, device)
    require(verify_inputs(*mounts)[1] == recovery, "Recovery files changed")
    check_usb(usb)
    unchanged()
    print("Optional configfile /gpu/check verified. No changes to clock.cfg or any default.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("publish").add_argument("builds", nargs=2, type=Path)
    sub.add_parser("check")
    args = parser.parse_args()
    stage(args.builds if args.action == "publish" else None)
