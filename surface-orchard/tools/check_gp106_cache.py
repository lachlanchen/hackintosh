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
APP_HASH = "384f408aab251388f600b7d5c0a501e3035bb1fbec24d58ae614e115d328bbe1"
CLOCK_CHECK = b"""if chainloader /gpu/cache.efi; then
  boot
fi
echo 'Optional ROM report ended. An unavailable cache is OK. Continuing to Clock.'
sleep --interruptible 5
configfile /clock.cfg
"""
REPORT = b"Orchard PCI 02:00.0 ROM cache: "
RESUME = b"Continuing to Clock."
HOME_RESUME = b"Continuing to Home."
WIFI_RESUME = b"Continuing to Wi-Fi."
SHARE_RESUME = b"Continuing to Share."
READY_RESUME = b"Continuing to Ready."
PEER_RESUME = b"Continuing to Peer."
PACKING = b"DEVINIT comparison: source disagreement"
GEOMETRY = b"E0 count 1, estimated IMEM/DMEM 2/9, combined 20/9 blocks"
EXPECTED = {"empty": b"no matching location", "fixture": b"Surface metadata only, NOT validated",
            "short": b"no validated GP106 layout, bytes 0x00000200"}


def run(args, work):
    subprocess.run(args, cwd=work, timeout=150, check=True)


def digest_objects(clang, edk, work, *, hosted):
    crypto = edk / "CryptoPkg/Library"
    tls = crypto / "MbedTlsLib/mbedtls"
    headers = ["-I", tls / "include", "-I", ROOT / "tools",
               '-DMBEDTLS_CONFIG_FILE="gp106_cache_config.h"']
    flags = ["-std=c11", "-Wall", "-Wextra", "-Werror"]
    if hosted:
        flags.extend(["-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all"])
    else:
        # COFF/EFI ABI without the Windows SDK or a C runtime.
        inc = edk / "MdePkg/Include"
        headers.extend(["-U_WIN32", "-U_WIN64", "-U_MSC_VER"])
        flags.extend([TARGET, "-Dstatic_assert=_Static_assert",
                      "-fshort-wchar", "-mno-red-zone", "-fno-stack-protector", "-ffreestanding", "-Os",
                      "-I", inc, "-I", inc / "X64", "-I", crypto / "Include", "-include", "Uefi.h"])
    objs = []
    for name in ("sha256", "platform_util"):
        obj = name + (".o" if hosted else ".obj")
        run([*clang, *flags, *headers, "-c", tls / "library" / (name + ".c"), "-o", obj], work)
        objs.append(obj)
    return ["-DORCHARD_EFI_FINGERPRINT", *headers], objs


def build(llvm, edk, work, *, fingerprint=False, geometry=False, packing=False, capture=False):
    clang = llvm / "clang++"
    inc = edk / "MdePkg/Include"
    headers = ("-I", inc, "-I", inc / "X64")
    extra, objs = digest_objects([llvm / "clang"], edk, work, hosted=False) if fingerprint else ([], [])
    shape = ["-DORCHARD_EFI_CHAIN"] if geometry else []
    if packing:
        if not geometry or fingerprint:
            raise ValueError("Transfer comparison requires only the geometry reader")
        shape.append("-DORCHARD_EFI_PACKING")
    if capture:
        if not packing:
            raise ValueError("USB capture requires a complete Surface survey")
        shape.append("-DORCHARD_EFI_CAPTURE")
    for unit, obj, policy in ((EFI, "cache.obj", ["-DORCHARD_EFI_CACHE", *extra, *shape]),
                              (GPU / "Vbios.cpp", "strict.obj", []),
                              (GPU / "Vbios.cpp", "survey.obj", ["-DORCHARD_EFI_CACHE_SURVEY", *shape])):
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


