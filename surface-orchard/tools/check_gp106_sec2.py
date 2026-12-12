"""Compare offline GP106 SEC2 startup records to pinned Nouveau routines."""
import argparse
from pathlib import Path
import subprocess
import tempfile

from check_gp106_channel import pinned

ROOT = Path(__file__).resolve().parents[1]
SOURCES = {
    "include/nvkm/core/falcon.h": "b18760e095b51bba3404ffa58493c04d8260efd8f69f10575b298bbed9d2bcdb",
    "include/nvfw/sec2.h": "41f0c530875be9a2cd52d456eaddf483c520665d70f9d1bdc02cfd68c9e1e208",
    "nvkm/falcon/cmdq.c": "33e6d76cc92ab96f9f6ad4f729ae69c98e8644fd2981d5b3f334433881f335f0",
    "nvkm/falcon/msgq.c": "9af805320b16975a7ba666db4e0d53d110864190eab7345701f91d43f08b9cc6",
    "nvkm/falcon/qmgr.h": "76f6266bdffa7e679fd28f1bcba429f677361a93d4687fa327f31e84af49c839",
    "nvkm/engine/sec2/gp102.c": "f4b92c72ed90e7aa828d271012611f6b83df8555a578756f269a0ad10a378050",
    "nvkm/subdev/acr/gm200.c": "e3eb342d116930173c65db020da642eca92e4953fd012976676b98c19af34c62"
}


def reference(nouveau):
    parts = {Path(key).name: pinned(nouveau/key, digest).decode()
             for key, digest in SOURCES.items()}

    def block(name, first):
        src = parts[name]
        start = src.index(first)
        return src[start:src.index("\n", src.index("\n}", start)+1)] + "\n"

    def define(name, key):
        return next(line for line in parts[name].splitlines()
                    if line.startswith("#define " + key + " ")) + "\n"

    definitions = (block("falcon.h", "struct nvfw_falcon_msg {") +
                   define("falcon.h", "nvfw_falcon_cmd") + parts["sec2.h"] + "\n" +
                   "".join(define("qmgr.h", flag)
                           for flag in ("HDR_SIZE", "QUEUE_ALIGNMENT", "NVKM_FALCON_QMGR_SEQ_NUM")) +
                   define("cmdq.c", "CMD_FLAGS_STATUS") + define("cmdq.c", "CMD_FLAGS_INTR"))
    ops = (block("gm200.c", "void\ngm200_acr_wpr_check(") +
           block("gp102.c", "static int\ngp102_sec2_acr_bootstrap_falcon(") +
           block("gp102.c", "int\ngp102_sec2_initmsg(") +
           block("cmdq.c", "static bool\nnvkm_falcon_cmdq_has_room(") +
           block("msgq.c", "static int\nnvkm_falcon_msgq_pop("))
    return definitions, ops

def check(nouveau):
    definitions, ops = reference(nouveau)
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        (folder/"queues.h").write_text(definitions)
        (folder/"operations.h").write_text(ops)
        obj, test = folder/"oracle.o", folder/"exchange"
        opts = ["-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror"]
        subprocess.run(["/usr/bin/clang", "-std=gnu11", *opts, "-I", folder, "-c",
                        ROOT/"tests/gp106_sec2_reference.c", "-o", obj], check=True, timeout=30)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_SEC2_REFERENCE",
                        ROOT/"tests/gp106_sec2.cpp", ROOT/"gpu/gp106/Sec2Exchange.cpp", obj,
                        "-o", test], check=True, timeout=30)
        subprocess.run([test], check=True, timeout=15)
    print("Matched pinned queue math, GP102 commands, routing and WPR bounds. No GPU access.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("nouveau", type=Path)
    check(p.parse_args().nouveau)
