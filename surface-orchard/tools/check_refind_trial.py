"""Compare the actual unloaded Ubuntu /boot trial through rEFInd 0.12.0's ext4 reader."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import tarfile
import tempfile
import uuid

from ext4_aperture import ROOT
from prepare_live_check import disk
from publish_aperture_linux import inventory

SRC_HASH = "7bb8505bc9ff87a7b6de38bf9a91d46f4d613b30031d5eb088a4d791a31eb7c4"


def build(archive, tmp):
    with archive.open("rb") as f:
        if hashlib.file_digest(f,"sha256").hexdigest() != SRC_HASH:
            raise ValueError("Not the reviewed Debian 0.12.0 source archive")
        f.seek(0)
        with tarfile.open(fileobj=f,mode="r:gz") as src:
            prefix = "refind-0.12.0/filesystems/"
            for member in src:
                if not member.name.startswith(prefix) or not member.isfile():
                    continue
                rel = member.name[len(prefix):]
                if not re.fullmatch(r"(?:test/)?[a-zA-Z0-9_]+\.[ch]",rel):
                    continue
                dst = tmp/rel
                dst.parent.mkdir(exist_ok=True)
                dst.write_bytes(src.extractfile(member).read())
    # The old POSIX test adapter uses a 32-bit callback; the core requires 64.
    # Firmware-only device cache teardown has no counterpart in the POSIX host.
    host = tmp/"test/fsw_posix.c"
    text = host.read_text()
    old = "fsw_posix_read_block(struct fsw_volume *vol, fsw_u32 phys_bno"
    if text.count(old) != 2:
        raise ValueError("Unexpected block read adapter")
    host.write_text(text.replace(old,old.replace("fsw_u32","fsw_u64")))
    exe = tmp/"compare"
    subprocess.run(["/usr/bin/cc","-O2","-std=gnu11","-DHOST_POSIX","-DFSTYPE=ext4",
                    "-DEFIAPI=","-D_FSW_EFI_H_","-Dfsw_efi_clear_cache()=((void)0)","-I.",
                    "fsw_core.c","fsw_lib.c","fsw_ext4.c",host,
                    ROOT/"tests/refind_ext4_compare.c","-o",exe],cwd=tmp,check=True)
    return exe


def boot_identity(device, b, fstab):
    rows = [line.partition("#")[0].split() for line in fstab.splitlines()]
    matches = [r for r in rows if len(r) >= 3 and r[1] == "/boot"]
    if (not re.fullmatch(r"/dev/disk\d+s\d+",device) or b.get("Internal") is not True or b.get("Content") != "Linux Filesystem"
            or b.get("DeviceNode") != device or b.get("VolumeName") != "boot" or b.get("MountPoint")
            or len(matches) != 1 or matches[0][0].lower() != "uuid="+b["VolumeUUID"].lower()
            or matches[0][2] != "ext4" or not 0 < b["Size"] <= 2*1024**3):
        raise ValueError("Require the unmounted physical Ubuntu /boot named by fstab")
    return uuid.UUID(b["VolumeUUID"]), b["Size"]


def partition(device, installed):
    root = disk(installed)
    if (root.get("Internal") is not True or root.get("FilesystemType") != "ufsd_ExtFS"
            or root.get("MountPoint") != str(installed)
            or installed.stat().st_dev != os.stat(root["DeviceNode"]).st_rdev):
        raise ValueError("Not the mounted internal Ubuntu installation")
    return boot_identity(device,disk(device),(installed/"etc/fstab").read_text())


def run(device, installed, archive):
    ident, size = partition(device,installed)
    spec = json.loads((installed/"home/lachlan/Orchard-GPU-Trial/handoff.json").read_bytes())
    if spec["root_uuid"] != disk(installed)["VolumeUUID"].lower():
        raise ValueError("Wrong Ubuntu handoff")
    root = ROOT/"private/gp106-aperture"
    expected = spec["passive"] | spec["delta"]
    if (not expected or inventory(root) != expected or
            any(not k.isascii() or "\n" in k or k.startswith(("/", "-")) for k in expected)):
        raise ValueError("Local reference differs from the staged handoff")
    driver = ROOT/"private/efi-2026-11-26/EFI/1/drivers_x64/ext4_x64.efi"
    if "rEFInd 0.12.0 ext4 File System Driver".encode("utf-16le") not in driver.read_bytes():
        raise ValueError("Unknown rEFInd driver version")
    with tempfile.TemporaryDirectory(dir=ROOT/"private") as work:
        tmp = Path(work)
        exe = build(archive,tmp)
        if shutil.disk_usage(tmp).free < size + 256*1024**2:
            raise ValueError("Not enough space for private partition copy")
        image = tmp/"boot.ext4"
        # dd only opens the source for reading. stdout is a new regular file
        # inside a mode-0700 temporary directory, never a device.
        with image.open("xb") as out:
            subprocess.run(["sudo","-n","/bin/dd","if="+device.replace("/dev/disk","/dev/rdisk"),
                            "bs=1m"],stdout=out,stderr=subprocess.PIPE,check=True,timeout=120)
        if partition(device,installed) != (ident,size) or image.stat().st_size != size:
            raise ValueError("Partition changed during copy")
        with image.open("rb") as f:
            f.seek(1024); sb = f.read(1024)
        if sb[56:58] != b"\x53\xef" or sb[104:120] != ident.bytes:
            raise ValueError("Image superblock mismatch")
        subprocess.run([exe,image,*sorted(expected)],cwd=root,check=True,timeout=90)
        # A different first byte in the reference must not yield a pass.
        wrong = tmp/"negative"
        wrong.mkdir()
        (wrong/"OpenCore.efi").write_bytes(b"not the reviewed loader")
        probe = subprocess.run([exe,image,"OpenCore.efi"],cwd=wrong,capture_output=True,timeout=10)
        if probe.returncode != 1:
            raise ValueError("Mismatch control did not reject different data")
        if inventory(root) != expected:
            raise ValueError("Reference changed during comparison")
        print(f"{len(expected)} files match through the rEFInd ext4 source reader; mismatch control rejected.")
        print("ext4 flags (compat/incompat/ro):", "/".join(hex(x) for x in struct.unpack_from("<3I",sb,92)))
        print("No EFI binary executed; no GPU access, NVRAM edit or partition write.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("device")
    p.add_argument("installed",type=Path)
    p.add_argument("archive",type=Path)
    a = p.parse_args()
    if os.getuid() == 0:
        p.error("Run as desktop user. Only the OS partition reader uses sudo.")
    run(a.device,a.installed,a.archive)
