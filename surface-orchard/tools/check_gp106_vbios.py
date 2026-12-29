"""GP106 ROM metadata and synthetic transfer check. No GPU, upload or output image."""
import argparse
from hashlib import sha256
from hmac import compare_digest
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import tempfile

from check_gp106_channel import pinned

ROOT = Path(__file__).resolve().parents[1]
BOARD_BYTES = 0x90000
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


def _unchanged(before, after):
    return os.path.samestat(before, after) and (
        before.st_size, before.st_mtime_ns, before.st_ctime_ns, before.st_nlink
    ) == (after.st_size, after.st_mtime_ns, after.st_ctime_ns, after.st_nlink)


def read_saved(path):
    before = path.lstat()
    if not stat.S_ISREG(before.st_mode) or not 512 <= before.st_size <= 2 * 1024 * 1024:
        raise ValueError("Expected a saved, regular ROM file of 512 bytes to 2 MiB")
    with os.fdopen(os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW), "rb") as stream:
        if not os.path.samestat(before, os.fstat(stream.fileno())):
            raise ValueError("Input file replaced")
        data = stream.read(before.st_size + 1)
        after = os.fstat(stream.fileno())
        if len(data) != before.st_size or not _unchanged(before, after) or not _unchanged(before, path.lstat()):
            raise ValueError("Input file changed")
    return data


def compare_saved(image, reference, expected):
    """Byte comparison only. No authority to boot or derive a new reference."""
    if (not image or not reference or not isinstance(expected, str) or
            not re.fullmatch(r"[a-fA-F0-9]{64}", expected)):
        raise ValueError("Comparison requires two saved images and an independent SHA-256 digest")
    paths = image, reference
    board, known = (path.lstat() for path in paths)
    if any(not stat.S_ISREG(s.st_mode) or s.st_size != BOARD_BYTES for s in (board, known)):
        raise ValueError("Both saved images must be full 576 KiB files, with no padding or prefix added")
    if os.path.samestat(board, known) or board.st_nlink != 1 or known.st_nlink != 1:
        raise ValueError("Separate board and reference files required; no aliases or hard links")
    anchor = read_saved(reference)
    if not compare_digest(sha256(anchor).digest(), bytes.fromhex(expected)):
        raise ValueError("Reference does not match the supplied SHA-256 digest")
    data = read_saved(image)
    if any(not _unchanged(s, p.lstat()) for s, p in zip((board, known), paths)):
        raise ValueError("An input changed during the comparison")
    if not compare_digest(data, anchor):
        raise ValueError("Board and reference differ; no partial or padded matches")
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
                "dmactl_imem_scrubbing_m dmactl_dmem_scrubbing_m hwcfg_r irqstat_halt_true_f "
                "irqstat_exterr_true_f irqstat_swgen0_true_f exterrstat_r exterrstat_valid_m"),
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


