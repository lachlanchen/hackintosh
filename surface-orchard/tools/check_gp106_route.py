"""Compare Pascal engine and FIFO routing with pinned Nouveau on synthetic input."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_gp106_channel import pinned, ROUTINES

ROOT = Path(__file__).resolve().parents[1]
STATUS = {
    "hw_top_gp106.h": "ce1e8f2a41aa5c67ffb3037aee2646b144e208ffc8e6b47c5ffc00dfaa85e049",
    "hw_ccsr_gp106.h": "33085560e2794091bfc6ed10e170d4062f10eced3bd7aea3c4c79f57688af7ad",
    "hw_fifo_gp106.h": "71833ddba644ca2389ecbf58e4953d9fa40a651ec7297d61eb9adff9c9b09c2a",
    "hw_ce_gp106.h": "ba3c576c1cda0ff5a5b6c7283b148e3f44ef85dbdae4670e385c3c531a73696d",
    "hw_flush_gp106.h": "9a7e6113dff2cbaa8eb014a19753153ffcc23f8a8022a8b7576256b603f6da3f",
    "hw_mc_gp106.h": "9933a63965f312303afc58ffab6ae7d5c26e18a79f220e437615983bdef3ac31",
}
READERS = {
    "subdev/top/gk104.c": ("834dcf42fee7cb42442d5a60315f4bf8ab401add3ea2e0845af5b34566843b99",
                           ("gk104_top_parse",)),
    "engine/fifo/gm200.c": ("3c2a61d966f4c23abc102397d183d9ad7e7733370ff37bc307fa17ee2e96e256",
                            ("gm200_fifo_runq_nr", "gm200_fifo_chid_nr")),
    "engine/fifo/gk104.c": (ROUTINES["engine/fifo/gk104.c"][0],
                            ("gk104_runq_runm", "gk104_fifo_runl_ctor")),
}


def check(nouveau, headers=None, *, falcon=False):
    if falcon and headers is None:
        raise ValueError("The Falcon comparison needs the pinned GP106 headers")
    functions = []
    for path, (digest, names) in READERS.items():
        source = pinned(nouveau/"nvkm"/path, digest).decode()
        for name in names:
            pos = source.index("\n"+name+"(")
            begin = source.rindex("\n", 0, pos)
            functions.append(source[begin:source.index("\n}", pos)+2])
    gpu = pinned(nouveau/"nvkm/engine/fifo/gp100.c", ROUTINES["engine/fifo/gp100.c"][0]).decode()
    for name in ("gm200_fifo_runq_nr", "gm200_fifo_chid_nr", "gk104_fifo_runl_ctor"):
        if " = "+name+"," not in gpu:
            raise ValueError("Unexpected Pascal scheduler")
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work/"operations.h").write_text("".join(functions)+"\n")
        opts = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-I", work]
        obj, exe = work/"reference.o", work/"paths"
        if headers is not None:
            for name, digest in STATUS.items():
                (work/name).write_bytes(pinned(headers/name, digest))
            opts.append("-DORCHARD_GP106_TOP")
        subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c", ROOT/"tests/gp106_route_reference.c",
                        "-o", obj], timeout=600, check=True)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_ROUTE_ORACLE",
                        ROOT/"tests/gp106_route.cpp", ROOT/"gpu/gp106/EngineRoute.cpp", obj, "-o", exe],
                       timeout=600, check=True)
        subprocess.run([exe], timeout=600, check=True)
        if headers is not None:
            subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts,
                            ROOT/"tests/gp106_status_reference.cpp", "-o", work/"status"],
                           timeout=60, check=True)
            subprocess.run([work/"status"], timeout=60, check=True)
        if falcon:
            from check_gp106_channel import launch
            for name, digest in (
                    ("hw_psec_gp106.h", "8b86e6689b0b5802f42400b036205b59a5d701bdf0368ff777439055087fede9"),
                    ("hw_pwr_gp106.h", "4666a4b4d7cb87245a20ede38a3f6b15a9119e82887e9187278460acb426105c")):
                (work/name).write_bytes(pinned(headers/name, digest))
            image, _ = launch.training_image(ROOT/"gpu/step.sm61.cubin")
            (work/"OrchardStepImage.hpp").write_text(launch.extract(image).header(), encoding="ascii")
            header = ROOT/"build/pascal-launch/clc1c0qmd.h"
            (work/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
            subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_FALCON_BOOT",
                            ROOT/"tests/gp106_falcon_registers.cpp", "-o", work/"falcon"],
                           timeout=120, check=True)
            subprocess.run([work/"falcon"], timeout=60, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nouveau", type=Path, help="Linux v6.12 drivers/gpu/drm/nouveau")
    parser.add_argument("--gp106-headers", type=Path, help="Pinned nvgpu include/nvgpu/hw/gp106 directory")
    parser.add_argument("--falcon", action="store_true", help="verify both GP106 controller register pages")
    args = parser.parse_args()
    check(args.nouveau, args.gp106_headers, falcon=args.falcon)
