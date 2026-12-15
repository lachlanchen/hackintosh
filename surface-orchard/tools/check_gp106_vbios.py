"""Offline GP106 ROM metadata check. No device, firmware upload or output image."""
import argparse
import os
from pathlib import Path
import stat
import subprocess
import tempfile

from check_gp106_channel import pinned

ROOT = Path(__file__).resolve().parents[1]
READERS = {
    "base.c": ("46ed30acc887a81f9f7f6e1e13ebaf1eb89f61d4e4f9461b3bf88eb65e722541",
                "nvbios_addr nvbios_rd08 nvbios_rd16 nvbios_rd32 nvbios_checksum nvbios_findstr"),
    "pcir.c": ("c588c19ce5a8e2970f0f38afca2e3f730a4da415b4342f6ff02fc829460539cb",
                "nvbios_pcirTe nvbios_pcirTp"),
    "npde.c": ("d74ca5ea0b063a378097bf50e41fdc61bcc4966f7aaa8c0f0e7fac8eccfb2e16",
                "nvbios_npdeTe nvbios_npdeTp"),
    "image.c": ("52da790d1fe46c8a47cb933558b0991e334fe8dda8a303550e396fded0f5423d",
                 "nvbios_imagen nvbios_image"),
    "bit.c": ("955da1bbd3288f978830d2d713406cbfe2929627a36769354fac8515495a9af8",
               "bit_entry"),
    "pmu.c": ("3f55b85a1e01cb1dc4e59b0d8d68bf6c9f2625046c5d251f283b3905ce41df41",
               "nvbios_pmuTe nvbios_pmuEe nvbios_pmuEp nvbios_pmuRm"),
}


def reference(nouveau, tmp, flags):
    parts = []
    for path, (digest, names) in READERS.items():
        src = pinned(nouveau/"nvkm"/"subdev"/"bios"/path, digest).decode()
        for name in names.split():
            pos = src.index("\n"+name+"(")
            start = src.rindex("\n", 0, pos)
            parts.append(src[start:src.index("\n}", pos)+2])
    (tmp/"operations.h").write_text("".join(parts)+"\n")
    obj = tmp/"reference.o"
    subprocess.run(["/usr/bin/clang", "-std=c11", *flags, "-I", tmp, "-c",
                    ROOT/"tests/gp106_vbios_reference.c", "-o", obj], timeout=600, check=True)
    return ["-DORCHARD_VBIOS_REFERENCE", obj]


def read_saved(path):
    before = path.lstat()
    if not stat.S_ISREG(before.st_mode) or not 512 <= before.st_size <= 2 * 1024 * 1024:
        raise ValueError("Expected a saved, regular ROM file of 512 bytes to 2 MiB")
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW), "rb") as stream:
        if not os.path.samestat(before, os.fstat(stream.fileno())):
            raise ValueError("Input file replaced")
        data = stream.read(before.st_size + 1)
        after = os.fstat(stream.fileno())
        if len(data) != before.st_size or after.st_mtime_ns != before.st_mtime_ns:
            raise ValueError("Input file changed")
    return data


def nvgpu_reference(folder, tmp, flags):
    src = pinned(folder/"common"/"vbios"/"bios.c",
                 "bc1fc018fb16bacd11212e416e04efe0eee032141bee8b4857b850b8f56f82fb").decode()
    types = src[src.index("struct falcon_ucode_table_hdr_v1 {"):src.index("struct pci_exp_rom {")]
    readers = src[src.index("static void nvgpu_bios_parse_devinit_appinfo("):
                  src.index("static int nvgpu_bios_parse_falcon_ucode_table(")]
    (tmp/"nvgpu.h").write_text(types + readers)
    obj = tmp/"nvgpu.o"
    subprocess.run(["/usr/bin/clang", "-std=c11", *flags, "-I", tmp, "-c",
                    ROOT/"tests/gp106_vbios_nvgpu.c", "-o", obj], timeout=600, check=True)
    return ["-DORCHARD_VBIOS_NVGPU", obj]


def check(nouveau, image, nvgpu=None):
    data = read_saved(image) if image else None
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all"]
        extra = reference(nouveau, work, flags) if nouveau else []
        if nvgpu:
            extra.extend(nvgpu_reference(nvgpu, work, flags))
        exe = work/"check"
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags,
                        ROOT/"tests/gp106_vbios.cpp", ROOT/"gpu/gp106/Vbios.cpp",
                        *extra, "-o", exe], timeout=600, check=True)
        subprocess.run([exe], timeout=600, check=True)
        if data is not None:
            return subprocess.run([exe, "--saved"], input=data, timeout=60).returncode
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, help="Linux v6.12 drivers/gpu/drm/nouveau")
    parser.add_argument("--nvgpu", type=Path, help="linux-nvgpu 25bddffb drivers/gpu/nvgpu")
    parser.add_argument("--image", type=Path, help="Previously saved ROM, not a live device")
    args = parser.parse_args()
    try:
        raise SystemExit(check(args.reference, args.image, args.nvgpu))
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
