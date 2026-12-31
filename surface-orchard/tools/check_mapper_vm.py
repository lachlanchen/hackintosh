"""Test the mapper trial's variable policy in a disposable x86 QEMU guest, not on the Mac."""
import argparse
import bz2
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import tempfile
import time
from uuid import UUID
import zipfile

import review_gpu_mapper as mapper
from stage_front_id import Choice, MENU_REVISIONS, WORK_MENUS

CODE = "33090cc07675baa5190d9f1e84bf5176b33bcbfa9bacac522961150cdb6dbb2a"
STORE = "5d2ac383371b408398accee7ec27c8c09ea5b74a0de0ceea6513388b15be5d1e"
VALIDATOR = "bb2be1660a286e23262c7b0bd3b517b305cdf7133715db60f47516d2c62bca43"
INITIAL = "orchard-vm-test=1 dart=0"
BOOT_NAME = "boot-args\0".encode("utf-16-le")
RECORD_OFFSET = 72 + 28  # FV header and variable-store header in the pinned OVMF template
VARIABLE_PATH = "Drivers/" + mapper.VARIABLE
OBSERVER = mapper.ROOT / "tests/oc_vm_observer.c"
GRUB_FILES = {
    "bootx64.efi": (966664, "6fe6e1bcbe6cf6baec8e056d40361ca1aa715cc04ddcc2855351de060b84350b"),
    "grubx64.efi": (2320264, "1f24ea5de841e14577a729b6dc29a6763ebffaee4f3df1d34c5408bff6e985e8"),
}


def grub_files(folder):
    """Only the two pinned Ubuntu 24.04.2 loader files. Never import a boot configuration."""
    if folder.is_symlink() or not folder.is_dir():
        raise ValueError("Expected an ordinary Ubuntu loader directory")
    files = {}
    for name, (size, digest) in GRUB_FILES.items():
        path = folder / name
        if path.is_symlink() or not path.is_file() or path.stat().st_size != size:
            raise ValueError("Unexpected Ubuntu loader file")
        with path.open("rb") as source:
            data = source.read(size + 1)
        if len(data) != size or sha256(data).hexdigest() != digest:
            raise ValueError("Ubuntu loader digest mismatch")
        files["EFI/BOOT/" + name] = data
    return files


def boot_record():
    data = INITIAL.encode("ascii") + b"\0"
    header = struct.pack("<HBBIQ16sIII16s", 0x55aa, 0x3f, 0, 7, 0, bytes(16), 0,
                         len(BOOT_NAME), len(data), UUID(mapper.APPLE).bytes_le)
    return header + BOOT_NAME + data


def seeded(blank):
    """Insert one synthetic authenticated-store record in the exact empty OVMF template."""
    if sha256(blank).hexdigest() != STORE:
        raise ValueError("Unexpected virtual variable template")
    record = boot_record()
    end = RECORD_OFFSET + len(record)
    if blank[RECORD_OFFSET:end] != b"\xff" * len(record):
        raise ValueError("OVMF store is not empty")
    return blank[:RECORD_OFFSET] + record + blank[end:]


def retained(store, size):
    # Check the raw record, including state, and reject a second name even
    # if GetVariable would still return the expected value on a later boot.
    return (len(store) == size and store.startswith(boot_record(), RECORD_OFFSET) and
            store.count(BOOT_NAME) == 1)


def driver(path, early):
    return dict(Arguments="", Comment="Virtual fixture", Enabled=True, LoadEarly=early, Path=path)