def service_reference(read, function, hal, falcon, common):
    """Keep the PMU, master-controller and Falcon headers chip-specific."""
    if not all(name in hal for name in (
            ".get_irqdest = gk20a_pmu_get_irqdest,", ".pmu_enable_irq = gk20a_pmu_enable_irq,",
            ".intr_unit_config = mc_gp10b_intr_unit_config,", "gp106_slcg_pmu_load_gating_prod,",
            "gp106_blcg_pmu_load_gating_prod,")) or "flcn_ops->set_irq = gk20a_flcn_set_irq;" not in falcon:
        raise ValueError("Unexpected GP106 interrupt or clock binding")
    # These are upstream files in a local checkout, never downloaded by the test.
    irq = read("gk20a/pmu_gk20a.c",
              "20b60b4e2fddd82005512d4d1edc59f1a60516414f20c2fd9f0386f5a842b089")
    mc = read("common/mc/mc_gp10b.c",
             "62fb92ffef4a3931b576015b878db8c2b4ccf45402dee80a03774f879e1d2480")
    mc_hw = read("include/nvgpu/hw/gp10b/hw_mc_gp10b.h",
                "8ceac87daacacc1c1dbf2f170caacce22a6024ad69ee0484557557edd75bbc7d")
    mc_gp106 = read("include/nvgpu/hw/gp106/hw_mc_gp106.h",
                    "9933a63965f312303afc58ffab6ae7d5c26e18a79f220e437615983bdef3ac31")
    mask = read("include/nvgpu/hw/gk20a/hw_mc_gk20a.h",
               "188c5cdab2a8298b0f7baf612c69494882ffebee89d3a44bb51eaa228863b7b5")
    gates = read("common/clock_gating/gp106_gating_reglist.c",
                "850abfa4129b62b10d1f3255d400a51e1be563e84a9c09cda07d7b1fa71d7447")
    pwr = read("include/nvgpu/hw/gk20a/hw_pwr_gk20a.h",
              "2abff6c02a11b39aac66f866682eed4c3b58b391835ce603765d71b1bd4d209d")
    policy = read("common/power_features/cg/cg.c",
                 "918e34b8cd7e97f57c67d2006ae23067c381f9b0b315f16abf736a4785463a5e")
    idx = read("include/nvgpu/mc.h",
              "2cd9ebb70ae0befee2f52e39acd3d43917a66a93f5f34a55fa8e694366123a12")
    irq_hw = read("include/nvgpu/hw/gm20b/hw_falcon_gm20b.h",
                 "70783e62b4d5fd364919022afd0a1df7f1b4d3554c521b6d3a293a1e862908bb")
    master = read("include/nvgpu/gk20a.h",
                 "cf17cda3b4dba981b38dcbb52d131e9afd48e9bc395692c91994513542585a8e")
    parts = [line for doc, name in ((idx, "NVGPU_MC_INTR_"), (master, "MC_INTR_UNIT_"))
             for line in doc.splitlines() if line.startswith("#define "+name) and
             line.split()[1] in ("NVGPU_MC_INTR_STALLING", "NVGPU_MC_INTR_NONSTALLING",
                                 "MC_INTR_UNIT_ENABLE", "MC_INTR_UNIT_DISABLE")]
    if len(parts) != 4:
        raise ValueError("Missing master interrupt fields")
    sources = (
        (mc_gp106, ("mc_intr_en_r",)),
        (mc_hw, ("mc_intr_en_set_r", "mc_intr_en_clear_r")),
        (mask, ("mc_intr_mask_0_pmu_enabled_f", "mc_intr_mask_1_pmu_enabled_f")),
        (irq_hw, ("falcon_falcon_irqmset_r", "falcon_falcon_irqmclr_r", "falcon_falcon_irqdest_r")),
    )
    for source, names in sources:
        parts.extend(function(source, "static inline u32 "+key+"(") for key in names)
    fields = ("gptmr", "wdtmr", "mthd", "ctxsw", "halt", "exterr", "swgen0", "swgen1")
    for group in ("irqmset", "irqdest_host", "irqdest_target"):
        for field in fields if group == "irqmset" else (*fields, "ext"):
            parts.append(function(pwr, f"static inline u32 pwr_falcon_{group}_{field}_f("))
    parts.extend((function(mc, "void mc_gp10b_intr_unit_config("),
                  function(falcon, "static void gk20a_flcn_set_irq("),
                  function(common, "void nvgpu_flcn_set_irq("),
                  function(irq, "u32 gk20a_pmu_get_irqdest("),
                  function(irq, "void gk20a_pmu_enable_irq(")))
    for clock in ("slcg", "blcg"):
        name = f"gp106_{clock}_pmu"
        parts.append(function(gates, "static const struct gating_desc "+name+"[]")+";")
        parts.append(function(gates, "void "+name+"_load_gating_prod("))
        parts.append(function(policy, f"void nvgpu_cg_{clock}_pmu_load_enable("))
    return parts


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
    parts = service_reference(read, function, hal, falcon, common)
    parts.extend(function(hw, "static inline u32 falcon_falcon_"+key+"(") for key in names.split())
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
    header = pinned(folder/"include"/"nvgpu"/"bios.h",
                    "1836e360ec4bc37c13558c74d0d9950386f933d48ddc85504c2fd6a5e800ec4f").decode()
    # Exercise the full PCI -> BIT -> directory walk, not just a descriptor
    # at a fixture-provided offset. No platform I/O or performance tables.
    start = header.index("struct bit_token {")
    token = header[start:header.index("\n", header.index("} __packed;", start)) + 1]
    bit = src.index("static void nvgpu_bios_parse_bit(", src.index("void *nvgpu_bios_get_perf_table_ptrs("))
    (tmp/"nvgpu.h").write_text(
        token + src[src.index("#define BIT_HEADER_ID"):src.index("u32 nvgpu_bios_get_nvlink_config_data(")] +
        src[src.index("static void nvgpu_bios_parse_memory_ptrs("):src.index("void *nvgpu_bios_get_perf_table_ptrs(")] +
        src[bit:src.index("static u32 __nvgpu_bios_readbyte(", bit)])
    obj = tmp/"nvgpu.o"
    subprocess.run(["/usr/bin/clang", "-std=c11", *flags, "-I", tmp, "-c",
                    ROOT/"tests/gp106_vbios_nvgpu.c", "-o", obj], timeout=600, check=True)
    return ["-DORCHARD_VBIOS_NVGPU", obj]


