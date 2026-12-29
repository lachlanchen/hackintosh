"""Compare the isolated upload worker with the checked GP106 nvgpu HAL, in RAM."""
from argparse import ArgumentParser
from hashlib import sha256
from pathlib import Path
from subprocess import run
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
# OE4T/linux-nvgpu 25bddffbfa3c9716111aa6971e4e75046ad3ce6c, drivers/gpu/nvgpu
SOURCES = {
    "gp106/hal_gp106.c": "3bd6309a9bffdd192e7833b06391bc986f6bb70b673c3f5cfaf300ed598def50",
    "common/fb/fb_gm20b.c": "729cc79c6dc704d308f641a71522655c52979d4457fddac1f0b924e3eb65bc00",
    "gk20a/mm_gk20a.c": "9d9ad8fd91f719f7417a4ec61eeb3162caf402f9ebf7e85ae0961bc1403a132a",
    "include/nvgpu/hw/gp106/hw_flush_gp106.h": "9a7e6113dff2cbaa8eb014a19753153ffcc23f8a8022a8b7576256b603f6da3f",
    "include/nvgpu/hw/gp106/hw_fb_gp106.h": "45622d55d2a468afac5d331a9c6f277d8ec8d01cfc2bd03f547d7e56ac8d3d42",
    "include/nvgpu/hw/gm20b/hw_fb_gm20b.h": "c5cb880de6a9a8edf57d60dca53bc5ed3aff7761cbf535ad5094f27bb13c8a28",
    "include/nvgpu/hw/gk20a/hw_flush_gk20a.h": "383668b3fd60322ee4844b3361cdbf917444cedc4f8607ea439eb748af342810"
}


def stage(source, work):
    # Copy only verified bytes. A changed checkout must not feed the compiler.
    inputs = {}
    for name, pin in SOURCES.items():
        with (source / name).open("rb") as f:
            data = f.read(512 * 1024)
        if sha256(data).hexdigest() != pin:
            raise ValueError("Unexpected nvgpu source: " + name)
        if name.endswith(".h"):
            (work / Path(name).name).write_bytes(data)
        else:
            inputs[name] = data.decode()
    hal = inputs["gp106/hal_gp106.c"]
    for fn in ("tlb_invalidate = gm20b_fb_tlb_invalidate", "fb_flush = gk20a_mm_fb_flush",
               "l2_invalidate = gk20a_mm_l2_invalidate", "l2_flush = gk20a_mm_l2_flush"):
        if "." + fn + "," not in hal:
            raise ValueError("Unexpected GP106 HAL")
    mm = inputs["gk20a/mm_gk20a.c"]
    fb = inputs["common/fb/fb_gm20b.c"]

    def function(text, signature):
        i = text.index("\n" + signature + "(") + 1
        return text[i:text.index("\n}", i) + 2] + "\n"

    blocks = [function(mm, "int gk20a_mm_fb_flush"),
              function(mm, "static void gk20a_mm_l2_invalidate_locked"),
              function(mm, "void gk20a_mm_l2_flush"),
              function(fb, "int gm20b_fb_tlb_invalidate")]
    (work / "reference.inc").write_text("\n".join(blocks), encoding="utf-8")


def check(source):
    with TemporaryDirectory() as tmp:
        work = Path(tmp)
        stage(source, work)
        for sanitizer in ("address,undefined", "thread"):
            flags = ["-I", work, "-O1", "-Wall", "-Wextra", "-Werror", "-fno-sanitize-recover=all",
                     "-fsanitize=" + sanitizer]
            obj, binary = work / "reference.o", work / "check"
            run(["/usr/bin/clang", "-std=c11", *flags, "-c", ROOT / "tests/gp106_barrier_ref.c",
                 "-o", obj], check=True)
            run(["/usr/bin/clang++", "-std=c++17", *flags, "-DORCHARD_UPLOAD_WINDOW",
                 "-DORCHARD_UPLOAD_SYNC", ROOT / "tests/gp106_barrier.cpp", obj, "-o", binary], check=True)
            run([binary], timeout=30, check=True)
    print("ASan/UBSan and TSan. No device access.")


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="pinned drivers/gpu/nvgpu directory")
    check(parser.parse_args().source)