def profile(sample, emulate, *, daily_host=False):
    """No machine EFI, identifiers, ACPI tables, hardware drivers or installed OS."""
    p = plistlib.loads(sample)
    # Omit three vendor-only sample keys unknown to stock ocvalidate.
    for group in ("ACPI", "Booter"):
        if p[group]["Quirks"].pop("EnableForAll") is not False:
            raise ValueError("Unexpected Mod defaults")
    if p["Misc"]["Boot"].pop("SkipCustomEntryCheck") is not True:
        raise ValueError("Unexpected picker default")
    for group, fields in (("ACPI", ("Add", "Delete", "Patch")), ("Booter", ("MmioWhitelist", "Patch")),
                          ("Kernel", ("Add", "Block", "Force", "Patch")),
                          ("Misc", ("BlessOverride", "Entries", "Tools"))):
        for field in fields:
            p[group][field] = []
    p["DeviceProperties"] = {"Add": {}, "Delete": {}}
    p["PlatformInfo"].update(UpdateDataHub=False, UpdateNVRAM=False, UpdateSMBIOS=False)
    p["Misc"]["Security"].update(Vault="Optional", SecureBootModel="Disabled")
    p["Misc"]["Debug"].update(Target=0, SysReport=False)
    p["UEFI"]["Drivers"] = [driver("OpenRuntime.efi", False)]
    p["NVRAM"] = dict(Add={mapper.APPLE: {"boot-args": INITIAL}}, Delete={}, LegacySchema={},
                      LegacyOverwrite=False, WriteFlash=True)
    mapper.configure_variables(p, daily_host=daily_host)
    drivers = p["UEFI"]["Drivers"]
    if not emulate:
        drivers[:] = [d for d in drivers if d["Path"] != mapper.VARIABLE]
        drivers[0]["LoadEarly"] = False
    drivers.append(driver("After.efi", False))
    return plistlib.dumps(p, sort_keys=False)


def observer(work, llvm, *, alternate=False):
    stem = "Trial" if alternate else "After"
    obj, exe = work / (stem + ".obj"), work / (stem + ".efi")
    subprocess.run([llvm / "clang", "--target=x86_64-pc-windows-msvc", "-ffreestanding",
                    "-DORCHARD_VM_ALTERNATE=" + str(int(alternate)),
                    "-mno-red-zone", "-fno-stack-protector", "-std=c11", "-Os", "-Wall", "-Wextra",
                    "-Werror", "-c", OBSERVER, "-o", obj], check=True, timeout=30)
    subprocess.run([llvm / "lld-link", "/subsystem:efi_boot_service_driver", "/entry:observe",
                    "/nodefaultlib", "/brepro", "/out:" + str(exe), obj], check=True, timeout=30)
    return exe.read_bytes()


