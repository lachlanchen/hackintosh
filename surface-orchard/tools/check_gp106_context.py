"""Compare the offline Pascal context writers with the corresponding Linux v6.12 functions."""
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

from check_gp106_channel import pinned, launch, ROUTINES as CHANNEL_PINS

PINS = {
    "gr/ctxgp104.c": "fc31ddccb006d204f499ea0bea9ba13ae7493dcc9366ae7baf43e1a0bf38f237",
    "gr/gp104.c": "9465bfed4d64a00d20eb5f27a0b03fa4109256c5a3e07f8f4c1ffa42ec71aa45",
    "gr/ctxgp102.c": "7c91270691f0967a691f2166dca0d36d353d987eb915d36366e5f532a9061d4f",
    "gr/ctxgp100.c": "c76ab47b0ad6862bb87f587908ceacda334737d990a9385833bf369faba44b0b",
    "gr/ctxgm107.c": "fa39406ede888ade53875c9f9cd1388d442d4f5197b9bc6cdab43836097feb7f",
    "gr/ctxgf100.c": "f22a88255ddcaf1089965903a172f79dee6103a1650b431c355d402689c71b6f",
    "gr/gf100.c": "bf6f0d5d5578ba2c0eafeb7d57864f124624f5e34978fc9eb82f181e84b73e2d",
    "gr/gf100.h": "513d4fc9b4b63b7b6cf9b6780a5135cd8d757bd1339755c58e548054ffc353c0",
    "device/base.c": "ac7eb1bbffb41b43b336cc59eaca86b7317632a0b353805b4359af78b70ef7ab",
}
ROUTINES = {
    "ctxgf100.c": ("gf100_grctx_patch_wr32", "gf100_grctx_generate_attrib_cb"),
    "ctxgm107.c": ("gm107_grctx_generate_bundle", "gm107_grctx_generate_attrib_cb"),
    "ctxgp100.c": ("gp100_grctx_generate_pagepool", "gp100_grctx_generate_attrib_cb"),
    "ctxgp102.c": ("gp102_grctx_generate_attrib_cb_size", "gp102_grctx_generate_attrib"),
    "gf100.c": ("gf100_gr_chan_bind",),
}


def reference(nouveau, *, initial_pins=None):
    pins = PINS if initial_pins is None else {**PINS, **initial_pins}
    files = {Path(name).name: pinned(nouveau/"nvkm/engine"/name, pin).decode()
             for name, pin in pins.items()}
    chip = files["base.c"].split("nv136_chipset = {", 1)[1].split("\n};", 1)[0]
    if ('"GP106"' not in chip or "gp104_gr_new" not in chip or "gp100_fifo_new" not in chip or
            "&gp104_grctx" not in files["gp104.c"]):
        raise ValueError("Unexpected GP106 engine")
    parts = [line for line in files["gf100.h"].splitlines()
             if line.startswith(("#define GPC_UNIT(", "#define PPC_UNIT("))]
    routines = dict(ROUTINES)
    if initial_pins is not None:
        del routines["gf100.c"]
        routines["ctxgk104.c"] = ("gk104_grctx_generate_unkn",)
        routines["ctxgm200.c"] = ("gm200_grctx_generate_r419a3c",)
        routines["ctxgf100.c"] += ("gf100_grctx_generate_main",)
    for filename, symbols in routines.items():
        source = files[filename]
        for symbol in symbols:
            at = source.index("\n"+symbol+"(")
            parts.append(source[source.rindex("\n", 0, at):source.index("\n}", at)+2])
    # Use the selected GP104 constants and callbacks, in the original order.
    ctx = files["ctxgp104.c"]
    desc = ctx[ctx.index("\t.bundle ="):ctx.index("\t.sm_id =")]
    if initial_pins is not None:
        desc += ctx[ctx.index("\t.unkn ="):ctx.index("\t.bundle =")]
        desc += ctx[ctx.index("\t.r419a3c ="):ctx.index("\n};", ctx.index("\t.r419a3c ="))]
    parts.append("static const struct gf100_grctx_func config = {\n"+desc+"};")
    counts = re.findall(r"\.(?:gpc_nr|tpc_nr|ppc_nr) = [0-9]+,", files["gp104.c"])
    if len(counts) != 3:
        raise ValueError("Missing GP104 topology limits")
    parts.append("static const struct gf100_gr_func engine = { " + " ".join(counts) + " .grctx=&config };")
    if initial_pins is not None:
        return "\n".join(parts)+"\n"
    gr = files["gf100.c"]
    start = gr.index("\tgr->func->grctx->pagepool(chan,")
    block = gr[start:gr.index("\tif (gr->func->grctx->patch_ltc)", start)]
    parts.append("static void generate(struct gf100_gr_chan *chan) {\n"
                 "    struct gf100_gr *gr=chan->gr;\n"+block+"}\n")
    return "\n".join(parts)


