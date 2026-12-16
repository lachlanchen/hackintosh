"""Build the host-only SEC2/PMU boot oracle for check_gp106_loaders."""
from pathlib import Path
import subprocess

from check_gp106_channel import pinned
import check_gp106_sec2 as sec2


def build(source, root, flags, acr_digest):
    def read(path, digest):
        return pinned(source/"nvkm"/path, digest).decode()

    def block(text, start):
        first = text.index(start)
        return text[first:text.index("\n}", first)+2] + "\n"

    def ports(text, name):
        keep = (".debug =", ".bind_inst =", ".bind_stat =", ".bind_intr =", ".imem_pio =",
                ".dmem_pio =", ".emem_addr =", ".emem_pio =", ".start =")
        lines = block(text, "gp102_"+name+"_flcn = {").splitlines()
        chosen = [line for line in lines if line.strip().startswith(keep)]
        if len(chosen) != (9 if name == "sec2" else 6):
            raise ValueError("Incomplete controller bindings")
        return "static const struct ports " + name + "_ports = {\n" + "\n".join(chosen) + "\n};\n"

    gm = read("falcon/gm200.c", sec2.PIO["gm200.c"])
    pmu = read("subdev/pmu/gm200.c", "809b96eadd579890043fe01cd2d6d7b246dbadf1c681f22dc68ac84b04baeb92")
    pmu_table = read("subdev/pmu/gp102.c", "d66ce8bc6e2e0cc337d0ed52dbf3484d840422ce0e75e167394bad00a299a2a1")
    engine = read("engine/sec2/gp102.c", sec2.SOURCES["nvkm/engine/sec2/gp102.c"])
    start = read("falcon/v1.c", "e70866998b34433a30b7b03a5f614332ac2902cc252bb15aecc3f0cd827bf9c9")
    service = read("engine/sec2/base.c", "9d2c099ed6c8f346472f043c94f87e6a236f982a8f58355a7fc020fe23753184")
    acr = read("subdev/acr/gp102.c", acr_digest)
    types, pio = sec2.pio_reference(source)
    code = (pio[:pio.index("static const struct ports gp102")] +
            gm[gm.index("static void\ngm200_flcn_pio_imem_wr_init("):
               gm.index("int\ngm200_flcn_reset_wait_mem_scrubbing(")] +
            block(pmu, "void\ngm200_pmu_flcn_bind_inst(") +
            block(gm, "int\ngm200_flcn_fw_load(") +
            block(gm, "int\ngm200_flcn_fw_boot(") +
            block(start, "void\nnvkm_falcon_v1_start(") +
            block(service, "static int\nnvkm_sec2_init(") +
            ports(engine, "sec2") + ports(pmu_table, "pmu"))
    for name in ("load", "unload"):
        row = block(acr, f"gp102_acr_{name}_fwif[] = {{").splitlines()[1]
        fields = row.strip().removeprefix("{ ").removesuffix(" },").split(", ")
        if len(fields) != 6 or fields[3] != ("NVKM_ACR_HSF_SEC2" if name == "load" else "NVKM_ACR_HSF_PMU"):
            raise ValueError("Unexpected high security firmware interface")
        code += f"static const u32 {name}_ok={int(fields[4], 0)}, {name}_clear={int(fields[5], 0)};\n"
    (root/"pio-types.h").write_text(types)
    (root/"boot-ops.h").write_text(code)
    obj = root/"boot.o"
    subprocess.run(["/usr/bin/clang", "-std=gnu11", *flags, "-Wno-unused-parameter",
                    "-I", root, "-c", Path(__file__).with_name("gp106_boot_reference.c"),
                    "-o", obj], check=True, timeout=60)
    return obj
