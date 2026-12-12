"""Compare three offline GP106 loader records with upstream Linux v6.12."""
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
    "nvkm/subdev/acr/lsfw.c": "6003b059c360f223a726d6ad4d1f525a19d0407ecf812491081d0136f5c1a5ae"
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
    return fields, ops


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


def check(source, firmware):
    fields, ops = sections(source)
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
    print("Matched all six upstream records and rejected each injected error. Host memory only.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("nouveau", type=Path)
    parser.add_argument("gp106", type=Path)
    args = parser.parse_args()
    check(args.nouveau, args.gp106)
