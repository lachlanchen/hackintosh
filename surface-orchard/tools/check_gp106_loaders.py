"""Compare GP106 loader records and high-security staging with Linux v6.12 in memory."""
import argparse
from hashlib import sha256
from pathlib import Path
import struct
import subprocess
import tempfile

import check_gp106_firmware as fw

# Relative to drivers/gpu/drm/nouveau. Never compile unknown source.
SOURCES = {
    "nvkm/engine/sec2/gp102.c": "f4b92c72ed90e7aa828d271012611f6b83df8555a578756f269a0ad10a378050",
    "nvkm/engine/gr/gm200.c": "45e36f384792c84078e47909927b9c77ccc0d48cf2b30b7b6cc936ab06d84e18",
    "include/nvkm/engine/falcon.h": "f6bc13c54ad465439f6a52fc9960f2aa65a3a6cd24e772e1c612080cb4c1e4bd",
    "include/nvfw/ls.h": "f1611627263b9911a57d80efd905c13327c687ba8642c638d66161dfed5b44b2",
    "include/nvfw/flcn.h": "d3c894670485f624a0efed951e2fe16546c976158b034ada566dcf33eb0273fb",
    "nvkm/subdev/acr/lsfw.c": "6003b059c360f223a726d6ad4d1f525a19d0407ecf812491081d0136f5c1a5ae",
    "nvkm/falcon/fw.c": "4b03f824b75668002389a6ee3e208160c9b3b3eb459cc40460bbed0f6898d667",
    "nvkm/subdev/acr/gp102.c": "9f7c39455b8656e99223c736056bbb84bc8bb0691cf87b6053168cd9bf3c5811",
    "nvkm/subdev/acr/gm200.c": "e3eb342d116930173c65db020da642eca92e4953fd012976676b98c19af34c62",
    "include/nvfw/hs.h": "d9d2e5d09de9af6f943a9a7a997a571585c63285a2cc7e43c77c8c41b2449580",
    "include/nvfw/fw.h": "29524e3b1586a674924d5019a2f694b5eb47737032e75c91b4ba2c443cf5e27a",
    "include/nvfw/acr.h": "8673936f9cbff523f125a7fddb1190e186559739fc35fab5e7385ff6d4da62ac",
}


def sections(folder):
    parts = {}
    for path, digest in SOURCES.items():
        with (folder/path).open("rb") as stream:
            data = stream.read(65537)
        if len(data) > 65536 or sha256(data).hexdigest() != digest:
            raise ValueError("Require the pinned v6.12 source: " + path)
        parts[path] = data.decode()

    def block(path, begin):
        source = parts[path]
        start = source.index(begin)
        end = source.index("\n", source.index("\n}", start) + 1)
        return source[start:end] + "\n"

    fields = (block("include/nvfw/ls.h", "struct nvfw_ls_desc_head {") +
              block("include/nvkm/engine/falcon.h", "enum nvkm_falcon_dmaidx {") +
              block("include/nvfw/flcn.h", "struct flcn_bl_dmem_desc_v1 {") +
              block("include/nvfw/flcn.h", "struct flcn_bl_dmem_desc_v2 {"))
    ops = (block("nvkm/subdev/acr/lsfw.c", "static void\nnvkm_acr_lsfw_from_desc(") +
           block("nvkm/engine/sec2/gp102.c", "void\ngp102_sec2_acr_bld_write_1(") +
           block("nvkm/engine/sec2/gp102.c", "void\ngp102_sec2_acr_bld_patch_1(") +
           block("nvkm/engine/gr/gm200.c", "static void\ngm200_gr_acr_bld_write(") +
           block("nvkm/engine/gr/gm200.c", "static void\ngm200_gr_acr_bld_patch("))
    hs_fields = (block("include/nvfw/fw.h", "struct nvfw_bin_hdr {") +
                 block("include/nvfw/fw.h", "struct nvfw_bl_desc {") +
                 block("include/nvfw/hs.h", "struct nvfw_hs_header {") +
                 block("include/nvfw/hs.h", "struct nvfw_hs_load_header {") +
                 block("include/nvfw/acr.h", "struct flcn_acr_desc_v1 {") +
                 block("include/nvkm/engine/falcon.h", "enum nvkm_falcon_dmaidx {") +
                 block("include/nvfw/flcn.h", "struct flcn_bl_dmem_desc_v1 {"))
    hs_ops = (block("nvkm/falcon/fw.c", "int\nnvkm_falcon_fw_sign(") +
              block("nvkm/falcon/fw.c", "int\nnvkm_falcon_fw_ctor_hs(") +
              block("nvkm/falcon/fw.c", "int\nnvkm_falcon_fw_patch(") +
              block("nvkm/subdev/acr/gp102.c", "int\ngp102_acr_load_setup(") +
              block("nvkm/subdev/acr/gm200.c", "int\ngm200_acr_hsfw_load_bld("))
    return fields, ops, hs_fields, hs_ops


