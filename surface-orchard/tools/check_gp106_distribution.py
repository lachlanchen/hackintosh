"""Compare GP106 routing images with pinned Linux v6.12 GR functions in memory."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

from check_gp106_context import PINS, launch, pinned

EXTRA = {
    "gr/gm200.c": "45e36f384792c84078e47909927b9c77ccc0d48cf2b30b7b6cc936ab06d84e18",
    "gr/ctxgm200.c": "e34e03c3ac5ef57c1b2d30deedb9e7106cc0a78df7d4e7f25e05d554da21dbe0",
    "gr/ctxgk104.c": "c2f9b1ff6d1aae759f5d4129ebd588d5e749a580547c296432e249c5e8df04d7",
    "gr/ctxgf117.c": "f8869c05203618ac55e762d13d31fcd0c93e6bbae600a6898423ce062860033c",
}
ROUTINES = {
    "gf100.c": ("gf100_gr_oneinit_sm_id", "gf100_gr_oneinit_tiles", "gf100_gr_init_num_tpc_per_gpc"),
    "gm200.c": ("gm200_gr_oneinit_sm_id", "gm200_gr_oneinit_tiles"),
    "ctxgm107.c": ("gm107_grctx_generate_sm_id",),
    "ctxgf117.c": ("gf117_grctx_generate_rop_mapping",),
    "ctxgm200.c": ("gm200_grctx_generate_dist_skip_table", "gm200_grctx_generate_r406500",
                   "gm200_grctx_generate_tpc_mask"),
    "ctxgk104.c": ("gk104_grctx_generate_gpc_tpc_nr",),
    "ctxgp100.c": ("gp100_grctx_generate_smid_config",),
    "ctxgf100.c": ("gf100_grctx_generate_floorsweep",),
}


def reference(nouveau):
    files = {Path(name).name: pinned(nouveau/"nvkm/engine"/name, pin).decode()
             for name, pin in (PINS | EXTRA).items()}
    chip = files["base.c"].split("nv136_chipset = {",1)[1].split("\n};",1)[0]
    engine = files["gp104.c"]
    if ('"GP106"' not in chip or "gp104_gr_new" not in chip or "&gp104_grctx" not in engine
            or "gm200_gr_oneinit_tiles" not in engine or "gm200_gr_oneinit_sm_id" not in engine):
        raise ValueError("Unrecognized GP106 routing engine")
    parts = [line for line in files["gf100.h"].splitlines()
             if line.startswith(("#define GPC_UNIT(", "#define TPC_UNIT("))]
    gm = files["gm200.c"]
    parts.append(gm[gm.index("static u8\ngm200_gr_tile_map"):gm.index("\nint\ngm200_gr_oneinit_sm_id(")])
    for name, symbols in ROUTINES.items():
        source = files[name]
        for symbol in symbols:
            at = source.index("\n"+symbol+"(")
            parts.append(source[source.rindex("\n",0,at):source.index("\n}",at)+2])
    selected = files["ctxgp104.c"]
    methods = selected[selected.index("\t.sm_id ="):selected.index("\t.r419a3c =")]
    parts.append("static const struct gf100_grctx_func config = {\n"+methods+"};")
    sizes = re.findall(r"\.(?:gpc_nr|tpc_nr|ppc_nr) = [0-9]+,", engine)
    if len(sizes) != 3:
        raise ValueError("Unexpected topology")
    parts.append("static const struct gf100_gr_func engine = { "+" ".join(sizes)+" .grctx=&config };")
    source = files["gf100.c"]
    start = source.index("\tgr->gpc_nr = nvkm_rd32(", source.index("\ngf100_gr_oneinit("))
    parts.append("static void count(struct gf100_gr *gr, struct nvkm_device *device) {\n\tint i, j;\n"
                 +source[start:source.index("\n\t}\n",start)+4]+"}\n")
    return "\n".join(parts)


def check(nouveau):
    with tempfile.TemporaryDirectory() as temp:
        work = Path(temp)
        (work/"gr_routing.h").write_text(reference(nouveau))
        step, _ = launch.training_image(launch.ROOT/"gpu/step.sm61.cubin")
        (work/"OrchardStepImage.hpp").write_text(launch.extract(step).header(), encoding="ascii")
        header = launch.ROOT/"build/pascal-launch/clc1c0qmd.h"
        (work/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
        flags = ["-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", work]
        obj, exe = work/"routing.o", work/"compare"
        subprocess.run(["/usr/bin/clang", "-std=gnu11", *flags, "-Wno-sign-compare", "-c",
                        launch.ROOT/"tests/gp106_distribution_reference.c", "-o", obj], check=True, timeout=30)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags, "-DORCHARD_DISTRIBUTION_ORACLE",
                        launch.ROOT/"tests/gp106_distribution.cpp", launch.ROOT/"gpu/gp106/GrDistribution.cpp",
                        launch.ROOT/"gpu/gp106/GrContext.cpp", obj, "-o", exe], check=True, timeout=45)
        subprocess.run([exe], check=True, timeout=45)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nouveau", type=Path)
    check(parser.parse_args().nouveau)