def mappings(nouveau):
    routines = {"engine/fifo/gk104.c": ("gk104_ectx_bind",),
                "subdev/mmu/vmmgf100.c": ("gf100_vmm_aper", "gf100_vmm_join_"),
                "subdev/mmu/vmmgp100.c": ("gp100_vmm_pde", "gp100_vmm_pgt_pte", "gp100_vmm_join")}
    parts = []
    fifo = pinned(nouveau/"nvkm/engine/fifo/gp100.c", CHANNEL_PINS["engine/fifo/gp100.c"][0])
    if b"&gk104_engn," not in fifo:
        raise ValueError("Unexpected Pascal FIFO engine")
    for name, symbols in routines.items():
        source = pinned(nouveau/"nvkm"/name, CHANNEL_PINS[name][0]).decode()
        for symbol in symbols:
            at = source.index("\n"+symbol+"(")
            parts.append(source[source.rindex("\n", 0, at):source.index("\n}", at)+2])
        if name.endswith("vmmgp100.c"):
            at = source.index("\n\tmap->type |= BIT(0);", source.index("\ngp100_vmm_valid("))
            flags = source[at:source.index("\n\treturn 0;", at)]
            parts.append("static void flags(struct nvkm_vmm_map *map, int aper, int vol, int priv,"
                         " int ro, int kind) {" + flags + "\n}\n")
    return "\n".join(parts)


def fecs_methods(nouveau):
    path = nouveau / "nvkm/engine/gr"
    gr = pinned(path / "gf100.c", PINS["gr/gf100.c"]).decode()
    ctx = pinned(path / "ctxgf100.c", PINS["gr/ctxgf100.c"]).decode()
    methods = []
    for name in ("set_watchdog_timeout", "discover_image_size", "discover_zcull_image_size",
                 "discover_pm_image_size", "bind_pointer", "wfi_golden_save"):
        at = gr.index("\ngf100_gr_fecs_" + name + "(")
        methods.append(gr[gr.rindex("\n", 0, at):gr.index("\n}", at) + 2])
    # Only mailbox methods, context pointer and acknowledgments. No reset
    # or GR configuration code from either routine enters the fixture.
    start = gr.index("\tgf100_gr_fecs_set_watchdog_timeout(gr,", gr.index("\ngf100_gr_init_ctxctl_ext("))
    sequence = gr[start:gr.index("\n\t/*XXX:", start)]
    methods.append("static int discover(struct gf100_gr *gr) {\nint ret;\n" + sequence + "\nreturn 0;\n}")
    start = ctx.index("#define CB_RESERVED ")
    methods.append(ctx[start:ctx.index("\n", start)])
    setup = ctx.index("\tnvkm_kmap(inst);", ctx.index("\ngf100_grctx_generate("))
    bind = ctx[setup:ctx.index("\n\t\tnvkm_kmap(data);", setup)]
    save = ctx.index("\t\tret = gf100_gr_fecs_wfi_golden_save(", setup)
    methods.append("""static int capture(struct gf100_gr *gr, struct nvkm_gpuobj *inst,
                           const struct nvkm_vma *ctx) {
    int ret = -EINVAL;
    u64 addr;
""" + bind + ctx[save:ctx.index("\n\t\tnvkm_mask", save)] + """
    }
done_inst:
    return ret;
}""")
    return "\n".join(methods)


FIFO_PINS = {
    "gm107.c": "5f931394bbf314d65119713936468c5e5d9bd7181f6ea622721014a4ffa4e621",
    "gf100.c": "049a0ff8c473d28c40b97f6482c47f974338f3df2660e8bb2dd70bfb29e49371",
    "uchan.c": "da085333c6aaa1789d8df8656ead119d851b7e2e5f0f43ca668221e3d37d2fef",
    "chan.c": "a85c3ed9aee6f578523a5a427d2214453d71d7ec2960684a07f3ee2157840bc6",
    "runl.c": "ff0b89d720769d341363739e0073187bab39635f272f30b4daa3f899163de51b",
    "nv50.c": "15f3770ed12fa370763aa3279815e951160c3fa4270ca40aa68e5361cc3e079c",
}


