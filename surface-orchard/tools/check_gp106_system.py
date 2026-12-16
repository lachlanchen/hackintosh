"""Compare the GP106 coherent control, PFIFO and GMMU images with nvgpu, offline."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_gp106_channel import HEADERS, pinned

ROOT = Path(__file__).resolve().parents[1]
# OE4T/linux-nvgpu 25bddffbfa3c9716111aa6971e4e75046ad3ce6c, drivers/gpu/nvgpu.
SOURCES = {
    "include/nvgpu/hw/gk20a/hw_pbdma_gk20a.h": "11596ecc797faec8f8cd428d853e589346c2d2a5406be8d93c1e04cc86ab0ba4",
    "gp106/hal_gp106.c": "3bd6309a9bffdd192e7833b06391bc986f6bb70b673c3f5cfaf300ed598def50",
    "gp10b/fifo_gp10b.c": "8a1e9a99111559e980f84a87365fb115d8871943449194c960de5b0b1a831d77",
    "gm20b/fifo_gm20b.c": "dcdd1d1d8d9921efe46203927789689122aa733495c085effbd4ce675a22e4ff",
    "gk20a/fifo_gk20a.c": "5593dcf771262ad4c6db510fff5107dd5cde69cdeb0caf10b7f0238fdae8133f",
    "include/nvgpu/hw/gp10b/hw_pbdma_gp10b.h": "23bf80c6e169fdff674c5656a11534567d982ff57f3af08842c0be3328f37df8",
    "include/nvgpu/hw/gp10b/hw_ram_gp10b.h": "3b48a759fc1ff4fc212b52b09d16e2d7e14c605acc0b2c0fbfc43057eb0b2333",
    "include/nvgpu/hw/gp106/hw_ccsr_gp106.h": "33085560e2794091bfc6ed10e170d4062f10eced3bd7aea3c4c79f57688af7ad",
    "include/nvgpu/hw/gp106/hw_fifo_gp106.h": "71833ddba644ca2389ecbf58e4953d9fa40a651ec7297d61eb9adff9c9b09c2a",
    "include/nvgpu/hw/gp106/hw_ram_gp106.h": "2bf028c680f0a8abd12b7c9a02ad2448133607a87b715e703f3ee94f0b49defe",
    "include/nvgpu/hw/gp106/hw_pbdma_gp106.h": "c59f6e931c2e7d984fb60b4265605a201f81aca9290a68398e9b7568dd1eb3ff",
    "gp10b/mm_gp10b.c": "67252e0aa492f18fa89abcb3f3367ebb1f59c98966c89f1dc50371a455a4cfa5",
    "gk20a/mm_gk20a.c": "9d9ad8fd91f719f7417a4ec61eeb3162caf402f9ebf7e85ae0961bc1403a132a",
    "include/nvgpu/hw/gp106/hw_gmmu_gp106.h": "6e115c43a7c5e9e7a4dcf532a1a65b7fb4f3403d5f1df0f4a8b0f8668a70e151",
    "include/nvgpu/hw/gp10b/hw_gmmu_gp10b.h": "11e070f469ae0b7fee1e6f9cfe06208144843b76ebe7da83b9736bbbb96dc444",
    "include/nvgpu/hw/gm20b/hw_ccsr_gm20b.h": "627c20d54b999ecc7072706d4a0cbf7ace8f4e4432f0f800fe2935d3da19b8da",
    "include/nvgpu/hw/gk20a/hw_fifo_gk20a.h": "5e2b3a08989071b8aa976a07fcddcf681b68c84c2e16ff02e9d40b6c1437b987",
}
ROUTINES = (
    ("gp10b/fifo_gp10b.c", ("channel_gp10b_commit_userd", "channel_gp10b_setup_ramfc",
                            "gp10b_fifo_get_pbdma_signature")),
    ("gm20b/fifo_gm20b.c", ("channel_gm20b_bind",)),
    ("gk20a/fifo_gk20a.c", ("gk20a_get_tsg_runlist_entry", "gk20a_get_ch_runlist_entry",
                            "gk20a_fifo_runlist_hw_submit", "gk20a_fifo_pbdma_acquire_val")),
    ("gp10b/mm_gp10b.c", ("gp10b_mm_init_pdb", "gmmu_aperture_mask",
                          "update_gmmu_pde3_locked", "update_gmmu_pde0_locked", "__update_pte")),
    ("gk20a/mm_gk20a.c", ("gk20a_init_inst_block",)),
)


def check(nvgpu, nvidia):
    inputs = {name: pinned(nvgpu/name, sha) for name, sha in SOURCES.items()}
    hal = inputs["gp106/hal_gp106.c"].decode()
    code, retry = [], []
    for file, names in ROUTINES:
        source = inputs[file].decode()
        for name in names:
            if name not in {"channel_gp10b_commit_userd", "gmmu_aperture_mask",
                            "update_gmmu_pde3_locked", "update_gmmu_pde0_locked", "__update_pte"}:
                if " = "+name+"," not in hal:
                    raise ValueError("GP106 operation mismatch: "+name)
            pos = source.index(" "+name+"(")
            start = source.rindex("\n", 0, pos)
            dest = retry if name == "gk20a_fifo_pbdma_acquire_val" else code
            dest.append(source[start:source.index("\n}", pos)+2])
    if "ret = PASCAL_CHANNEL_GPFIFO_A;" not in hal or "ret = PASCAL_DMA_COPY_A;" not in hal:
        raise ValueError("GP106 class mismatch")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        for name, data in inputs.items():
            if name.endswith(".h"):
                (work/Path(name).name).write_bytes(data)
        (work/"clc06f.h").write_bytes(pinned(nvidia/"classes/host/clc06f.h", HEADERS["host/clc06f.h"]))
        (work/"nvtypes.h").write_text("#pragma once\n#include <stdint.h>\ntypedef uint32_t NvU32;\n")
        (work/"operations.h").write_text("".join(code)+"\n")
        (work/"retry.h").write_text("".join(retry)+"\n")
        opts = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-iquote", work]
        ref = ROOT/"tests/gp106_system_reference.c"
        acquire = work/"retry.o"
        subprocess.run(["/usr/bin/clang", "-std=c11", "-DPROFILE_RETRY", *opts, "-c",
                        ref, "-o", acquire], timeout=180, check=True)
        for label in ("GP106", "shared"):
            obj, exe = work/"reference.o", work/("compare-"+label)
            subprocess.run(["/usr/bin/clang", "-std=c11", "-DPROFILE_"+label, *opts, "-c",
                            ref, "-o", obj], timeout=180, check=True)
            subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, ROOT/"tests/gp106_system.cpp",
                            ROOT/"gpu/gp106/CopyTrial.cpp", obj, acquire, "-o", exe], timeout=180, check=True)
            subprocess.run([exe, label], timeout=180, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nvgpu", type=Path, help="OE4T 25bddffbfa3c drivers/gpu/nvgpu")
    parser.add_argument("nvidia", type=Path, help="open-gpu-doc 9fdf5c406200")
    args = parser.parse_args()
    check(args.nvgpu, args.nvidia)
