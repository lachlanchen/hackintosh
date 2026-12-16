"""Compare the isolated C0B5/C1B5 transfers with NVIDIA class definitions offline."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_gp106_channel import HEADERS, pinned

ROOT = Path(__file__).resolve().parents[1]
CLASSES = {
    "host/clc06f.h": HEADERS["host/clc06f.h"],
    "dma-copy/clc0b5.h": "595388a2bcf9bf7d9ae90aa013a562872fa37246f24c7c6ac151a77b3e9b8fe9",
    "dma-copy/clc1b5.h": "143539dfb521b04e5fc3548fc899211e2772ffddfbf55e5d999df0a98085567a",
}


def check(source):
    with tempfile.TemporaryDirectory() as scratch:
        work = Path(scratch)
        for name, sha in CLASSES.items():
            (work/Path(name).name).write_bytes(pinned(source/"classes"/name, sha))
        (work/"nvtypes.h").write_text("#pragma once\n#include <stdint.h>\ntypedef uint32_t NvU32;\n")
        opts = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-I", work]
        objects, exe = [], work/"compare"
        for name, flags in (("c0b5", ["-DORCHARD_COPY_A"]), ("c1b5", [])):
            obj = work/(name+".o")
            subprocess.run(["/usr/bin/clang", "-std=c11", *opts, *flags, "-c",
                            ROOT/"tests/gp106_copy_reference.c", "-o", obj], timeout=600, check=True)
            objects.append(obj)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_COPY_ORACLE",
                        ROOT/"tests/gp106_copy.cpp", ROOT/"gpu/gp106/CopyTrial.cpp", *objects, "-o", exe],
                       timeout=600, check=True)
        subprocess.run([exe], timeout=600, check=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nvidia", type=Path, help="open-gpu-doc (9fdf5c406200)")
    check(parser.parse_args().nvidia)