def fifo_methods(nouveau):
    folder = nouveau / "nvkm/engine/fifo"
    code = {name: pinned(folder/name, digest).decode() for name, digest in FIFO_PINS.items()}
    for name in ("gk104.c", "gk110.c", "gp100.c"):
        code[name] = pinned(folder/name, CHANNEL_PINS["engine/fifo/"+name][0]).decode()
    # GP100's channel table uses instance-only bind, not gk104_chan_bind.
    if not all(token in code["gp100.c"] for token in (
            "&gm107_chan", "&gk110_cgrp, .force = true", ".preempt_pending = gf100_runl_preempt_pending",
            ".update = nv50_runl_update", ".pending = gk104_runl_pending")):
        raise ValueError("Unexpected Pascal FIFO")
    ops = code["gm107.c"].split("gm107_chan = {", 1)[1].split("\n};", 1)[0]
    methods = ("gk104_chan_bind_inst", "gk104_chan_start", "gk104_chan_stop", "gk104_chan_unbind")
    if not all("= "+name+"," in ops for name in methods + ("gk110_chan_preempt",)):
        raise ValueError("Unverified channel operations")
    def extract(file, name):
        source = code[file]
        pos = source.index("\n"+name+"(")
        return source[source.rindex("\n", 0, pos)+1:source.index("\n}", pos)+2]
    return "\n".join([*(extract("gk104.c", fn) for fn in (*methods, "gk104_runl_pending")),
                      extract("gk110.c", "gk110_cgrp_preempt"),
                      extract("gf100.c", "gf100_runl_preempt_pending"),
                      extract("uchan.c", "nvkm_uchan_init"), extract("uchan.c", "nvkm_uchan_fini")])


def runlist_commit(nouveau):
    folder = nouveau / "nvkm/engine/fifo"
    proto = pinned(folder/"gp100.c", CHANNEL_PINS["engine/fifo/gp100.c"][0]).decode()
    ops = proto.split("gp100_runl = {", 1)[1].split("\n};", 1)[0]
    if not all(item in ops for item in (".commit = gk104_runl_commit,", ".size = 8,", ".runqs = 2,")):
        raise ValueError("Unverified Pascal submission method")
    source = pinned(folder/"gk104.c", CHANNEL_PINS["engine/fifo/gk104.c"][0]).decode()
    start = source.index("\nvoid\ngk104_runl_commit(")
    return source[start:source.index("\n}", start)+2]


def window_methods(nouveau):
    base = pinned(nouveau/"nvkm/engine/device/base.c", PINS["device/base.c"]).decode()
    chip = base.split("nv136_chipset = {", 1)[1].split("\n};", 1)[0]
    if '"GP106"' not in chip or not re.search(r"\.imem\s+= \{ 0x00000001, nv50_instmem_new \}", chip):
        raise ValueError("Unexpected GP106 instance memory")
    digest = "0fd5655d95638a3df042c8e42d064e15be8cf44bb5211f4585dd4491f60c1b96"
    source = pinned(nouveau/"nvkm/subdev/instmem/nv50.c", digest).decode()
    start = source.index("\nstatic void\nnv50_instobj_wr32_slow(")
    read = source.index("\nstatic u32\nnv50_instobj_rd32_slow(", start)
    return source[start:source.index("\n}", read)+2]


def dma_headers(work):
    (work/"OrchardExpectedWeights.hpp").write_text(launch.reference_header(), encoding="ascii")
    for name in ("IOKit/IOTypes.h", "IOKit/IOBufferMemoryDescriptor.h", "IOKit/IODMACommand.h",
                 "IOKit/IOLib.h", "libkern/OSByteOrder.h", "mach/task.h", "IOKit/pci/IOPCIDevice.h",
                 "IOKit/IOMapper.h", "IOKit/IOMemoryDescriptor.h"):
        header = work/name
        header.parent.mkdir(parents=True, exist_ok=True)
        header.symlink_to(launch.ROOT/"tests/gp106_dma_fixture.hpp")