def test_host(edk, work, *, fingerprint=False, geometry=False, packing=False, capture=False):
    inc = edk / "MdePkg/Include"
    flags = ["/usr/bin/xcrun", "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-O1", "-fshort-wchar",
             "-I", inc, "-I", inc / "X64"]
    if geometry:
        flags.append("-DORCHARD_EFI_CHAIN")
    if packing:
        flags.append("-DORCHARD_EFI_PACKING")
    if capture:
        flags.append("-DORCHARD_EFI_CAPTURE")
    run([*flags, "-DORCHARD_EFI_CACHE_SURVEY", "-c", GPU / "Vbios.cpp", "-o", "survey.o"], work)
    extra, objs = digest_objects(["/usr/bin/xcrun", "clang"], edk, work, hosted=True) if fingerprint else ([], [])
    run([*flags, "-DORCHARD_TEST_EFI_CACHE", "-DORCHARD_EFI_CACHE", "survey.o", *extra, *objs,
         ROOT / "tests/gp106_efi_cache.cpp", ROOT / "tests/gp106_vbios.cpp",
         GPU / "Vbios.cpp", GPU / "Devinit.cpp", "-o", "host"], work)
    run(["./host", "--efi-cache"], work)


def virtual_card(label):
    # Two virtual bridges place the test function at segment 0, bus 2.
    if label not in ("short", "fixture"):
        raise ValueError("Unexpected generated card")
    return ["-device", "pci-bridge,id=upstream,chassis_nr=1,addr=4",
            "-device", "pci-bridge,bus=upstream,id=secondary,chassis_nr=2,addr=0",
            "-device", "pci-testdev,bus=secondary,addr=0,romfile=" + label + ".rom,rombar=1"]


def clock_files(label, app):
    if label not in (*EXPECTED, "absent", "direct", "return"):
        raise ValueError("Unexpected Clock test")
    verify(app)
    if sha256(app).hexdigest() != APP_HASH:
        raise ValueError("Cache application does not match the reviewed build")
    files = {"gpu/check": CLOCK_CHECK}
    if label != "absent":
        files["gpu/cache.efi"] = app
    if label not in ("direct", "return"):
        files["boot/grub/grub.cfg"] = b"configfile /gpu/check\n"
    return files


def home_files(label, app, *, wireless=False, share=False, ready=False, peer=False):
    from stage_home import HOME, CACHE
    verify(app)
    if (share and not wireless) or (ready and not share) or (peer and not ready):
        raise ValueError("Invalid primary profile selection")
    profile, expected = HOME, CACHE
    if peer:
        from stage_wireless import PEER, PEER_CACHE
        profile, expected = PEER, PEER_CACHE
    elif ready:
        from stage_wireless import READY, READY_CACHE
        profile, expected = READY, READY_CACHE
    elif wireless:
        from stage_wireless import WIRELESS, SHARE
        profile = SHARE if share else WIRELESS
    if label not in (*EXPECTED, "absent") or (len(app), sha256(app).hexdigest()) != expected:
        raise ValueError("Unexpected Home case or cache application")
    files = {profile.slug + ".cfg": profile.shortcut}
    if peer:
        from gp106_capture import ARMED, NAME
        files[NAME] = ARMED
    if label != "absent":
        files[f"SB2/{profile.slug}/Cache.efi"] = app
    return files


def check_return(label, serial, stamp, *, home=False, wireless=False, share=False, ready=False, peer=False):
    expected = EXPECTED.get(label)
    ran_check = label not in ("direct", "return")
    if (label not in (*EXPECTED, "absent", "direct", "return") or len(serial) > 1024*1024 or
            (home and not ran_check) or (wireless and not home) or (share and not wireless) or
            (ready and not share) or (peer and not ready)):
        raise ValueError("Unknown cache test or oversized console")
    resumes = (RESUME, HOME_RESUME, WIFI_RESUME, SHARE_RESUME, READY_RESUME, PEER_RESUME)
    resume = resumes[sum(map(bool, (home, wireless, share, ready, peer)))]
    marker = serial.find(resume)
    lines = serial[:marker].splitlines() if marker >= 0 else []
    show_hash = not home and label == "fixture"
    show_size = home and label == "fixture"
    if (serial.count(resume) != int(ran_check)
            or any(other in serial for other in resumes if other != resume)
            or serial.count(REPORT) != int(expected is not None)
            or (expected and not any(line.endswith(REPORT + expected) for line in lines))
            or serial.count(b"E0 count ") != int(show_size)
            or (show_size and not any(line.endswith(GEOMETRY) for line in lines))
            or serial.count(b"DEVINIT comparison: ") != int(ready and show_size)
            or (ready and show_size and not any(line.endswith(PACKING) for line in lines))
            or serial.count(b"Cache SHA256: ") != int(show_hash)
            or (show_hash and not any(line.endswith(b"Cache SHA256: " + stamp) for line in lines))):
        raise ValueError("Unexpected cache report in GRUB test: " + label)


