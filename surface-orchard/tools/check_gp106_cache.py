"""Build an offline UEFI GP106 cache diagnostic. Never selects a boot disk."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
EFI = ROOT / "tools/gp106_efi_cache.cpp"
GPU = ROOT / "gpu/gp106"
FLAGS = ("-std=c++17", "-Wall", "-Wextra", "-Werror", "-fshort-wchar", "-mno-red-zone",
         "-fno-exceptions", "-fno-rtti", "-fno-stack-protector", "-ffreestanding", "-Os")
TARGET = "--target=x86_64-pc-windows-msvc"


def run(args, work):
    subprocess.run(args, cwd=work, timeout=150, check=True)


def build(llvm, edk, work):
    clang = llvm / "clang++"
    inc = edk / "MdePkg/Include"
    headers = ("-I", inc, "-I", inc / "X64")
    objs = []
    for unit, obj, policy in ((EFI, "cache.obj", ["-DORCHARD_EFI_CACHE"]),
                              (GPU / "Vbios.cpp", "strict.obj", []),
                              (GPU / "Vbios.cpp", "survey.obj", ["-DORCHARD_EFI_CACHE_SURVEY"])):
        run([clang, TARGET, *FLAGS, *headers, *policy, "-c", unit, "-o", obj], work)
        objs.append(obj)
    path = work / "Cache.efi"
    run([llvm / "lld-link", "/subsystem:efi_application", "/entry:EfiMain", "/nodefaultlib",
         "/brepro", "/out:Cache.efi", *objs], work)
    data = path.read_bytes()
    verify(data)
    print(f"x64 EFI application: {len(data)} bytes, SHA256 {sha256(data).hexdigest()}.", flush=True)
    return data


def verify(data):
    """Check the shape of our linker output, not its origin or trust."""
    if not 512 <= len(data) <= 128 * 1024 or data[:2] != b"MZ":
        raise ValueError("Expected a small PE image")
    header, = struct.unpack_from("<I", data, 60)
    if not 64 <= header <= len(data) - 264:
        raise ValueError("Bad PE header extent")
    magic, machine, count = struct.unpack_from("<4sHH", data, header)
    length, = struct.unpack_from("<H", data, header + 20)
    optional = header + 24
    if (magic, machine, length) != (b"PE\0\0", 0x8664, 240) or not 1 <= count <= 8:
        raise ValueError("Not an x86-64 image")
    if struct.unpack_from("<H", data, optional) != (0x20b,) or \
            struct.unpack_from("<H", data, optional + 68) != (10,):
        raise ValueError("Expected a PE32+ EFI application, not a driver")
    if struct.unpack_from("<I", data, optional + 108) != (16,):
        raise ValueError("Changed data directory count")
    for i in (0, 1, 9, 11, 12, 13, 14):
        if struct.unpack_from("<II", data, optional + 112 + 8*i) != (0, 0):
            raise ValueError("Unexpected exported code, imports, TLS or managed runtime")
    headers, = struct.unpack_from("<I", data, optional + 60)
    if not optional + length + 40*count <= headers <= len(data):
        raise ValueError("Incomplete sections")
    entry, = struct.unpack_from("<I", data, optional + 16)
    targets = 0
    for i in range(count):
        section = optional + length + 40*i
        size, start, raw, pos = struct.unpack_from("<4I", data, section + 8)
        flags, = struct.unpack_from("<I", data, section + 36)
        if start < headers or start + size > 2**32 or (raw and (pos < headers or pos + raw > len(data))):
            raise ValueError("Incomplete section")
        if flags & 0x20000000 and flags & 0x80000000:
            raise ValueError("Writable executable section")
        if start <= entry < start + size:
            if not flags & 0x20000000 or entry - start >= raw:
                raise ValueError("Entry outside file-backed code")
            targets += 1
    if targets != 1:
        raise ValueError("No unique executable entry")


def test_host(edk, work):
    inc = edk / "MdePkg/Include"
    flags = ["/usr/bin/xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-O1", "-fshort-wchar",
             "-I", inc, "-I", inc / "X64"]
    run([*flags, "-DORCHARD_EFI_CACHE_SURVEY", "-c", GPU / "Vbios.cpp", "-o", "survey.o"], work)
    run([*flags, "-DORCHARD_TEST_EFI_CACHE", "-DORCHARD_EFI_CACHE", "survey.o",
         ROOT / "tests/gp106_efi_cache.cpp", ROOT / "tests/gp106_vbios.cpp",
         GPU / "Vbios.cpp", GPU / "Devinit.cpp", "-o", "host"], work)
    run(["./host", "--efi-cache"], work)


def guest(qemu, bios, work, app):
    from check_mapper_vm import firmware, CODE, STORE
    from pyfatfs.PyFat import PyFat
    from pyfatfs.PyFatFS import PyFatFS

    code = firmware(bios, "edk2-x86_64-code.fd.bz2", CODE)
    blank = firmware(bios, "edk2-i386-vars.fd.bz2", STORE)
    (work / "code.fd").write_bytes(code)
    (work / "vars.fd").write_bytes(blank)
    image = work / "cache.img"
    image.touch(exist_ok=False)
    fs = PyFat()
    fs.mkfs(str(image), fat_type=16, size=32 << 20, label="CACHECHECK", volume_id=0x12345009)
    fs.close()
    with PyFatFS(str(image)) as disk:
        disk.makedirs("EFI/BOOT")
        disk.writebytes("EFI/BOOT/BOOTX64.EFI", app)
    # Private TCG guest. No USB, passthrough, shared folder, or physical GPU.
    args = [qemu, "-no-user-config", "-nodefaults", "-machine", "pc,accel=tcg",
            "-cpu", "qemu64,tcg-cpuid=on", "-m", "384", "-smp", "1", "-L", bios,
            "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
            "-serial", "file:serial.log",
            "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=code.fd",
            "-drive", "if=pflash,unit=1,format=raw,file=vars.fd",
            "-drive", "if=ide,index=0,format=raw,snapshot=on,file=cache.img"]
    log = work / "serial.log"
    with subprocess.Popen(args, cwd=work, stdin=subprocess.DEVNULL) as vm:
        try:
            deadline = time.monotonic() + 150
            while vm.poll() is None and time.monotonic() < deadline:
                if log.is_file() and log.stat().st_size > 1024*1024:
                    raise ValueError("Unexpected virtual console size")
                if log.is_file() and b"Orchard PCI 02:00.0 ROM cache: no matching location" in log.read_bytes():
                    print("OVMF: no GP106 location, as expected. No real hardware.")
                    return
                time.sleep(.3)
            raise ValueError("UEFI diagnostic not observed on the emulated console")
        finally:
            if vm.poll() is None:
                vm.terminate()
                try:
                    vm.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    vm.kill()
                    vm.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("llvm", type=Path)
    parser.add_argument("edk", type=Path)
    parser.add_argument("--qemu", type=Path)
    parser.add_argument("--bios", type=Path)
    parser.add_argument("--keep", action="store_true", help="Retain the test application under build only")
    args = parser.parse_args()
    if os.getuid() == 0 or os.geteuid() == 0 or bool(args.qemu) != bool(args.bios):
        parser.error("Run unprivileged. Provide both --qemu and --bios or neither")
    llvm, edk = args.llvm.resolve(strict=True), args.edk.resolve(strict=True)
    folder = ROOT / "build"
    folder.mkdir(exist_ok=True)
    if folder.is_symlink() or folder.resolve() != folder:
        raise ValueError("Expected a local build directory")
    with tempfile.TemporaryDirectory(dir=folder, prefix="gp106-cache.") as temp:
        work = Path(temp)
        app = build(llvm, edk, work)
        test_host(edk, work)
        if args.qemu:
            guest(args.qemu.resolve(strict=True), args.bios.resolve(strict=True), work, app)
        if args.keep:
            out = Path(tempfile.mkdtemp(dir=folder, prefix="gp106-app.")) / "Cache.efi"
            with out.open("xb") as handle:
                handle.write(app)
            print(out.relative_to(ROOT))
    print("No firmware, boot selection or installed driver changed.")


if __name__ == "__main__":
    main()