def check(nouveau, *, slow_host=False):
    with tempfile.TemporaryDirectory() as tmp:
        # Wall time includes cooling pauses on a thermally limited test host.
        build_limit = 1800 if slow_host else 45
        run_limit = 900 if slow_host else 45
        work = Path(tmp)
        (work/"gr_operations.h").write_text(reference(nouveau))
        (work/"gr_mappings.h").write_text(mappings(nouveau))
        (work/"gr_fecs.h").write_text(fecs_methods(nouveau))
        (work/"gp106_runlist.h").write_text(runlist_commit(nouveau))
        (work/"gp106_fifo.h").write_text(fifo_methods(nouveau))
        (work/"gp106_window.h").write_text(window_methods(nouveau))
        data, _ = launch.training_image(launch.ROOT/"gpu/step.sm61.cubin")
        (work/"OrchardStepImage.hpp").write_text(launch.extract(data).header(), encoding="ascii")
        header = launch.ROOT/"build/pascal-launch/clc1c0qmd.h"
        (work/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
        opts = ["-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-fno-omit-frame-pointer", "-I", work]
        obj, exe = work/"oracle.o", work/"test"
        subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c",
                        launch.ROOT/"tests/gp106_gr_reference.c", "-o", obj], check=True, timeout=300 if slow_host else 30)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_GR_ORACLE",
                        launch.ROOT/"tests/gp106_context.cpp", launch.ROOT/"tests/gp106_workspace.cpp",
                        *(launch.ROOT/"gpu/gp106"/f for f in ("GrContext.cpp", "GrDistribution.cpp", "GrWorkspace.cpp",
                                                            "ChannelImage.cpp", "ChannelTrace.cpp")),
                        obj, "-o", exe], check=True, timeout=build_limit)
        subprocess.run([exe], check=True, timeout=run_limit)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_GR_ORACLE",
                        "-DORCHARD_SEC2_FECS", "-DORCHARD_ACR_SPACE",
                        launch.ROOT/"tests/gp106_transport.cpp",
                        *(launch.ROOT/"gpu/gp106"/f for f in ("Sec2Exchange.cpp", "Sec2Transport.cpp",
                          "FecsExchange.cpp", "AcrSpace.cpp", "FrameArena.cpp", "GrContext.cpp",
                          "GrDistribution.cpp", "GrWorkspace.cpp", "ChannelImage.cpp", "ChannelTrace.cpp")),
                        obj, "-o", exe], check=True, timeout=build_limit)
        subprocess.run([exe], check=True, timeout=run_limit)
        exchange, window = work/"exchange.o", work/"window.o"
        for name, target in (("fecs", exchange), ("window", window)):
            subprocess.run(["/usr/bin/clang", "-std=c11", *opts, "-c",
                            launch.ROOT/f"tests/gp106_{name}_reference.c", "-o", target],
                           check=True, timeout=300 if slow_host else 30)
        dma_headers(work)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-iquote", launch.ROOT/"tests",
                        launch.ROOT/"tests/gp106_fifo_status.cpp", launch.ROOT/"gpu/gp106/FifoPort.cpp",
                        "-o", exe], check=True, timeout=build_limit)
        subprocess.run([exe], check=True, timeout=run_limit)
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *opts, "-DORCHARD_GR_ORACLE", "-DORCHARD_QUEUE_TEST",
                        "-iquote", launch.ROOT/"tests",
                        launch.ROOT/"tests/gp106_fecs.cpp", launch.ROOT/"tests/gp106_queue.cpp",
                        *(launch.ROOT/"gpu/gp106"/f for f in ("FecsExchange.cpp", "Sec2Exchange.cpp",
                          "FrameArena.cpp", "FirstSpace.cpp", "FrameProbe.cpp", "TrainingMemory.cpp", "TrainingRun.cpp",
                          "QueueBacking.cpp", "QueueControl.cpp", "UserdPort.cpp", "Runlist.cpp",
                          "ChannelSteps.cpp", "ScheduledEngine.cpp",
                          "FifoPort.cpp", "UserdWindow.cpp",
                          "GrContext.cpp", "GrDistribution.cpp", "GrWorkspace.cpp",
                          "ChannelImage.cpp", "ChannelTrace.cpp")),
                        obj, exchange, window, "-o", exe], check=True, timeout=build_limit)
        subprocess.run([exe], check=True, timeout=run_limit)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("nouveau", type=Path)
    p.add_argument("--slow-host", action="store_true", help="Allow longer compiler and host fixture wall times")
    args = p.parse_args()
    check(args.nouveau, slow_host=args.slow_host)