def media_digest(image, *, slot):
    if not slot:
        return sha256(image.read_bytes()).digest()
    from gp106_capture import NAME
    from pyfatfs.PyFatFS import PyFatFS
    with PyFatFS(str(image), read_only=True) as disk:
        return {path: sha256(disk.readbytes(path)).digest() for path in disk.walk.files()
                if path.lstrip("/") != NAME}


def clock_handoff(qemu, bios, work, app, llvm, archive, grub_dir, *, home=False, wireless=False, share=False,
                  ready=False, peer=False):
    from io import BytesIO
    import zipfile
    import check_mapper_vm as vm

    data = vm.archive_data(archive)
    grub = vm.grub_files(grub_dir)
    blank = vm.firmware(bios, "edk2-i386-vars.fd.bz2", vm.STORE)
    (work / "vars.fd").write_bytes(vm.seeded(blank))
    trial = vm.observer(work, llvm, alternate=True)
    control = vm.observer(work, llvm)
    stamp = sha256((work / "fixture.rom").read_bytes()).hexdigest().encode("ascii")
    name = "home" if home else "clock"
    cases = ("absent", "empty", "short", "fixture")
    with zipfile.ZipFile(BytesIO(data)) as z:
        for label in cases if home else ("direct", *cases, "return"):
            card = None if label == "empty" else "short" if label == "short" else "fixture"
            disk = vm.media(work, z, control, True, "nvram.plist", False, grub=grub, trial=trial,
                            wireless=wireless, share=share, ready=ready, peer=peer, **{name: (label, app)})
            slot = peer and label != "absent"
            before = media_digest(disk, slot=slot)
            console = work / "serial.log"
            console.unlink(missing_ok=True)
            result = vm.guest(qemu, bios, work, disk, cache_fixture=card, virtual_usb=peer)
            if (result != b"trial:new:ram\n" or media_digest(disk, slot=slot) != before
                    or not vm.retained((work / "vars.fd").read_bytes(), len(blank))):
                raise ValueError("Unexpected loader, media or variable result: " + label)
            check_return(label, console.read_bytes(), stamp, home=home, wireless=wireless, share=share,
                         ready=ready, peer=peer)
            if peer:
                from gp106_capture import check_guest
                check_guest(disk, label, (work / "fixture.rom").read_bytes() if label == "fixture" else None)
                if label == "fixture":
                    # A second pass with a different result must not overwrite the first.
                    saved = sha256(disk.read_bytes()).digest()
                    again = vm.guest(qemu, bios, work, disk, cache_fixture="short", virtual_usb=True)
                    if (again != result or sha256(disk.read_bytes()).digest() != saved or
                            not vm.retained((work / "vars.fd").read_bytes(), len(blank))):
                        raise ValueError("Unexpected USB replay or loader change")
                    check_return("short", console.read_bytes(), stamp, home=True, wireless=True, share=True,
                                 ready=True, peer=True)
                    print("Repeated boot preserved the first capture byte-for-byte.", flush=True)
            disk.unlink()
            title = "Peer" if peer else "Ready" if ready else "Share" if share else "Wi-Fi" if wireless else name.title()
            print(f"{title} VM {label}: expected report and trial loader. Boot files and arguments unchanged.",
                  flush=True)