def media(work, archive, probe, emulate, saved, old_policy, *, grub=None, trial=None, fusion=False,
          all_devices=False, choice=False, work_profile=False, clock=None, home=None, wireless=False, share=False,
          ready=False, peer=False, desktop=False, visit=False, steady=False, relay=False, mesh=False, hci=False,
          start=False, combo=False, twin=False, port=False, host=False, wake=False, join=False, flow=False, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False,
          daily_host=False):
    from pyfatfs.PyFat import PyFat
    from pyfatfs.PyFatFS import PyFatFS

    if (wireless and home is None) or (share and not wireless) or (ready and not share) or (peer and not ready):
        raise ValueError("Wireless trial requires the independent cache reader")
    direct = sum((desktop, visit, steady, relay, mesh, hci, start, combo, twin, port, host, wake, join, flow, reply, burst, send, near, wave, carry, signal, retry, pulse, receipt))
    if direct > 1:
        raise ValueError("Select one direct desktop")
    if direct and (grub is None or clock is not None or home is not None or fusion or all_devices or
                    choice or work_profile):
        raise ValueError("Desktop trial requires direct GRUB without a firmware reader")
    if clock is not None or home is not None:
        if (grub is None or not emulate or fusion or all_devices or choice or work_profile
                or (clock is not None and home is not None)):
            raise ValueError("Use one isolated GRUB trial")
    files = {}

    def install(base, variables, marker):
        config = profile(archive.read("Docs/Sample.plist"), variables, daily_host=daily_host)
        if variables and old_policy:
            p = plistlib.loads(config)
            p["NVRAM"]["LegacySchema"] = {mapper.APPLE: ["boot-args"]}
            config = plistlib.dumps(p, sort_keys=False)
        path = work / "config.plist"
        path.write_bytes(config)
        subprocess.run([mapper.VALIDATOR, path], check=True, timeout=20, stdout=subprocess.PIPE)
        files[base + "/config.plist"] = config
        for name in ["OpenCore.efi", "Drivers/OpenRuntime.efi"] + ([VARIABLE_PATH] if variables else []):
            files[base + "/" + name] = archive.read("X64/EFI/OC/" + name)
        files[base + "/Drivers/After.efi"] = marker

    if grub is None:
        files["EFI/BOOT/BOOTX64.EFI"] = archive.read("X64/EFI/BOOT/BOOTx64.efi")
        install("EFI/OC", emulate, probe)
    else:
        if not trial or trial == probe:
            raise ValueError("Each profile needs a distinct observer")
        files.update(grub)
        # Always keep both profiles, so an unintended fallback is observable.
        daily = "SB2/work" if choice in WORK_MENUS else "SB2/native"
        install(daily if choice or work_profile else "EFI/OC", False, probe)
        slug = ("peer" if peer else "ready" if ready else "share" if share else "wifi" if wireless else "home" if home is not None else "clock" if clock is not None else "work" if work_profile else
                choice if choice in (*WORK_MENUS,"next") else "go" if choice else
                "all" if all_devices else "fusion" if fusion else "receipt" if receipt else "pulse" if pulse else "retry" if retry else "signal" if signal else "carry" if carry else "wave" if wave else "near" if near else "send" if send else "burst" if burst else "reply" if reply else "flow" if flow else "join" if join else "wake" if wake else "host" if host else "port" if port else "twin" if twin else "combo" if combo else "start" if start else "hci" if hci else "mesh" if mesh else "relay" if relay else "steady" if steady else "visit" if visit else "run" if desktop else "compute")
        install("SB2/"+slug, not work_profile, trial)
        base = "SB2/"+slug if emulate else "SB2/native" if work_profile else "EFI/OC"
        shortcut = slug+".cfg" if emulate or choice else "native.cfg" if work_profile else "control.cfg"
        files["boot/grub/grub.cfg"] = f"configfile /{shortcut}\n".encode("ascii")
        files[shortcut] = f"if chainloader /{base}/OpenCore.efi; then\n  boot\nfi\n".encode("ascii")
        if direct and emulate:
            from stage_wireless import desktop as desktop_entry
            if files[shortcut] != desktop_entry(shortcut)[0].shortcut:
                raise ValueError("Desktop must load only its OpenCore, with no optional EFI application")
        elif home is not None:
            from check_gp106_cache import home_files
            files.update(home_files(*home, wireless=wireless, share=share, ready=ready, peer=peer))
        elif clock is not None:
            from stage_sync import CLOCK
            from check_gp106_cache import clock_files
            if files[shortcut] != CLOCK.shortcut:
                raise ValueError("Clock shortcut does not match the reviewed entry")
            files.update(clock_files(*clock))
        elif work_profile:
            from stage_work import WORK, native
            if files[shortcut] != (WORK if emulate else native.NATIVE).shortcut:
                raise ValueError("Automatic profile shortcut mismatch")
        elif choice:
            files[shortcut] = Choice(slug, "", "", MENU_REVISIONS[slug]).shortcut
        elif all_devices and emulate:
            from stage_all import ALL
            if files[shortcut] != ALL.shortcut:
                raise ValueError("All-device shortcut does not match the reviewed entry")
        elif fusion and emulate:
            from stage_fusion import FUSION
            if files[shortcut] != FUSION.shortcut:
                raise ValueError("Fusion shortcut does not match the reviewed entry")
    if saved:
        if saved not in ("nvram.plist", "nvram.fallback"):
            raise ValueError("Unexpected synthetic NVRAM file")
        stale = {mapper.APPLE: {"boot-args": b"orchard-vm-test=2 dart=0\0"}}
        files["NVRAM/" + saved] = plistlib.dumps({"Version": 1, "Add": stale})
    image = work / ("emulated.img" if emulate else "control.img")
    image.touch(exist_ok=False)
    fs = PyFat()
    fs.mkfs(str(image), fat_type=16, size=32 << 20, label="ORCHARDTEST", volume_id=0x12345006)
    fs.close()
    with PyFatFS(str(image)) as disk:
        disk.makedirs("EFI/BOOT")
        disk.makedirs("EFI/OC/Drivers")
        if grub is not None:
            disk.makedirs("boot/grub")
            disk.makedirs("SB2/"+slug+"/Drivers")
            if clock is not None:
                disk.makedirs("gpu")
            if choice or work_profile:
                disk.makedirs(daily+"/Drivers")
        # The driver creates this directory if missing. Pre-create it so any
        # subsequent disk change, including a new variable file, fails the test.
        if emulate:
            disk.makedirs("NVRAM")
        for name, data in files.items():
            disk.writebytes(name, data)
    with PyFatFS(str(image), read_only=True) as disk:
        actual = {f.lstrip("/"): disk.readbytes(f) for f in disk.walk.files()}
        if actual != files:
            raise ValueError("Virtual media readback mismatch")
    return image


