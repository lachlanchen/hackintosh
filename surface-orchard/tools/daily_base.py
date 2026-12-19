"""Reconstruct this machine's daily boot reference without opening a boot volume."""
from hashlib import sha256
import os
from pathlib import Path
import re
import shutil
import stat
import tempfile

from check_defaults import verify_payload
from front_frame_on_mount import volumes
from normal_station import (CONFIG, OTHER, inventory_check, projection, replace_config,
                            switch, undo, verify_kit)
from review_normal_native import NAMES
from review_normal_video import (BASE, LIVE_BUNDLE, LOADERS, PREFIX, checked_source,
                                  checked_workspace, private_folder)
from stage_daily import fingerprint
from stage_native import NATIVE, TREE as USB_TREE
from update_camera_app import exchange
from usb_gpu_visibility import inventory

NAME = "daily-24G720"


def material():
    """Rebuild from pinned private inputs, never from the running trial."""
    checked_workspace()
    for folder in (BASE, LIVE_BUNDLE, NATIVE.profile):
        if folder.resolve(strict=True) != folder:
            raise ValueError("Redirected reference input")
    _, config, front, aliases = projection()
    old = BASE/"EFI/OC"
    other = {k:v for k,v in inventory(old).items() if k not in front and k not in aliases}
    if len(other) != 11 or fingerprint(other) != OTHER:
        raise ValueError("Fallback file set changed")
    sources = {}
    for name, pin in (front | other).items():
        if name == CONFIG:
            continue
        source = LIVE_BUNDLE/name[len(PREFIX):] if name.startswith(PREFIX) else old/name
        sources["EFI/OC/"+name] = checked_source(source, pin)
    for original, alias in NAMES.items():
        prefix = "Kexts/"+alias+"/"
        for name, pin in aliases.items():
            if name.startswith(prefix):
                source = NATIVE.profile/"Kexts"/original/name[len(prefix):]
                sources["EFI/OC/"+name] = checked_source(source, pin)
    for name, pin in LOADERS.items():
        if name not in sources:
            sources[name] = checked_source(BASE/name, pin)
    if len(sources) != 401:
        raise ValueError("Incomplete daily reference")
    return config, sources


def verify(root):
    """Reject extra files, links, writable contents or a different payload."""
    device = root.parent.stat().st_dev
    if root.resolve(strict=True) != root or not root.is_dir():
        raise ValueError("Invalid daily reference folder")
    files = set()
    for path in (root, *root.rglob("*")):
        info = path.lstat()
        if info.st_uid != os.getuid() or info.st_dev != device:
            raise ValueError("Unexpected daily reference ownership or volume")
        if stat.S_ISDIR(info.st_mode) and stat.S_IMODE(info.st_mode) == 0o700:
            continue
        if (not stat.S_ISREG(info.st_mode) or info.st_nlink != 1 or
                stat.S_IMODE(info.st_mode) != 0o400):
            raise ValueError("Expected private folders and read-only regular files")
        files.add(path.relative_to(root).as_posix())
    if files != verify_payload(root):
        raise ValueError("Unrecognized file outside the daily profile")


def create(private, target):
    config, sources = material()
    with tempfile.TemporaryDirectory(dir=private, prefix="review-daily-") as scratch:
        root = Path(scratch)/NAME
        root.mkdir(mode=0o700)
        for name, source in [*sources.items(), ("EFI/OC/"+CONFIG, None)]:
            relative = Path(name)
            if relative.is_absolute() or ".." in relative.parts:
                raise ValueError("Invalid daily reference path")
            path = root
            for part in relative.parts[:-1]:
                path = path/part
                path.mkdir(mode=0o700, exist_ok=True)
            with (root/relative).open("xb") as out:
                if source is None:
                    out.write(config)
                else:
                    with source.open("rb") as original:
                        shutil.copyfileobj(original, out)
                out.flush()
                os.fchmod(out.fileno(), 0o400)
        verify(root)
        if private_folder() != private or target != private/NAME:
            raise ValueError("Reference destination changed")
        exchange(root, target, exclusive=True)


