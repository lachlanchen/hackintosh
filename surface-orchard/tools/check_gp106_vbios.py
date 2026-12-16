"""GP106 ROM metadata and synthetic transfer check. No GPU, upload or output image."""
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


def devinit_reference(folder, tmp):
    def source(path):
        digests = {
            "gp106/bios_gp106.c":
                "17dbbbec8e230e007625cd64316422a8dadd9607cf109a7bcbbbe3daa1c4ab15",
            "gk20a/flcn_gk20a.c":
                "8c3a90e7a769c664a7f734e878211162e1bbe5d06a9484145d6de1367b0f0ae0",
            "include/nvgpu/hw/gp106/hw_falcon_gp106.h":
                "55159b9de0a4996bdcdf748a5e72033a5530bc1faf880810b52531113c2f4637",
            "include/nvgpu/hw/gp106/hw_pwr_gp106.h":
                "4666a4b4d7cb87245a20ede38a3f6b15a9119e82887e9187278460acb426105c",
            "include/nvgpu/hw/gp106/hw_top_gp106.h":
                "ce1e8f2a41aa5c67ffb3037aee2646b144e208ffc8e6b47c5ffc00dfaa85e049",
        }
        return pinned(folder/path, digests[path]).decode()

    # Extract only the transfer and completion path. No ROM access, PCI
    # discovery, driver startup or external firmware is part of this fixture.
    chip = source("gp106/bios_gp106.c")
    falcon = source("gk20a/flcn_gk20a.c")
    block = falcon[falcon.index("static int gk20a_flcn_copy_to_imem("):
                   falcon.index("static int gk20a_falcon_bootstrap(")]
    start = chip.index("static void upload_code(")
    code = chip[start:chip.index("int gp106_bios_init(")]
    defines = [line for line in chip.splitlines() if line.startswith("#define PMU_BOOT_TIMEOUT_")]
    if len(defines) != 2:
        raise ValueError("Unexpected GP106 timeouts")
    (tmp/"devinit.h").write_text("\n".join(defines) + "\n" + block + code)
    headers = {
        "falcon": "imemc_r imemc_offs_f imemc_blk_f imemc_aincw_f imemc_secure_f imemt_r imemd_r",
        "pwr": ("dmemc_r dmemc_offs_f dmemc_blk_f dmemc_aincw_f dmemd_r cpuctl_r cpuctl_halt_intr_v "
                "imemc_r imemd_r imemt_r hwcfg_imem_size_v hwcfg_dmem_size_v "
                "engine_r engine_reset_true_f engine_reset_false_f idlestate_r dmactl_r "
                "dmactl_imem_scrubbing_m dmactl_dmem_scrubbing_m hwcfg_r"),
        "top": "scratch1_r scratch1_devinit_completed_v",
    }
    functions = []
    for name, fields in headers.items():
        src = source(f"include/nvgpu/hw/gp106/hw_{name}_gp106.h")
        prefix = "top_" if name == "top" else name + "_falcon_"
        for field in fields.split():
            pos = src.index(f"static inline u32 {prefix}{field}(")
            functions.append(src[pos:src.index("\n}", pos) + 2])
    (tmp/"registers.h").write_text("\n".join(functions) + "\n")