def guest(qemu, bios, work, app, *, fingerprint=False, geometry=False, packing=False, capture=False):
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
        if capture:
            from gp106_capture import ARMED, NAME, check_guest
            disk.writebytes(NAME, ARMED)
    # Only generated images and devices. No passthrough or network.
    args = [qemu, "-no-user-config", "-nodefaults", "-machine", "pc,accel=tcg",
            "-cpu", "qemu64,tcg-cpuid=on", "-m", "384", "-smp", "1", "-L", bios,
            "-display", "none", "-monitor", "none", "-nic", "none", "-no-reboot",
            "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=code.fd",
            "-drive", "if=pflash,unit=1,format=raw,file=vars.fd",
            "-drive", "if=ide,index=0,format=raw,snapshot=on,file=cache.img"]
    if capture:
        original = image.read_bytes()
        args[-2:] = ["-drive", "if=none,id=stick,format=raw,file=cache.img", "-device", "qemu-xhci,id=bus",
                     "-device", "usb-storage,bus=bus.0,drive=stick"]
    emulate(args, work, "empty", EXPECTED["empty"])
    if capture:
        check_guest(image, "empty")
    if not (fingerprint or geometry):
        return
    for label in ("fixture", "short"):
        fixture = subprocess.check_output(["./host", "--efi-" + label], cwd=work, timeout=60)
        if len(fixture) != 0x80000 or fixture[:2] != b"\x55\xaa":
            raise ValueError("Expected a generated 512 KiB test image")
        filename = label + ".rom"
        with (work / filename).open("xb") as output:
            output.write(fixture)
        (work / "vars.fd").write_bytes(blank)
        stamp = None
        if fingerprint and label == "fixture":
            stamp = b"Cache SHA256: " + sha256(fixture).hexdigest().encode("ascii")
        shape = geometry and label == "fixture"
        if packing and shape:
            stamp = PACKING
        if capture:
            image.write_bytes(original)
        emulate([*args, *virtual_card(label)], work, label, EXPECTED[label], stamp, geometry=shape)
        if capture:
            check_guest(image, label, fixture if shape else None)


