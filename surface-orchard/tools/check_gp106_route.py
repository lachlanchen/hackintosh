"""Compare Pascal engine and FIFO routing with pinned Nouveau on synthetic input."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_gp106_channel import pinned, ROUTINES

ROOT = Path(__file__).resolve().parents[1]
READERS = {
    "subdev/top/gk104.c": ("834dcf42fee7cb42442d5a60315f4bf8ab401add3ea2e0845af5b34566843b99",
                           ("gk104_top_parse",)),
    "engine/fifo/gm200.c": ("3c2a61d966f4c23abc102397d183d9ad7e7733370ff37bc307fa17ee2e96e256",
                            ("gm200_fifo_runq_nr", "gm200_fifo_chid_nr")),
    "engine/fifo/gk104.c": (ROUTINES["engine/fifo/gk104.c"][0],
                            ("gk104_runq_runm", "gk104_fifo_runl_ctor")),
}


def check(nouveau):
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
        obj, exe = work/"reference.o", work/"compare"
        subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c", ROOT/"tests/gp106_route_reference.c",
                        "-o", obj], timeout=600, check=True)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_ROUTE_ORACLE",
                        ROOT/"tests/gp106_route.cpp", ROOT/"gpu/gp106/EngineRoute.cpp", obj, "-o", exe],
                       timeout=600, check=True)
        subprocess.run([exe], timeout=600, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nouveau", type=Path, help="Linux v6.12 drivers/gpu/drm/nouveau")
    check(parser.parse_args().nouveau)