def power_reference(folder, tmp, flags):
    # Build only the pinned PPWR control functions, against the same
    # in-memory driver model as the transfer reference. No device I/O.
    def read(path, digest):
        return pinned(folder/path, digest).decode()

    pmu = read("common/pmu/pmu.c", "950819614fcd9667703ba099ebb4ff75f0fae6498a26847eb18e1a4935f98304")
    falcon = read("gk20a/flcn_gk20a.c", "8c3a90e7a769c664a7f734e878211162e1bbe5d06a9484145d6de1367b0f0ae0")
    reset = read("gp106/pmu_gp106.c", "7d4ad716018bcac656e2369d35fc19e5e611e1df0030e3f6d6608ca503cdbcfa")
    hal = read("gp106/hal_gp106.c", "3bd6309a9bffdd192e7833b06391bc986f6bb70b673c3f5cfaf300ed598def50")
    binding = read("gp106/flcn_gp106.c", "e34c1484c00ed2a93c49b5b6a251c46625c5a045a24fbe3ae25310c297e0041b")
    common = read("common/falcon/falcon.c", "ae9201e3f0f6022f90022ad624fad96db82bae3a00b79cceda4313f12ed5946f")
    hw = read("include/nvgpu/hw/gp106/hw_falcon_gp106.h",
              "55159b9de0a4996bdcdf748a5e72033a5530bc1faf880810b52531113c2f4637")
    if (".reset_engine = gp106_pmu_engine_reset," not in hal or
            ".is_engine_in_reset = gp106_pmu_is_engine_in_reset," not in hal or
            "flcn_eng_dep_ops->reset_eng = nvgpu_pmu_reset;" not in binding):
        raise ValueError("Unexpected GP106 PMU binding")

    def function(s, signature):
        start = s.index(signature)
        return s[start:s.index("\n}", start)+2]

    names = ("irqsclr_r irqstat_r irqstat_halt_true_f idlestate_r idlestate_ext_busy_v "
             "idlestate_falcon_busy_v cpuctl_r cpuctl_startcpu_f cpuctl_hreset_f "
             "dmactl_r dmactl_dmem_scrubbing_m dmactl_imem_scrubbing_m dmactl_require_ctx_f "
             "bootvec_r bootvec_vec_f")
    parts = [function(hw, "static inline u32 falcon_falcon_"+key+"(") for key in names.split()]
    parts.extend(function(falcon, sig) for sig in (
        "static bool gk20a_is_falcon_idle(", "static bool gk20a_is_falcon_scrubbing_done(",
        "static int gk20a_flcn_reset(", "static int gk20a_falcon_bootstrap(",
        "static bool gk20a_flcn_clear_halt_interrupt_status("))
    parts.extend((function(reset, "bool gp106_pmu_is_engine_in_reset("),
                  function(reset, "int gp106_pmu_engine_reset("),
                  function(pmu, "static int pmu_enable_hw("),
                  function(pmu, "static int pmu_enable("),
                  function(pmu, "int nvgpu_pmu_reset("),
                  function(common, "int nvgpu_flcn_reset(")))
    (tmp/"pmu_steps.h").write_text("\n".join(parts)+"\n")
    obj = tmp/"power.o"
    subprocess.run(["/usr/bin/clang", "-std=c11", *flags, "-I", tmp, "-c",
                    ROOT/"tests/gp106_pmu_reference.c", "-o", obj], timeout=600, check=True)
    return ["-DORCHARD_PMU_REFERENCE", obj]


def nvgpu_reference(folder, tmp, flags):
    devinit_reference(folder, tmp)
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


def check(nouveau, image, nvgpu=None, sequence=False):
    if sequence and image:
        raise ValueError("The PPWR sequence comparison accepts generated images only")
    data = read_saved(image) if image else None
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all"]
        extra = reference(nouveau, work, flags) if nouveau else []
        if nvgpu:
            extra.extend(nvgpu_reference(nvgpu, work, flags))
            if sequence:
                extra.extend(power_reference(nvgpu, work, flags))
        if sequence:
            extra.extend(["-DORCHARD_PMU_SEQUENCE", ROOT/"gpu/gp106/PmuSequence.cpp"])
        exe = work/"check"
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags,
                        ROOT/"tests/gp106_vbios.cpp", ROOT/"gpu/gp106/Vbios.cpp",
                        ROOT/"gpu/gp106/Devinit.cpp",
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
    parser.add_argument("--sequence", action="store_true", help="Also check synthetic PPWR control transitions")
    args = parser.parse_args()
    try:
        raise SystemExit(check(args.reference, args.image, args.nvgpu, args.sequence))
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
