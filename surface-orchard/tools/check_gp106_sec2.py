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
PIO = {
    "base.c": "ca82bd574209c1f5c759b9e683e527ff207cd48287ad911e416c844043f66706",
    "gm200.c": "5ca3214734eecbca9124526f45fe2fa710e4b9700d38c58a47e40fb2edc750c6",
    "gp102.c": "cb167e631f63d042de874cf621010675719ebdb44176c97e5281ea42a2ef666d",
}


def pio_reference(nouveau):
    falcon = "include/nvkm/core/falcon.h"
    sec2 = "nvkm/engine/sec2/gp102.c"
    header = pinned(nouveau/falcon, SOURCES[falcon]).decode()
    engine = pinned(nouveau/sec2, SOURCES[sec2]).decode()
    pio = {name: pinned(nouveau/"nvkm/falcon"/name, sha).decode()
           for name, sha in PIO.items()}

    def part(src, first, after):
        begin = src.index(first)
        return src[begin:src.index(after, begin)]

    types = part(header, "enum nvkm_falcon_mem {", "struct nvkm_falcon_func_dma {")
    table = part(engine, "gp102_sec2_flcn = {", "\n};")
    fields = [line for line in table.splitlines() if line.strip().startswith(
        (".dmem_pio =", ".emem_addr =", ".emem_pio =", ".cmdq =", ".msgq ="))]
    if len(fields) != 5:
        raise ValueError("Incomplete GP102 port table")
    routines = (part(pio["gm200.c"], "static void\ngm200_flcn_pio_dmem_rd(",
                     "static void\ngm200_flcn_pio_imem_wr_init(") +
                part(pio["gp102.c"], "static void\ngp102_flcn_pio_emem_rd(",
                     "int\ngp102_flcn_reset_eng(") +
                part(pio["base.c"], "static const struct nvkm_falcon_func_pio *\nnvkm_falcon_pio(",
                     "void\nnvkm_falcon_load_imem("))
    return types, routines + "static const struct ports gp102 = {\n" + "\n".join(fields) + "\n};\n"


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


def region_reference(nvdriver, work):
    # Retain the complete pinned readback path. No external driver,
    # memory allocator or hardware access is linked into the test.
    source = pinned(nvdriver/"src/nvidia/src/mmu/vram.rs",
                    "8a3a9897a16f46ec5cfb7c88b5047560888ead6d6155c5949f13c88319ee7ce7")
    register = source[source.index(b"pub const LOCAL_MEMORY_RANGE:"):source.index(b"static NEXT:")]
    types = source[source.index(b"#[derive(Clone, Copy, Debug, PartialEq, Eq)]\npub struct Range"):
                   source.index(b"impl Discovered {")]
    probe = source[source.index(b"#[derive(Default)]\npub struct Probe"):source.index(b"struct Record {")]
    adapter = (ROOT/"tests/gp106_region.rs").read_bytes()
    path = work/"region.rs"
    path.write_bytes(adapter+b"\n"+register+types+probe)
    lib = work/"libregion.a"
    subprocess.run(["rustc", "--edition=2021", "--crate-type=staticlib", "-Dwarnings",
                    "-Copt-level=1", "-Coverflow-checks=yes", "-Cpanic=abort",
                    path, "-o", lib], cwd=work, timeout=120, check=True)
    return ["-DORCHARD_REGION_REFERENCE", lib]


def check(nouveau, *, transport=False, nvdriver=None):
    definitions, ops = reference(nouveau)
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)
        (folder/"queues.h").write_text(definitions)
        (folder/"operations.h").write_text(ops)
        obj, test = folder/"oracle.o", folder/"exchange"
        extra = region_reference(nvdriver, folder) if nvdriver is not None else []
        opts = ["-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror"]
        subprocess.run(["/usr/bin/clang", "-std=gnu11", *opts, "-I", folder, "-c",
                        ROOT/"tests/gp106_sec2_reference.c", "-o", obj], check=True, timeout=30)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_SEC2_REFERENCE",
                        ROOT/"tests/gp106_sec2.cpp", ROOT/"gpu/gp106/Sec2Exchange.cpp", obj, *extra,
                        "-o", test], check=True, timeout=30)
        subprocess.run([test], check=True, timeout=15)
        if transport:
            types, routines = pio_reference(nouveau)
            (folder/"pio-types.h").write_text(types)
            (folder/"pio-routines.h").write_text(routines)
            obj, test = folder/"pio.o", folder/"transport"
            subprocess.run(["/usr/bin/clang", "-std=gnu11", *opts, "-Wno-unused-parameter",
                            "-I", folder, "-c", ROOT/"tests/gp106_transport_reference.c",
                            "-o", obj], check=True, timeout=60)
            subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts,
                            "-DORCHARD_SEC2_PIO_REFERENCE", ROOT/"tests/gp106_transport.cpp",
                            ROOT/"gpu/gp106/Sec2Exchange.cpp", ROOT/"gpu/gp106/Sec2Transport.cpp",
                            obj, "-o", test], check=True, timeout=120)
            subprocess.run([test], check=True, timeout=30)
            print("Matched pinned GP102 queue ports and DMEM/EMEM PIO bursts.")
    print("Matched pinned queue math, GP102 commands, routing and aligned WPR bounds. No GPU access.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("nouveau", type=Path)
    p.add_argument("--transport", action="store_true", help="also check pinned Falcon PIO")
    p.add_argument("--nvdriver", type=Path, help="also compare nvdriver e4159100 protected ranges")
    args = p.parse_args()
    check(args.nouveau, transport=args.transport, nvdriver=args.nvdriver)