def firmware(bios, name, expected):
    source = bios / name
    if source.suffix == ".bz2" and not source.exists():
        source = source.with_suffix("")
    if source.is_symlink() or not source.is_file() or source.stat().st_size > 4 << 20:
        raise ValueError("Require an ordinary QEMU firmware file")
    data = source.read_bytes()
    if source.suffix == ".bz2":
        decoder = bz2.BZ2Decompressor()
        data = decoder.decompress(data, max_length=(4 << 20) + 1)
        if not decoder.eof or decoder.unused_data:
            raise ValueError("Unexpected firmware stream")
    if sha256(data).hexdigest() != expected:
        raise ValueError("Use QEMU 11.1.4's original EDK II images")
    return data


def choose_test(cmd, work, hotkey):
    # QMP is private to this synthetic guest's pipes. Send only the menu
    # hotkey, not a timer-dependent sequence of arrow and Return presses.
    # A final key can race guest exit. Do not retry a failed flush on close.
    with subprocess.Popen([*cmd, "-qmp", "stdio"], cwd=work, stdin=subprocess.PIPE, bufsize=0,
                          stdout=subprocess.DEVNULL) as proc:
        try:
            proc.stdin.write(b'{"execute":"qmp_capabilities"}\r\n')
            proc.stdin.flush()
            key = {"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":hotkey}]}}
            end = time.monotonic()+90
            while proc.poll() is None:
                if time.monotonic()>end:
                    raise subprocess.TimeoutExpired(cmd,90)
                try:
                    proc.wait(timeout=0.5)
                except subprocess.TimeoutExpired:
                    proc.stdin.write(json.dumps(key).encode("ascii")+b"\r\n")
                    proc.stdin.flush()
        except BrokenPipeError:
            proc.wait(timeout=3)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
        return proc.returncode