def nvdriver_reference(folder, work):
    # e4159100: only the slice readers, DEVINIT parser and buffer packer.
    # Don't build the kernel crate or any code that touches a device.
    src = folder/"src/nvidia/src"
    readers = pinned(src/"le.rs", "915d5e41be5d7d8367180d385314b83ff2e45dad581fb10664900628b319154f")
    code = pinned(src/"gpu/vbios_devinit.rs",
                  "96abb7958cb963912a28f7f4945ef740dc75217a09dec97aa1762a466a1bd4a4")
    types = code[code.index(b"pub const MAX_DEVINIT_DMA_BYTES"):code.index(b"/// Decodes `REG_DEVINIT")]
    pack = code[code.index(b"fn rd16("):code.index(b"/// Exact `_nv000286rm`")]
    (work/"le.rs").write_bytes(readers)
    wrapper = (ROOT/"tests/gp106_nvdriver.rs").read_bytes()
    source = work/"compare.rs"
    source.write_bytes(wrapper+b"\n"+types+pack)
    lib = work/"libcompare.a"
    subprocess.run(["rustc", "--edition=2021", "--crate-type=staticlib", "-Dwarnings",
                    "-Copt-level=1", "-Coverflow-checks=yes", "-Cpanic=abort",
                    source, "-o", lib], cwd=work, timeout=120, check=True)
    return ["-DORCHARD_NVDRIVER_REFERENCE",lib]


def build_survey(work, flags):
    # Keep the permissive metadata walk in a different translation unit.
    survey = work / "survey.o"
    flags.extend(["-DORCHARD_EFI_CHAIN", "-DORCHARD_EFI_PACKING", "-DORCHARD_HOST_PREOS"])
    subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags, "-DORCHARD_EFI_CACHE_SURVEY",
                    "-c", ROOT/"gpu/gp106/Vbios.cpp", "-o", survey], timeout=180, check=True)
    return survey


def window_reader(work, *, lines=False):
    flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all"]
    survey = build_survey(work, flags)
    if lines:
        flags.append("-DORCHARD_PMU_LINES")
    exe = work / "review-window"
    subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags, "-DORCHARD_EFI_CACHE",
                    ROOT/"tools/gp106_saved_window.cpp", ROOT/"gpu/gp106/Vbios.cpp", survey,
                    "-o", exe], check=True, timeout=180)
    return exe


def review_window(path, *, sample=None):
    """A private copy and optionally a cached sample. Never submit a request."""
    info = path.lstat()
    if (not os.getuid() or os.getuid() != os.geteuid() or not stat.S_ISREG(info.st_mode)
            or info.st_uid != os.getuid() or info.st_nlink != 1 or info.st_mode & 0o077
            or info.st_size != BOARD_BYTES):
        raise ValueError("Expected a private 576 KiB board capture owned by this user")
    with tempfile.TemporaryDirectory() as tmp:
        original = sample() if sample is not None else None
        reader = window_reader(Path(tmp), lines=original.lines if original is not None else False)
        data = read_saved(path)
        if not _unchanged(info, path.lstat()) or len(data) != BOARD_BYTES:
            raise ValueError("Board file changed before review")
        if sample is None:
            result = subprocess.run([reader], input=data, timeout=20)
        else:
            report = struct.pack("<II", *original.words)
            result = subprocess.run([reader, "--cached-power"], input=data+report, stdout=subprocess.PIPE, timeout=20)
            if original != sample():
                raise ValueError("GP106 result changed during comparison. No new request.")
        if result.returncode not in (0, 77):
            result.check_returncode()
        if not _unchanged(info, path.lstat()):
            raise ValueError("Board file changed during review. Disregard the report.")
        if sample is not None:
            print(result.stdout.decode("ascii"), end="")
            return 77  # a comparison is never a programming grant
        return result.returncode


