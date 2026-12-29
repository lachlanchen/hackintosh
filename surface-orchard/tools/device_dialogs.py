"""Reproduce the optional Relay dialogs. No prompts, hardware access or system installation."""
import os
from pathlib import Path
import stat
import subprocess
import tempfile

from fusion_state import require
from independent_devices import RELAY_UUID
from orchard_postboot import ROOT
from verify_recovery import digest

PINS = {"gtx-consent": "7aa4684bc0077b91adf0cfc26bd698a51d1beac5b8e2a34fb3bbcdc90b3e17e3",
        "peer-consent": "d52d03f3bc1c8792566d10772cc9fc51179a662356d176d527d93ae282354417"}


def peer_command(identity, *, dialog=False, wake=False, durable=False):
    args = ["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror", "-O2",
            "-Wl,-reproducible", "-DORCHARD_PEER_LATE", "-DORCHARD_PEER_STEADY",
            "-DORCHARD_PEER_RELAY", f'-DORCHARD_DESKTOP_UUID="{identity}"']
    if dialog:
        args.append("-DORCHARD_PEER_DIALOG")
    if wake:
        args.append("-DORCHARD_PEER_WAKE")
    if durable:
        require(wake, "Durable request boundaries require the retained worker")
        args.append("-DORCHARD_PEER_DURABLE")
    return [*args, "-framework", "Foundation", "-framework", "CoreGraphics",
            "-framework", "SystemConfiguration", "-framework", "IOKit", ROOT / "radio/peer/request_policy.m"]


def compile_dialogs(folder):
    from peer_start import RELAY_HELPER
    commands = {
        "gtx-consent": ["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O2",
                        "-Wl,-reproducible", ROOT / "tools/gtx_consent.c",
                        "-framework", "CoreGraphics", "-framework", "CoreFoundation"],
        "peer-consent": peer_command(RELAY_UUID, dialog=True),
        "request-peer": peer_command(RELAY_UUID),
    }
    for name, args in commands.items():
        subprocess.run([*args, "-o", folder / name], check=True, timeout=120)
    require(digest(folder / "request-peer") == RELAY_HELPER, "Original Relay client changed")
    return {name: digest(folder / name) for name in PINS}


def selected(name):
    require(name in PINS and os.getuid() == os.geteuid() != 0, "Need the desktop user and a known dialog")
    for folder in sorted((ROOT / "build").glob("consent.????????")):
        meta = folder.lstat()
        if (folder.resolve(strict=True) != folder or not stat.S_ISDIR(meta.st_mode) or
                meta.st_uid != os.getuid() or meta.st_mode & 0o077):
            continue
        path = folder / name
        if not path.is_file():
            continue
        info = path.lstat()
        if (stat.S_ISREG(info.st_mode) and info.st_uid == os.getuid() and info.st_nlink == 1 and
                not info.st_mode & 0o022 and os.access(path, os.X_OK) and digest(path) == PINS[name]):
            return path
    raise ValueError("No verified desktop helper. Build tools/device_dialogs.py first.")


def build():
    parent = ROOT / "build"
    require(os.getuid() == os.geteuid() != 0 and parent.resolve(strict=True) == parent,
            "Use the desktop account with a local build directory")
    with tempfile.TemporaryDirectory(dir=parent) as temp:
        for suffix in ("first", "second"):
            output = Path(temp) / suffix
            output.mkdir()
            require(compile_dialogs(output) == PINS, "Unexpected dialog build")
        try:
            for name in PINS:
                selected(name)
        except ValueError:
            dest = Path(tempfile.mkdtemp(dir=parent, prefix="consent."))
            for name in PINS:
                (output / name).rename(dest / name)
                selected(name)
    print("Both local dialog builds and the original Relay client matched. No prompt or hardware request.")


if __name__ == "__main__":
    build()
