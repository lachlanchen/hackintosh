"""Test the mapper trial's variable policy in a disposable x86 QEMU guest, not on the Mac."""
import argparse
import bz2
from hashlib import sha256
from io import BytesIO
import os
from pathlib import Path
import plistlib
import struct
import subprocess
import tempfile
from uuid import UUID
import zipfile

import review_gpu_mapper as mapper

CODE = "33090cc07675baa5190d9f1e84bf5176b33bcbfa9bacac522961150cdb6dbb2a"
STORE = "5d2ac383371b408398accee7ec27c8c09ea5b74a0de0ceea6513388b15be5d1e"
VALIDATOR = "bb2be1660a286e23262c7b0bd3b517b305cdf7133715db60f47516d2c62bca43"
INITIAL = "orchard-vm-test=1 dart=0"
VARIABLE_PATH = "Drivers/" + mapper.VARIABLE
OBSERVER = mapper.ROOT / "tests/oc_vm_observer.c"


def seeded(blank):
    """Insert one synthetic authenticated-store record in the exact empty OVMF template."""
    if sha256(blank).hexdigest() != STORE:
        raise ValueError("Unexpected virtual variable template")
    name = "boot-args\0".encode("utf-16-le")
    data = INITIAL.encode("ascii") + b"\0"
    # EDK II: a 72-byte FV header, then 28-byte variable-store header.
    header = struct.pack("<HBBIQ16sIII16s", 0x55aa, 0x3f, 0, 7, 0, bytes(16), 0,
                         len(name), len(data), UUID(mapper.APPLE).bytes_le)
    record = header + name + data
    if blank[100:100 + len(record)] != b"\xff" * len(record):
        raise ValueError("OVMF store is not empty")
    return blank[:100] + record + blank[100 + len(record):]


def driver(path, early):
    return dict(Arguments="", Comment="Virtual fixture", Enabled=True, LoadEarly=early, Path=path)


def profile(sample, emulate):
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
    mapper.configure_variables(p)
    drivers = p["UEFI"]["Drivers"]
    if not emulate:
        drivers[:] = [d for d in drivers if d["Path"] != mapper.VARIABLE]
        drivers[0]["LoadEarly"] = False
    drivers.append(driver("After.efi", False))
    return plistlib.dumps(p, sort_keys=False)


def observer(work, llvm):
    obj, exe = work / "After.obj", work / "After.efi"
    subprocess.run([llvm / "clang", "--target=x86_64-pc-windows-msvc", "-ffreestanding",
                    "-mno-red-zone", "-fno-stack-protector", "-std=c11", "-Os", "-Wall", "-Wextra",
                    "-Werror", "-c", OBSERVER, "-o", obj], check=True, timeout=30)
    subprocess.run([llvm / "lld-link", "/subsystem:efi_boot_service_driver", "/entry:observe",
                    "/nodefaultlib", "/brepro", "/out:" + str(exe), obj], check=True, timeout=30)
    return exe.read_bytes()


def media(work, archive, probe, emulate, saved, old_policy):
    from pyfatfs.PyFat import PyFat
    from pyfatfs.PyFatFS import PyFatFS

    config = profile(archive.read("Docs/Sample.plist"), emulate)
    if old_policy:
        p = plistlib.loads(config)
        p["NVRAM"]["LegacySchema"] = {mapper.APPLE: ["boot-args"]}
        config = plistlib.dumps(p, sort_keys=False)
    path = work / "config.plist"
    path.write_bytes(config)
    subprocess.run([mapper.VALIDATOR, path], check=True, timeout=20, stdout=subprocess.PIPE)
    files = {"EFI/BOOT/BOOTX64.EFI": archive.read("X64/EFI/BOOT/BOOTx64.efi"),
             "EFI/OC/config.plist": config}
    for name in ["OpenCore.efi", "Drivers/OpenRuntime.efi"] + ([VARIABLE_PATH] if emulate else []):
        files["EFI/OC/" + name] = archive.read("X64/EFI/OC/" + name)
    files["EFI/OC/Drivers/After.efi"] = probe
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


def guest(qemu, bios, work, image):
    # QEMU sees temporary raw files, not physical media, host mounts, USB, network
    # or a forwarded GPU. Use relative fixed paths to disallow option injection.
    if image.is_symlink() or image not in (work / "control.img", work / "emulated.img"):
        raise ValueError("Unexpected virtual image")
    cmd = [qemu, "-no-user-config", "-nodefaults", "-machine", "pc,accel=tcg",
           "-cpu", "qemu64,tcg-cpuid=on", "-m", "384", "-smp", "1", "-L", bios,
           "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
           "-device", "VGA", "-serial", "file:serial.log",
           "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=code.fd",
           "-drive", "if=pflash,unit=1,format=raw,file=vars.fd",
           "-drive", "if=ide,index=0,format=raw,file=" + image.name,
           "-chardev", "file,id=probe,path=result.txt",
           "-device", "isa-debugcon,chardev=probe,iobase=0x504,readback=0xa9",
           "-device", "isa-debug-exit,iobase=0xf4,iosize=4"]
    out = work / "result.txt"
    out.unlink(missing_ok=True)
    try:
        proc = subprocess.run(cmd, check=False, cwd=work, timeout=45, stdin=subprocess.DEVNULL)
    except subprocess.TimeoutExpired as exc:
        raise ValueError("Observer timed out in the virtual firmware") from exc
    if proc.returncode != 67 or not out.exists():
        raise ValueError(f"Missing virtual exit ({proc.returncode})")
    return out.read_bytes()


def run(qemu, bios, archive, llvm):
    if os.getuid() == 0:
        raise ValueError("Do not use root")
    if (archive.is_symlink() or not archive.is_file() or archive.stat().st_size != mapper.ARCHIVE_SIZE or
            sha256(mapper.VALIDATOR.read_bytes()).hexdigest() != VALIDATOR):
        raise ValueError("Expected the reviewed OpenCore-Mod archive and stock ocvalidate")
    data = archive.read_bytes()
    if sha256(data).hexdigest() != mapper.ARCHIVE_HASH:
        raise ValueError("OpenCore-Mod archive hash mismatch")
    code = firmware(bios, "edk2-x86_64-code.fd.bz2", CODE)
    blank = firmware(bios, "edk2-i386-vars.fd.bz2", STORE)
    with tempfile.TemporaryDirectory(prefix="orchard-vm.") as d:
        work = Path(d)
        (work / "code.fd").write_bytes(code)
        (work / "vars.fd").write_bytes(seeded(blank))
        probe = observer(work, llvm)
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
                disk = media(work, z, probe, emulate, saved, legacy)
                before = sha256(disk.read_bytes()).digest()
                result = guest(qemu, bios, work, disk)
                if result != expected:
                    raise ValueError(f"{label}: unexpected virtual variable result {result[:32]!r}")
                if sha256(disk.read_bytes()).digest() != before:
                    raise ValueError(f"{label}: virtual boot media changed during test")
                print(f"{label}: {result.decode().strip()}", flush=True)
                disk.unlink()
    print("VM only. No Surface boot, GPU, OS handoff or physical DMA tested.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("qemu", type=Path)
    parser.add_argument("bios", type=Path)
    parser.add_argument("archive", type=Path)
    parser.add_argument("llvm", type=Path)
    args = parser.parse_args()
    run(args.qemu.resolve(strict=True), args.bios.resolve(strict=True), args.archive, args.llvm)