def working_copy(name, *, guarded=False):
    """Keep the typing-guard USB profile and its original fallback together."""
    from stage_work import WORK, TREE as WORK_TREE

    if not re.fullmatch(r"[a-z][a-z0-9-]{0,31}",name):
        raise ValueError("Expected a short lowercase profile name, not a path")
    private = private_folder()
    target = private/("everyday-"+name)
    if target.exists() or target.is_symlink():
        raise FileExistsError("Everyday workspace already exists; nothing replaced")
    internal = private/NAME
    verify(internal)
    daily = inventory(internal)
    copies = [(internal,"internal",daily)]
    menus = {}
    for slug,profile,pin in (("native",NATIVE,USB_TREE),("work",WORK,WORK_TREE)):
        source = profile.profile
        if source.parent!=private or source.resolve(strict=True)!=source or not source.is_dir():
            raise ValueError("Expected the local "+slug+" station profile")
        files = inventory(source)
        if fingerprint(files)!=pin:
            raise ValueError("USB "+slug+" driver set changed")
        copies.append((source,"usb/SB2/"+slug,files))
        shortcut = profile.shortcut
        if shortcut!=f"if chainloader /SB2/{slug}/OpenCore.efi; then\n  boot\nfi\n".encode():
            raise ValueError("Unexpected "+slug+" shortcut")
        menus["usb/"+slug+".cfg"] = shortcut
    expected = {prefix+"/"+key:pin for _,prefix,files in copies for key,pin in files.items()}
    expected.update({key:sha256(data).hexdigest() for key,data in menus.items()})
    with tempfile.TemporaryDirectory(dir=private,prefix="review-daily-") as scratch:
        root = Path(scratch)/"profiles"
        root.mkdir(mode=0o700)
        for source, prefix, files in copies:
            dest = root/prefix
            for key in files:
                original = source/key
                if original.resolve(strict=True)!=original or not original.is_file():
                    raise ValueError("Daily input changed")
                out = dest/key
                out.parent.mkdir(parents=True,exist_ok=True)
                with original.open("rb") as src, out.open("xb") as dst:
                    shutil.copyfileobj(src,dst)
                    dst.flush()
                    os.fchmod(dst.fileno(),0o600 if key in ("EFI/OC/config.plist","config.plist") else 0o400)
        for key,data in menus.items():
            with (root/key).open("xb") as menu:
                menu.write(data)
                menu.flush()
                os.fchmod(menu.fileno(),0o400)
        verify(internal)
        if any(source.resolve(strict=True)!=source or inventory(source)!=files for source,_,files in copies):
            raise ValueError("Daily reference changed during preparation")
        if verify_payload(root/"internal") != set(daily) or inventory(root)!=expected:
            raise ValueError("Prepared daily profile changed before publication")
        if guarded:
            from normal_typing import add_guard
            template = root/"internal"
            projected = add_guard(template, internal)
            expected.update({"internal/EFI/OC/"+k:v for k,v in projected.items()})
            verify(internal)
            if inventory(root) != expected:
                raise ValueError("Guarded workspace changed before publication")
        if private_folder()!=private:
            raise ValueError("Workspace changed during preparation")
        exchange(root,target,exclusive=True)
    print("Prepared private/"+target.name+": internal/EFI/OC and usb/SB2/{work,native}.")
    if guarded:
        print("Internal candidate: 400 ms typing guard with stock input outside Darwin 24.6.0.")
    print("USB: work.cfg with typing guard, native.cfg as the original automatic fallback.")
    print("Working copies only. Check each with ./orchard daily-base --compare before review.")
    print("No boot media changed. Contains personal boot data; never publish this directory.")
    return 0


def exercise(reference):
    """Use the real recovery files, but only write inside a temporary copy."""
    private = private_folder()
    mounted = volumes()
    if not mounted or reference != private/NAME:
        raise ValueError("Require the original private reference and separate Kingston and Ubuntu volumes")
    kit = mounted[0]/"SB2"
    pin = verify_kit(kit)
    _, _, front, aliases = projection()
    with tempfile.TemporaryDirectory(dir=private, prefix="review-daily-") as folder:
        root = Path(folder)/"copy"
        shutil.copytree(reference, root, symlinks=True)
        verify(root)
        proposal = reference/"EFI/OC"/CONFIG

        def guard():
            if (root.resolve(strict=True) != root or root.stat().st_dev != private.stat().st_dev or
                    volumes() != mounted or verify_kit(kit) != pin):
                raise ValueError("Recovery inputs changed")

        guard()
        if undo.state(root, kit) != "station":
            raise ValueError("Unrecognized reference configuration")
        undo.restore(root, kit, replace_config)
        inventory_check(root, front, aliases, complete=True)

        class Interrupted(Exception):
            pass

        def interrupt():
            guard()
            if undo.state(root, kit) == "station":
                raise Interrupted()

        try:
            switch(root, kit, proposal, front, aliases, interrupt, guard, lambda: None)
        except Interrupted:
            inventory_check(root, front, aliases, complete=True)
        else:
            raise ValueError("Expected the simulated switch to be interrupted")
        switch(root, kit, proposal, front, aliases, guard, guard, lambda: None)
        verify_payload(root)
    verify(reference)
    print("Disposable copy: fallback, interrupted switch and exact daily restoration passed.")


def run(*, prepare=False, rehearse=False):
    if prepare and rehearse:
        raise ValueError("Verify or prepare the private reference before a rehearsal")
    private = private_folder()
    target = private/NAME
    if not target.is_symlink() and not target.exists():
        if not prepare:
            print("No private reference yet. Use ./orchard daily-base --prepare on the original checkout.")
            return 77
        create(private, target)
    verify(target)
    if rehearse:
        exercise(target)
    print("Verified private/daily-24G720: 401 OpenCore files and both daily loaders.")
    print("Local reference only. No boot volume, startup job or device changed. Never publish it.")
    return 0
