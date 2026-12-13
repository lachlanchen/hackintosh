"""Compare the native GR decoder to an independent unpack of the pinned GP106 tables."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

import check_gp106_context as context
import check_gp106_distribution as routing
from check_gp106_context import PINS, pinned, launch

ROOT = Path(__file__).resolve().parents[1]
TABLES = (
    ("sw_nonctx.bin", 312, "29b22445ed536a852908ec6f1600fe757951de7dd7eff73c627f614639543172"),
    ("sw_ctx.bin", 518, "eec97c35ccf2c66125c490c12a33f73d8a44fd6826d083100c6ef7f11f0ed0e6"),
    ("sw_bundle_init.bin", 960, "5f543872e72731f164e9e9f1fc19fc30e73a508629d2c6d0724fe6247c976c50"),
    ("sw_method_init.bin", 1536, "1123176ec93df9046b3fb5071141235424c101e405294f505494e00ba925a719"),
)


def reference(nouveau):
    engine = nouveau/"nvkm/engine"
    def source(name):
        return pinned(engine/name, PINS[name]).decode()

    chip = source("device/base.c").split("nv136_chipset = {", 1)[1].split("\n};", 1)[0]
    if "gp104_gr_new" not in chip or "&gp104_grctx" not in source("gr/gp104.c"):
        raise ValueError("Unexpected GP106 engine")
    ctx = source("gr/ctxgp104.c")
    main = source("gr/ctxgf100.c")
    if ("gf100_grctx_generate_main" not in ctx or "sw_veid_bundle_init" in ctx or
            "gf100_gr_icmd(gr, grctx->sw_veid_bundle_init);" not in main):
        raise ValueError("Unexpected GP104 context sequence")
    header = source("gr/gf100.h")
    convert = pinned(engine/"gr/gk20a.c",
                     "ca22a0ae7652fc0de509075401b4f7ac567d7f14aac4638c6aa189b1f966a5fc").decode()
    gr = source("gr/gf100.c")
    parts = [header[header.index("struct gf100_gr_init {"):header.index("struct gf100_gr_ucode {")],
             convert[convert.index("struct gk20a_fw_av\n"):convert.index("\nstatic int\ngk20a_gr_wait_mem_scrubbing")]]
    for method in ("gf100_gr_mmio", "gf100_gr_icmd", "gf100_gr_mthd"):
        start = gr.index("void\n"+method+"(")
        parts.append(gr[start:gr.index("\n}", start)+2])
    return "\n".join(parts)+"\n"


def compare(work, nouveau, data):
    (work/"gr_program_reference.h").write_text(reference(nouveau))
    (work/"gr_bound_reference.h").write_text(context.reference(nouveau, initial_pins=routing.EXTRA))
    (work/"gr_routing.h").write_text(routing.reference(nouveau))
    step, _ = launch.training_image(ROOT/"gpu/step.sm61.cubin")
    (work/"OrchardStepImage.hpp").write_text(launch.extract(step).header(), encoding="ascii")
    header = ROOT/"build/pascal-launch/clc1c0qmd.h"
    (work/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
    opts = ["-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
            "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", work]
    obj, routes, exe = work/"reference.o", work/"routes.o", work/"program"
    subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c",
                    ROOT/"tests/gp106_program_reference.c", "-o", obj], check=True, timeout=30)
    subprocess.run(["/usr/bin/clang", "-std=gnu11", *opts, "-Wno-sign-compare", "-c",
                    ROOT/"tests/gp106_distribution_reference.c", "-o", routes], check=True, timeout=30)
    units = ("GrProgram", "GrBound", "GrWorkspace", "GrContext", "GrDistribution", "ChannelImage", "ChannelTrace")
    subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, ROOT/"tests/gp106_program.cpp",
                    *(ROOT/"gpu/gp106"/(u+".cpp") for u in units), obj, routes, "-o", exe],
                   check=True, timeout=45)
    subprocess.run([exe], input=data, check=True, timeout=45)


def check(folder, nouveau=None):
    with tempfile.TemporaryDirectory() as temp:
        blobs = []
        exe = Path(temp) / "check-table"
        subprocess.run(["c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                        ROOT/"tests/gp106_gr_table.cpp", "-o", exe], check=True)
        subprocess.run([exe], check=True)
        for kind, (name, count, digest) in enumerate(TABLES):
            with (folder/name).open("rb") as f:
                data = f.read(65537)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"{name}: not the reviewed firmware")
            native = subprocess.run([exe, str(kind)], input=data, capture_output=True, check=True)
            decoded = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
            expected = []
            for record in struct.iter_unpack("<III" if kind == 1 else "<II", data):
                address, value = record[0], record[-1]
                if kind == 3:
                    expected.append(((address // 65536)*4, value, 0, address % 65536))
                else:
                    expected.append((address, value, record[1] if kind == 1 else 0, 0))
            if len(expected) != count or decoded != expected:
                raise ValueError(f"{name}: native decode mismatch")
            print(f"{name}: {count} records match")
            blobs.append(data)
        if nouveau:
            compare(Path(temp), nouveau, b"".join(blobs))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("gr_directory", type=Path)
    p.add_argument("--nouveau", type=Path, help="also compare operation order against pinned v6.12 sources")
    args = p.parse_args()
    check(args.gr_directory, args.nouveau)