def guest(qemu, bios, work, image, *, manual=False, cache_fixture=None, virtual_usb=False):
    # QEMU sees temporary raw files, not physical media, host mounts, host USB, network
    # or a forwarded GPU. Use relative fixed paths to disallow option injection.
    if image.is_symlink() or image not in (work / "control.img", work / "emulated.img"):
        raise ValueError("Unexpected virtual image")
    drive = (["-drive", "if=none,id=stick,format=raw,file=" + image.name, "-device", "qemu-xhci,id=bus",
              "-device", "usb-storage,bus=bus.0,drive=stick"] if virtual_usb else
             ["-drive", "if=ide,index=0,format=raw,file=" + image.name])
    cmd = [qemu, "-no-user-config", "-nodefaults", "-machine", "pc,accel=tcg",
           "-cpu", "qemu64,tcg-cpuid=on", "-m", "384", "-smp", "1", "-L", bios,
           "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
           "-device", "VGA", "-serial", "file:serial.log",
           "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=code.fd",
           "-drive", "if=pflash,unit=1,format=raw,file=vars.fd",
           *drive,
           "-chardev", "file,id=probe,path=result.txt",
           "-device", "isa-debugcon,chardev=probe,iobase=0x504,readback=0xa9",
           "-device", "isa-debug-exit,iobase=0xf4,iosize=4"]
    if cache_fixture is not None:
        from check_gp106_cache import virtual_card
        cmd.extend(virtual_card(cache_fixture))
    out = work / "result.txt"
    out.unlink(missing_ok=True)
    try:
        rc = choose_test(cmd,work,manual) if manual else subprocess.run(
            cmd, check=False, cwd=work, timeout=90, stdin=subprocess.DEVNULL).returncode
    except subprocess.TimeoutExpired as exc:
        raise ValueError("Observer timed out in the virtual firmware") from exc
    if rc != 67 or not out.exists():
        raise ValueError(f"Missing virtual exit ({rc})")
    return out.read_bytes()


def archive_data(archive):
    if (archive.is_symlink() or not archive.is_file() or archive.stat().st_size != mapper.ARCHIVE_SIZE or
            sha256(mapper.VALIDATOR.read_bytes()).hexdigest() != VALIDATOR):
        raise ValueError("Expected the reviewed OpenCore-Mod archive and stock ocvalidate")
    data = archive.read_bytes()
    if sha256(data).hexdigest() != mapper.ARCHIVE_HASH:
        raise ValueError("OpenCore-Mod archive hash mismatch")
    return data