def emulate(args, work, label, expected, stamp=None, *, geometry=False):
    log = work / (label + ".log")
    args = [*args, "-serial", "file:" + log.name]
    with subprocess.Popen(args, cwd=work, stdin=subprocess.DEVNULL) as vm:
        try:
            deadline = time.monotonic() + 150
            while vm.poll() is None and time.monotonic() < deadline:
                if log.is_file() and log.stat().st_size > 1024*1024:
                    raise ValueError("Unexpected virtual console size")
                if log.is_file():
                    serial = log.read_bytes()
                    prefix = REPORT
                    if (prefix + expected in serial and (not stamp or stamp in serial)
                            and (not geometry or GEOMETRY in serial)):
                        print(f"OVMF {label}: expected cache result. No real hardware.")
                        return
                    if prefix in serial and b"\n" in serial.split(prefix, 1)[1] and prefix + expected not in serial:
                        raise ValueError("Unexpected virtual cache result: " +
                                         repr(serial.split(prefix, 1)[1].split(b"\n", 1)[0][:80]))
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
    parser.add_argument("--clock-boot", nargs=2, type=Path, metavar=("OC_ARCHIVE","GRUB_DIR"),
                        help="Test return through GRUB to Clock in the virtual machine")
    parser.add_argument("--fingerprint", action="store_true",
                        help="Report the SHA-256 of a matching full-size Surface RAM cache only")
    parser.add_argument("--geometry", action="store_true",
                        help="Require ordered banks and report count and placement estimates")
    parser.add_argument("--packing", action="store_true",
                        help="Compare DEVINIT sources and transfer spans in a complete geometry cache")
    parser.add_argument("--capture", action="store_true",
                        help="Build the one-use USB reader. Does not provision or open physical media")
    parser.add_argument("--home-boot", nargs=2, type=Path, metavar=("OC_ZIP", "GRUB_DIR"),
                        help="Test the Home selector and geometry report in an isolated virtual boot")
    parser.add_argument("--wifi-boot", nargs=2, type=Path, metavar=("OC_ZIP", "GRUB_DIR"),
                        help="Test the Wi-Fi selector and geometry report in an isolated virtual boot")
    parser.add_argument("--share-boot", nargs=2, type=Path, metavar=("OC_ZIP", "GRUB_DIR"),
                        help="Test the Share selector and geometry report in an isolated virtual boot")
    parser.add_argument("--ready-boot", nargs=2, type=Path, metavar=("OC_ZIP", "GRUB_DIR"),
                        help="Test the Ready selector and packing comparison in an isolated virtual boot")
    parser.add_argument("--peer-boot", nargs=2, type=Path, metavar=("OC_ZIP", "GRUB_DIR"),
                        help="Test Peer with a virtual USB slot, GRUB and the trial loader")
    parser.add_argument("--keep", action="store_true", help="Retain the test application under build only")
    args = parser.parse_args()
    if os.getuid() == 0 or os.geteuid() == 0 or bool(args.qemu) != bool(args.bios):
        parser.error("Run unprivileged. Provide both --qemu and --bios or neither")
    if sum(map(bool, (args.home_boot, args.clock_boot, args.wifi_boot, args.share_boot, args.ready_boot,
                     args.peer_boot))) > 1:
        parser.error("Use one isolated boot selector")
    if args.clock_boot and (not args.qemu or not args.fingerprint or args.geometry or args.home_boot):
        parser.error("--clock-boot requires --qemu, --bios and only --fingerprint")
    if args.ready_boot and not args.packing:
        parser.error("--ready-boot requires --geometry --packing")
    if args.peer_boot and not args.capture:
        parser.error("--peer-boot requires --capture")
    primary_boot = args.peer_boot or args.ready_boot or args.share_boot or args.wifi_boot or args.home_boot
    if args.capture and (not args.packing or (primary_boot and not args.peer_boot)):
        parser.error("--capture requires --geometry --packing without a legacy boot selector")
    if args.packing and (not args.geometry or args.fingerprint or args.clock_boot or
                         (primary_boot and not (args.ready_boot or args.peer_boot))):
        parser.error("--packing requires --geometry and only supports Ready or Peer")
    if primary_boot and (not args.qemu or not args.geometry or args.fingerprint):
        parser.error("Primary selectors require --qemu, --bios and --geometry without --fingerprint")
    llvm, edk = args.llvm.resolve(strict=True), args.edk.resolve(strict=True)
    folder = ROOT / "build"
    folder.mkdir(exist_ok=True)
    if folder.is_symlink() or folder.resolve() != folder:
        raise ValueError("Expected a local build directory")
    with tempfile.TemporaryDirectory(dir=folder, prefix="gp106-cache.") as temp:
        work = Path(temp)
        options = dict(fingerprint=args.fingerprint, geometry=args.geometry, packing=args.packing,
                       capture=args.capture)
        app = build(llvm, edk, work, **options)
        test_host(edk, work, **options)
        if args.qemu:
            guest(args.qemu.resolve(strict=True), args.bios.resolve(strict=True), work, app, **options)
            if args.clock_boot or primary_boot:
                clock_handoff(args.qemu.resolve(strict=True), args.bios.resolve(strict=True),
                              work, app, llvm, *(primary_boot or args.clock_boot),
                              home=bool(primary_boot),
                              wireless=bool(args.wifi_boot or args.share_boot or args.ready_boot or args.peer_boot),
                              share=bool(args.share_boot or args.ready_boot or args.peer_boot),
                              ready=bool(args.ready_boot or args.peer_boot), peer=bool(args.peer_boot))
        if args.keep:
            out = Path(tempfile.mkdtemp(dir=folder, prefix="gp106-app.")) / "Cache.efi"
            with out.open("xb") as handle:
                handle.write(app)
            print(out.relative_to(ROOT))
    print("No firmware, boot selection or installed driver changed.")


if __name__ == "__main__":
    main()