def check(nouveau, image, nvgpu=None, sequence=False, port=False, *, reference_rom=None,
          reference_sha256=None, proof=False, dmem_words=False, nvdriver=None, shadow=False, board_window=False):
    sequence = sequence or port
    comparing = reference_rom is not None or reference_sha256 is not None
    if board_window and (not shadow or not image):
        raise ValueError("Board-window comparison requires --shadow and a saved --image")
    if shadow and (nvgpu or sequence or comparing or proof or dmem_words or nvdriver):
        raise ValueError("Cache comparison is separate from layout approval and power checks")
    if nvdriver is not None and not (nouveau and nvgpu and dmem_words):
        raise ValueError("The Rust comparison needs --reference, --nvgpu and --dmem-words")
    if dmem_words and (image is not None or comparing or proof):
        raise ValueError("DMEM comparison accepts generated images only")
    if proof and (sequence or comparing or nouveau or nvgpu):
        raise ValueError("Proof replay is separate from reference comparison and power checks")
    if sequence and (image or comparing):
        raise ValueError("The PPWR sequence comparison accepts generated images only")
    if comparing:
        data = compare_saved(image, reference_rom, reference_sha256)
    else:
        data = read_saved(image) if image else None
    if board_window and len(data) != BOARD_BYTES:
        raise ValueError("A saved board window must be exactly 576 KiB")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all"]
        extra = reference(nouveau, work, flags) if nouveau else []
        if shadow:
            survey = build_survey(work, flags)
            extra.extend(["-DORCHARD_EFI_CACHE", "-DORCHARD_SAVED_SHADOW", survey])
        if nouveau and nvgpu:
            extra.append("-DORCHARD_BANK_REPLAY")
        if dmem_words:
            extra.append("-DORCHARD_DMEM_WORDS")
        if proof:
            extra.extend("-DORCHARD_BOARD_"+name for name in ("OWNER","MIRROR","SPAN","PROOF"))
            extra.append("-DORCHARD_REPLAY")
        if nvgpu:
            extra.extend(nvgpu_reference(nvgpu, work, flags))
            if sequence:
                extra.extend(power_reference(nvgpu, work, flags))
        if nvdriver is not None:
            extra.extend(nvdriver_reference(nvdriver, work))
        if sequence:
            extra.extend(["-DORCHARD_PMU_SEQUENCE", ROOT/"gpu/gp106/PmuSequence.cpp"])
        if port:
            from check_gp106_channel import launch
            cubin, _ = launch.training_image(ROOT/"gpu/step.sm61.cubin")
            (work/"OrchardStepImage.hpp").write_text(launch.extract(cubin).header(), encoding="ascii")
            header = ROOT/"build/pascal-launch/clc1c0qmd.h"
            (work/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
            for h in ("IOKit/pci/IOPCIDevice", "IOKit/IOMapper", "IOKit/IOMemoryDescriptor",
                      "mach/task", "kern/clock"):
                dest = work/(h+".h")
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.symlink_to(ROOT/"tests/gp106_probe_fixture.hpp")
            extra.extend(["-DORCHARD_PMU_PORT", "-I", work, ROOT/"gpu/gp106/PmuPort.cpp"])
        exe = work/"check"
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags,
                        ROOT/"tests/gp106_vbios.cpp", ROOT/"gpu/gp106/Vbios.cpp",
                        ROOT/"gpu/gp106/Devinit.cpp",
                        *extra, "-o", exe], timeout=600, check=True)
        subprocess.run([exe], timeout=600, check=True)
        if data is not None:
            mode = ("--saved-window" if board_window else "--saved-shadow" if shadow
                    else "--saved-board" if comparing else "--saved")
            result = subprocess.run([exe, mode], input=data, timeout=60)
            if result.returncode not in (0, 77):
                result.check_returncode()
            if comparing and not result.returncode:
                print("Full saved board and reference match the provided digest and supported layout.")
                print("No independent provenance, physical card identity or permission to load firmware inferred.")
            return result.returncode
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--reference", type=Path, help="Linux v6.12 drivers/gpu/drm/nouveau")
    parser.add_argument("--nvgpu", type=Path, help="linux-nvgpu 25bddffb drivers/gpu/nvgpu")
    parser.add_argument("--nvdriver", type=Path, help="nvdriver e4159100 source root; generated inputs only")
    parser.add_argument("--image", type=Path, help="Previously saved ROM, not a live device")
    parser.add_argument("--reference-rom", type=Path, help="Independent full 576 KiB board reference")
    parser.add_argument("--reference-sha256", help="Already reviewed reference digest, not computed here")
    parser.add_argument("--proof", action="store_true",
                        help="compare strict Span and diagnostic Proof decisions offline; no approval")
    parser.add_argument("--shadow", action="store_true",
                        help="Compare the One metadata with a saved driver cache; no layout or approval")
    parser.add_argument("--board-window", action="store_true",
                        help="With --shadow only: compare a complete 576 KiB board window for an exact repeat")
    parser.add_argument("--sequence", action="store_true", help="Also check synthetic PPWR control transitions")
    parser.add_argument("--dmem-words", action="store_true", help="Check bounded DMEM tail words on generated images")
    parser.add_argument("--port", action="store_true", help="Include the PPWR adapter on synthetic PCI mappings")
    args = parser.parse_args()
    try:
        raise SystemExit(check(args.reference, args.image, args.nvgpu, args.sequence, args.port,
                               reference_rom=args.reference_rom, reference_sha256=args.reference_sha256,
                               proof=args.proof, dmem_words=args.dmem_words, nvdriver=args.nvdriver,
                               shadow=args.shadow, board_window=args.board_window))
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        parser.error(str(exc))