def run(qemu, bios, archive, llvm, *, grub_dir=None, fusion=False, all_devices=False, choice=False,
        work_profile=False, desktop=False, visit=False, steady=False, relay=False, mesh=False, hci=False,
        start=False, combo=False, twin=False, port=False, host=False, wake=False, join=False, flow=False, reply=False, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False,
        daily_host=False):
    selected=sum((fusion,all_devices,bool(choice),work_profile,desktop,visit,steady,relay,mesh,hci,start,combo,twin,port,host,wake,join,flow,reply,burst,send,near,wave,carry,signal,retry,pulse,receipt))
    if choice not in (False,True,"next",*WORK_MENUS):
        raise ValueError("Unexpected timed menu")
    if selected>1 or (selected and grub_dir is None):
        raise ValueError("Choose one combined profile with the reviewed GRUB loaders")
    if daily_host and (selected or grub_dir is not None):
        raise ValueError("The plain host variable test never uses GRUB or a GPU trial")
    if os.getuid() == 0:
        raise ValueError("Do not use root")
    data = archive_data(archive)
    code = firmware(bios, "edk2-x86_64-code.fd.bz2", CODE)
    blank = firmware(bios, "edk2-i386-vars.fd.bz2", STORE)
    grub = grub_files(grub_dir) if grub_dir is not None else None
    with tempfile.TemporaryDirectory(prefix="orchard-vm.") as d:
        work = Path(d)
        (work / "code.fd").write_bytes(code)
        (work / "vars.fd").write_bytes(seeded(blank))
        probe = observer(work, llvm)
        trial = observer(work, llvm, alternate=True) if grub else None
        # One shared virtual variable store; a clean FAT image for every case.
        cases = (
            ("control", False, None, False, b"after:old:nv\n"),
            ("candidate", True, None, False, b"after:new:ram\n"),
            ("old allowlist", True, "nvram.plist", True, b"after:saved:nv\n"),
            ("old fallback", True, "nvram.fallback", True, b"after:saved:nv\n"),
            ("new primary", True, "nvram.plist", False, b"after:new:ram\n"),
            ("new fallback", True, "nvram.fallback", False, b"after:new:ram\n"),
            ("return", False, None, False, b"after:old:nv\n"),
        )
        with zipfile.ZipFile(BytesIO(data)) as z:
            for label, emulate, saved, legacy, expected in cases:
                disk = media(work, z, probe, emulate, saved, legacy, grub=grub, trial=trial,
                             fusion=fusion, all_devices=all_devices, choice=choice, work_profile=work_profile,
                             desktop=desktop, visit=visit, steady=steady, relay=relay, mesh=mesh, hci=hci,
                             start=start, combo=combo, twin=twin, port=port, host=host, wake=wake, join=join,
                             flow=flow, reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt, daily_host=daily_host)
                if daily_host:
                    expected = expected.replace(b":new:", b":host:")
                if work_profile:
                    # The two daily loaders must both ignore stale trial variable files.
                    expected=b"after:old:nv\n"
                if grub and emulate:
                    expected = expected.replace(b"after:", b"trial:")
                before = sha256(disk.read_bytes()).digest()
                hotkey = None
                if choice and emulate:
                    hotkey = "t" if choice=="one" else "a"
                elif choice=="one" and label=="return":
                    hotkey = "a"
                result = guest(qemu, bios, work, disk, manual=hotkey,
                               virtual_usb=desktop or visit or steady or relay or mesh or hci or start or combo or twin or port or host or wake or join or flow or reply or burst or send or near or wave or carry or signal or retry or pulse or receipt)
                if result != expected:
                    raise ValueError(f"{label}: unexpected virtual variable result {result[:32]!r}")
                if sha256(disk.read_bytes()).digest() != before:
                    raise ValueError(f"{label}: virtual boot media changed during test")
                if not retained((work / "vars.fd").read_bytes(), len(blank)):
                    raise ValueError(f"{label}: unexpected change to stored synthetic boot arguments")
                print(f"{label}: {result.decode().strip()}", flush=True)
                disk.unlink()
    print("Stored synthetic boot argument record unchanged after each VM boot.")
    print("VM only. No Surface boot, GPU, OS handoff or physical DMA tested.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu", type=Path)
    parser.add_argument("bios", type=Path)
    parser.add_argument("archive", type=Path)
    parser.add_argument("llvm", type=Path)
    parser.add_argument("--grub-dir", type=Path, help="Use the two pinned Ubuntu EFI loaders in the VM")
    choice=parser.add_mutually_exclusive_group()
    choice.add_argument("--daily-host", action="store_true", help="Preserve plain DMA policy and test volatile Bluetooth selection")
    choice.add_argument("--fusion", action="store_true", help="Check the exact fusion.cfg path with GRUB")
    choice.add_argument("--work", action="store_true", help="Check direct work.cfg and native.cfg without manual selection")
    choice.add_argument("--desktop", action="store_true", help="Check direct run.cfg on a synthetic Kingston")
    choice.add_argument("--steady", action="store_true", help="Check direct steady.cfg on a synthetic Kingston")
    choice.add_argument("--relay", action="store_true", help="Check direct relay.cfg on a synthetic Kingston")
    choice.add_argument("--mesh", action="store_true", help="Check direct mesh.cfg on a synthetic Kingston")
    choice.add_argument("--hci", action="store_true", help="Check direct hci.cfg on a synthetic Kingston")
    choice.add_argument("--start", action="store_true", help="Check direct start.cfg on a synthetic Kingston")
    choice.add_argument("--combo", action="store_true", help="Check direct combo.cfg on a synthetic Kingston")
    choice.add_argument("--twin", action="store_true", help="Check direct twin.cfg on a synthetic Kingston")
    choice.add_argument("--port", action="store_true", help="Check direct port.cfg on a synthetic Kingston")
    choice.add_argument("--host", action="store_true", help="Check direct host.cfg on a synthetic Kingston")
    choice.add_argument("--join", action="store_true", help="Check direct join.cfg on a synthetic Kingston")
    choice.add_argument("--flow", action="store_true", help="Check direct flow.cfg on a synthetic Kingston")
    choice.add_argument("--wave", action="store_true", help="Check direct wave.cfg on a synthetic Kingston")
    choice.add_argument("--carry", action="store_true", help="Check direct carry.cfg on a synthetic Kingston")
    choice.add_argument("--receipt", action="store_true", help="Check direct receipt.cfg on a synthetic Kingston")
    choice.add_argument("--pulse", action="store_true", help="Check direct pulse.cfg on a synthetic Kingston")
    choice.add_argument("--retry", action="store_true", help="Check direct retry.cfg on a synthetic Kingston")
    choice.add_argument("--signal", action="store_true", help="Check direct signal.cfg on a synthetic Kingston")
    choice.add_argument("--near", action="store_true", help="Check direct near.cfg on a synthetic Kingston")
    choice.add_argument("--send", action="store_true", help="Check direct send.cfg on a synthetic Kingston")
    choice.add_argument("--burst", action="store_true", help="Check direct burst.cfg on a synthetic Kingston")
    choice.add_argument("--reply", action="store_true", help="Check direct reply.cfg on a synthetic Kingston")
    choice.add_argument("--wake", action="store_true", help="Check direct wake.cfg on a synthetic Kingston")
    choice.add_argument("--visit", action="store_true", help="Check direct visit.cfg on a synthetic Kingston")
    choice.add_argument("--all-devices", action="store_true", help="Check the exact all.cfg path with GRUB")
    choice.add_argument("--choice", action="store_true", help="Test both go.cfg timeout and manual A selection")
    choice.add_argument("--next-menu", dest="choice", action="store_const", const="next",
                        help="Test both next.cfg timeout and manual A selection")
    choice.add_argument("--audit-menu", dest="choice", action="store_const", const="audit",
                        help="Test audit.cfg with automatic work or manual diagnostics")
    choice.add_argument("--link-menu", dest="choice", action="store_const", const="link",
                        help="Test link.cfg with automatic work or manual handoff")
    choice.add_argument("--pace-menu", dest="choice", action="store_const", const="pace",
                        help="Test pace.cfg with automatic work or timed board checks")
    choice.add_argument("--owner-menu", dest="choice", action="store_const", const="owner",
                        help="Test owner.cfg with automatic work or manual station owner checks")
    choice.add_argument("--mirror-menu", dest="choice", action="store_const", const="mirror",
                        help="Test mirror.cfg with automatic work or manual board and station checks")
    choice.add_argument("--dock-menu", dest="choice", action="store_const", const="dock",
                        help="Test dock.cfg with automatic Work or manual paired hardware checks")
    choice.add_argument("--one-menu", dest="choice", action="store_const", const="one",
                        help="Test one.cfg timeout, T for hardware and A for automatic devices")
    choice.add_argument("--bridge-menu", dest="choice", action="store_const", const="bridge",
                        help="Test bridge.cfg with automatic Work or manual paired hardware checks")
    choice.add_argument("--step-menu", dest="choice", action="store_const", const="step",
                        help="Test step.cfg with automatic Work or manual paired hardware checks")
    choice.add_argument("--proof-menu", dest="choice", action="store_const", const="proof",
                        help="Test proof.cfg with automatic work or manual board and station checks")
    choice.add_argument("--span-menu", dest="choice", action="store_const", const="span",
                        help="Test span.cfg with automatic work or manual board and station checks")
    args = parser.parse_args()
    run(args.qemu.resolve(strict=True), args.bios.resolve(strict=True), args.archive, args.llvm,
        grub_dir=args.grub_dir, fusion=args.fusion, all_devices=args.all_devices, choice=args.choice, daily_host=args.daily_host,
        work_profile=args.work, desktop=args.desktop, visit=args.visit, steady=args.steady, relay=args.relay,
        mesh=args.mesh, hci=args.hci, start=args.start, combo=args.combo, twin=args.twin, port=args.port, host=args.host, wake=args.wake, join=args.join, flow=args.flow, reply=args.reply, burst=args.burst, send=args.send, near=args.near, wave=args.wave, carry=args.carry, signal=args.signal, retry=args.retry, pulse=args.pulse, receipt=args.receipt)