def records(files):
    plan = fw.reference(files)
    bank = fw.reference_bank(files, plan)
    payload = bytearray(files[4])
    for _, _, offset in plan[:3]:
        record = bytearray(bank[offset:offset+256])
        payload.extend(record)
        for base in (36, 64):
            relative, = struct.unpack_from("<Q", record, base)
            struct.pack_into("<Q", record, base, relative + (1 << 32))
        payload.extend(record)
    return payload


def check(source, firmware, *, mapped=False, dma=False, controller=False, windows=False,
          graphics=None, bound=False, queue=False, training=False, upload=False, sync=False, ports=False, resident=False,
          device=False, card=False, instance=False, record=False):
    instance = instance or record
    card = card or instance
    device = device or card
    resident = resident or device
    ports = ports or resident
    sync = sync or ports
    upload = upload or sync
    training = training or upload
    queue = queue or training
    bound = bound or queue
    if bound and graphics is None:
        raise ValueError("The context worker needs the GP106 graphics headers")
    windows = windows or graphics is not None
    controller = controller or windows
    if dma and controller:
        raise ValueError("Build the DMA owner and controller separately")
    mapped = mapped or dma or controller
    fields, ops, hs_fields, hs_ops = sections(source)
    files = [fw.read_checked(firmware/name, size, digest) for name, size, digest in fw.FILES]
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root/"fields.h").write_text(fields)
        (root/"operations.h").write_text(ops)
        exe = root/"compare"
        subprocess.run(["/usr/bin/clang", "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", root,
                        Path(__file__).with_name("gp106_loader_reference.c"), "-o", exe], check=True, timeout=30)
        data = records(files)
        subprocess.run([exe], input=data, check=True, timeout=5)
        for i in range(6):
            changed = data.copy()
            changed[656+256*i+36] ^= 1
            if subprocess.run([exe], input=changed, timeout=5).returncode != 10+i:
                raise ValueError("Reference verifier did not isolate a corrupt record")
        (root/"hs_fields.h").write_text(hs_fields)
        (root/"hs_ops.h").write_text(hs_ops)
        flags = ["-O1", "-Wall", "-Wextra", "-Werror", "-fno-omit-frame-pointer",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all"]
        obj = root/"hs.o"
        subprocess.run(["/usr/bin/clang", "-std=c11", *flags, "-I", root, "-c",
                        Path(__file__).with_name("gp106_hs_reference.c"), "-o", obj], check=True, timeout=30)
        test = root/"hs"
        extra = []
        if mapped:
            from check_gp106_channel import launch, pinned
            data, _ = launch.training_image(fw.ROOT/"gpu/step.sm61.cubin")
            (root/"OrchardStepImage.hpp").write_text(launch.extract(data).header(), encoding="ascii")
            header = fw.ROOT/"build/pascal-launch/clc1c0qmd.h"
            (root/header.name).write_bytes(pinned(header, launch.HEADER_HASH))
            # The temporary comparison executable is named "compare".
            # It must never shadow the C++ <compare> system header.
            extra = ["-iquote", root, "-DORCHARD_ACR_SPACE", "-Wl,-dead_strip",
                     *(fw.ROOT/"gpu/gp106"/f for f in ("AcrSpace.cpp", "FrameArena.cpp",
                       "Sec2Exchange.cpp", "Sec2Transport.cpp", "FecsExchange.cpp"))]
        if controller:
            from check_gp106_boot import build
            extra += ["-DORCHARD_FALCON_BOOT", fw.ROOT/"gpu/gp106/FalconBoot.cpp",
                      build(source, root, flags, SOURCES["nvkm/subdev/acr/gp102.c"])]
        if windows:
            extra += ["-DORCHARD_FALCON_WINDOW", fw.ROOT/"gpu/gp106/FalconWindow.cpp",
                      fw.ROOT/"gpu/gp106/EngineRoute.cpp"]
        if graphics is not None:
            from check_gp106_boot import build_graphics
            extra += ["-DORCHARD_FECS_WINDOW", fw.ROOT/"gpu/gp106/GraphicsWindow.cpp",
                      fw.ROOT/"gpu/gp106/FirstSpace.cpp", build_graphics(source, graphics, root, flags)]
        tables = b""
        if bound:
            from check_gp106_boot import context_inputs
            tables = context_inputs(source, firmware)
            extra += ["-DORCHARD_BOUND_WINDOW", *(fw.ROOT/"gpu/gp106"/name for name in
                      ("GrBound.cpp", "GrProgram.cpp", "BoundWindow.cpp"))]
        if dma or queue:
            from check_gp106_context import dma_headers
            include = root/"fixture"
            include.mkdir()
            dma_headers(include)
            extra += ["-DORCHARD_QUEUE_WINDOW" if queue else "-DORCHARD_ACR_DMA",
                      "-I", include, "-iquote", fw.ROOT/"tests",
                      *(fw.ROOT/"gpu/gp106"/f for f in ("QueueWindow.cpp" if queue else "AcrMemory.cpp",
                        "TrainingMemory.cpp", "QueueBacking.cpp"))]
        if training:
            extra += ["-DORCHARD_TRAINING_WINDOW", *(fw.ROOT/"gpu/gp106"/f for f in
                      ("TrainingWindow.cpp", "TrainingRun.cpp", "QueueControl.cpp", "UserdPort.cpp",
                       "Runlist.cpp", "ChannelSteps.cpp", "ScheduledEngine.cpp",
                       "FifoPort.cpp", "UserdWindow.cpp"))]
        if upload:
            extra += ["-DORCHARD_UPLOAD_WINDOW"]
        if sync:
            extra += ["-DORCHARD_UPLOAD_SYNC"]
        if ports:
            extra += ["-DORCHARD_UPLOAD_PORT"]
        if resident:
            extra += ["-DORCHARD_RESIDENT_WINDOW"]
        if device:
            extra += ["-DORCHARD_DEVICE_WINDOW"]
        if record:
            extra += ["-DORCHARD_RECORD_WINDOW"]
        if instance:
            extra += ["-DORCHARD_INSTANCE_WINDOW"]
        if card:
            extra += ["-DORCHARD_CARD_WINDOW", fw.ROOT/"gpu/gp106/CardWindow.cpp"]
        if windows or dma:
            extra += [fw.ROOT/"gpu/gp106"/f for f in ("GrContext.cpp", "GrDistribution.cpp",
                      "GrWorkspace.cpp", "ChannelImage.cpp", "ChannelTrace.cpp")]
        subprocess.run(["/usr/bin/clang++", "-std=c++17", *flags, "-DORCHARD_HS_REFERENCE",
                        fw.ROOT/"tests/gp106_firmware.cpp", fw.ROOT/"gpu/gp106/FirmwareBank.cpp",
                        *extra, obj, "-o", test], check=True, timeout=300 if mapped else 60)
        bank = fw.reference_bank(files, fw.reference(files))
        if sha256(bank).hexdigest() != fw.BANK_SHA256:
            raise ValueError("Unexpected input firmware bank")
        frames = b"".join(struct.pack("<I", len(component)) + component for component in files)
        subprocess.run([test, "layout"], input=frames + tables + bank, check=True,
                       timeout=180 if dma or controller else 20)
    print("Matched all six upstream records and rejected each injected error. Host memory only.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nouveau", type=Path)
    parser.add_argument("gp106", type=Path)
    parser.add_argument("--mapped", action="store_true", help="walk the private ACR page tables too")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--dma", action="store_true", help="also test the private host DMA owner against IOKit fixtures")
    mode.add_argument("--controller", action="store_true", help="compare SEC2/PMU boot writes without MMIO")
    mode.add_argument("--windows", action="store_true", help="exercise the same writes through RAM-backed pages")
    mode.add_argument("--graphics", type=Path, metavar="GP106_HEADERS",
                      help="also compare FECS/GPCCS startup, size, bind and context save")
    mode.add_argument("--bound", type=Path, metavar="GP106_HEADERS",
                      help="run the complete context worker between FECS bind and save on RAM")
    mode.add_argument("--queue", type=Path, metavar="GP106_HEADERS",
                      help="also preserve one training DMA reservation across the controller handoff")
    mode.add_argument("--training", type=Path, metavar="GP106_HEADERS",
                      help="drive the fixed training scheduler and shutdown on the same simulated mappings")
    mode.add_argument("--device", type=Path, metavar="GP106_HEADERS",
                      help="drive the device queue through the uploaded context's own mappings")
    mode.add_argument("--record", type=Path, metavar="GP106_HEADERS",
                      help="capture and pin routing and graphics inputs before opening the window")
    mode.add_argument("--instance", type=Path, metavar="GP106_HEADERS",
                      help="use the card aperture for the FECS instance, temporary tree and save")
    mode.add_argument("--card", type=Path, metavar="GP106_HEADERS",
                      help="also acquire the complete training BAR set from the IOKit PCI fixture")
    mode.add_argument("--resident", type=Path, metavar="GP106_HEADERS",
                      help="monitor channel identity and faults through completion and release")
    mode.add_argument("--ports", type=Path, metavar="GP106_HEADERS",
                      help="hold the same GP106 mappings through FIFO and USERD handoff")
    mode.add_argument("--sync", type=Path, metavar="GP106_HEADERS",
                      help="check the GP106 flush and per-directory invalidation sequence during upload")
    mode.add_argument("--upload", type=Path, metavar="GP106_HEADERS",
                      help="copy and compare the channel through a RAM model of the VRAM aperture")
    args = parser.parse_args()
    check(args.nouveau, args.gp106, mapped=args.mapped, dma=args.dma,
          controller=args.controller, windows=args.windows,
          graphics=args.graphics or args.bound or args.queue or args.training or args.upload or args.sync or args.ports or args.resident or args.device or args.card or args.instance or args.record,
          bound=args.bound is not None, queue=args.queue is not None, training=args.training is not None,
          upload=args.upload is not None, sync=args.sync is not None, ports=args.ports is not None,
          resident=args.resident is not None, device=args.device is not None, card=args.card is not None,
          instance=args.instance is not None, record=args.record is not None)
