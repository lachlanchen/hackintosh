"""Compare Orchard channel memory with pinned Linux and NVIDIA encoders in a host test."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

import build_pascal_launch as launch

ROUTINES = {
    "subdev/mmu/vmmgf100.c": ("8485236819c37bfcbfae9824c4b03b767314b6e07156c3ed2e203f2447ad89ea", "gf100_vmm_join_"),
    "subdev/mmu/vmmgp100.c": ("08542f788e9d85147ef1f830b406bb85e5a47c0d63b87f3b901bc398ff100ce6", "gp100_vmm_join"),
    "engine/fifo/gk104.c": ("d9ce2a7495358c75e5cefae2ceae099d3e161ee960cba2415ba24b5c08374dae", "gk104_chan_ramfc_write"),
    "engine/fifo/gk110.c": ("581d835a89d4be2a4f1a4383efb56dc02b81f66d055020f744654968b724a9cf", "gk110_runl_insert_cgrp"),
    "engine/fifo/gp100.c": ("ca5530729efbadbfd428c92cd29441946ec566e5b913a1af4fc98c970eec4327", "gp100_runl_insert_chan"),
}
HEADERS = {
    "host/clc06f.h": "cea2a527393a1f0bfbca2078ae6ce3d6bf4aa9e6477593df1f1c94432fa7c45f",
    "compute/clc1c0.h": "0d234edd90843da39448178e0613508a9832ac50bb70c16138d9d171e65fa3f2",
    "compute/clc1c0qmd.h": launch.HEADER_HASH,
}


def pinned(path, digest):
    if path.is_symlink() or not path.is_file():
        raise ValueError("Expected an ordinary file: " + path.name)
    with path.open("rb") as stream:
        data = stream.read(1 << 20)
        if stream.read(1) or sha256(data).hexdigest() != digest:
            raise ValueError("Unrecognized reference file: " + path.name)
    return data


def check(nouveau, nvidia):
    functions = []
    for name, (digest, symbol) in ROUTINES.items():
        source = pinned(nouveau/"nvkm"/name, digest).decode()
        start = source.index("\n" + symbol + "(")
        begin = source.rindex("\n", 0, start)
        functions.append(source[begin:source.index("\n}", start)+2])
    data, _ = launch.training_image(launch.ROOT/"gpu/step.sm61.cubin")
    with tempfile.TemporaryDirectory() as td:
        work = Path(td)
        for name, digest in HEADERS.items():
            (work/Path(name).name).write_bytes(pinned(nvidia/"classes"/name, digest))
        (work/"nvtypes.h").write_text("#pragma once\n#include <stdint.h>\ntypedef uint32_t NvU32;\n")
        (work/"operations.h").write_text("".join(functions)+"\n")
        (work/"OrchardStepImage.hpp").write_text(launch.extract(data).header())
        opts = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-I", work]
        obj, exe = work/"reference.o", work/"compare"
        subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c",
                        launch.ROOT/"tests/gp106_channel_reference.c", "-o", obj], check=True, timeout=30)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_CHANNEL_ORACLE",
                        launch.ROOT/"tests/gp106_channel.cpp", launch.ROOT/"gpu/gp106/ChannelImage.cpp",
                        launch.ROOT/"gpu/gp106/ChannelTrace.cpp", obj, "-o", exe], check=True, timeout=45)
        subprocess.run([exe], check=True, timeout=15)
    print("Matched pinned RAMFC, VM root, group, channel and GPFIFO. 144 injected changes rejected.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("nouveau", type=Path)
    p.add_argument("open_gpu_doc", type=Path)
    args = p.parse_args()
    check(args.nouveau, args.open_gpu_doc)
