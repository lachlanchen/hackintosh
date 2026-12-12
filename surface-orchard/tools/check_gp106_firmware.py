"""Offline GP106 firmware qualification. Never upload, execute or emit firmware."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
# Order is also the byte-stream ABI of tests/gp106_firmware.cpp.
FILES = (
    ("acr/bl.bin", 1280, "01326cc997716bebb0eab9fe1f463fffa0ee586079e4ca0e5bb096ab6fcfedab"),
    ("acr/ucode_load.bin", 17152, "5d2ce92a781c6c42a781a50badfbfc7db9267945996ee46aaa15429facdf2920"),
    ("acr/unload_bl.bin", 1280, "dcee20bfa564da6a8fadc21dd9e0087d45f630b8b18f8e296954a3b8f0e28173"),
    ("acr/ucode_unload.bin", 3328, "1f139e5ada193fc191ed9a235a53901076d0008f3ea15ab7ca66d33748ea6a03"),
    ("sec2/desc-1.bin", 656, "0d0ce7988281fc9115d3c6320e7b904d530719ddeacdd85ea29f744ba7b039ee"),
    ("sec2/image-1.bin", 109568, "90404a9c365eb9b2d3f692c255bc3b50af9313ccae73306df369ec712c4b511e"),
    ("sec2/sig-1.bin", 192, "14c3524427b08a6dca1fc846f3830387ee835c3257792860783e5e4148833ebb"),
    ("gr/fecs_bl.bin", 576, "58a14906a9ad69a141ea417481a9464928aa0e56cff98a35753d712a91029ac7"),
    ("gr/fecs_inst.bin", 20927, "5112f12dbfdc5eb9fb5b00b443039e0d40c2be4d2a9fba2ccb2706c0000f947f"),
    ("gr/fecs_data.bin", 2256, "49288ac6c6e48f2e329d7c92a99cfcb259ab479f45744feb21b55e78c75a54a9"),
    ("gr/fecs_sig.bin", 192, "1bcf5680d39eac6f0b641867836729c39f560de6d209c260583e6b080a75d996"),
    ("gr/gpccs_bl.bin", 576, "af1d42219e8184c10ab89fcd93607b36b2240c9c56e239ec797946890c8064c2"),
    ("gr/gpccs_inst.bin", 13307, "36ad0ee74de6b79a4101cc6c4d4aa7618c49a967571c044b37f51d0f536cd52c"),
    ("gr/gpccs_data.bin", 1832, "4f468ae62a5abbb158ce6303962755ca3f77df4ea697b7aadc6a970a5920ee27"),
    ("gr/gpccs_sig.bin", 192, "b9681338ccbc9d367fcc76c0e2dfae935dc9c8b932c2a2b218e6a81450438b1f"),
)


def read_checked(path, size, digest):
    if not path.is_file():
        raise ValueError(f"{path.name}: expected a regular firmware file")
    with path.open("rb") as stream:
        data = stream.read(size + 1)
    if len(data) != size or hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"{path.name}: not the reviewed GP106 firmware")
    return data


def reference(files):
    """Independently derive the three relative image locations from input lengths."""
    def aligned(value, unit=256):
        return ((value + unit - 1) // unit) * unit

    boot, app = struct.unpack_from("<I12xI", files[4], 84)
    if aligned(boot) + app != len(files[5]):
        raise ValueError("SEC2 application extent mismatch")
    cursor = aligned(11 * 24) + 256
    plan = []
    lengths = [len(files[5])]
    for base in (7, 11):
        loader, = struct.unpack_from("<I", files[base], 44)
        lengths.append(sum(map(aligned, (loader, len(files[base + 1]), len(files[base + 2])))))
    for size in lengths:
        image = aligned(cursor + 192 + 12 * 4, 4096)
        loader_data = aligned(image + size)
        plan.append((cursor, image, loader_data))
        cursor = loader_data + 256
    bank = aligned(cursor, 262144)
    return plan + [(cursor, bank, bank * 2)]


def check(folder):
    files = [read_checked(folder / name, size, digest) for name, size, digest in FILES]
    expected = reference(files)
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "gp106-metadata"
        subprocess.run(["c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                        ROOT / "tests/gp106_firmware.cpp", "-o", exe], check=True)
        frames = b"".join(struct.pack("<I", len(data)) + data for data in files)
        result = subprocess.run([exe, "layout"], input=frames, stdout=subprocess.PIPE, check=True)
        actual = [tuple(map(int, line.split())) for line in result.stdout.splitlines()]
        if actual != expected:
            raise ValueError("Native GP106 layout disagrees with host decoder")
    print("15 file hashes match: ACR load/unload, SEC2 revision 1, FECS and GPCCS")
    for name, (header, image, loader) in zip(("SEC2", "FECS", "GPCCS"), actual):
        print(f"{name}: relative header {header}, image {image}, loader data {loader}")
    used, bank, total = actual[-1]
    print(f"Planned footprint: {used} bytes in {bank} byte bank, {total} including shadow")
    print("Offline only: no GPU access, signature authentication or CUDA execution")


def observe(folder):
    try:
        check(folder)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"GP106 firmware not qualified: {error}")
        return 1
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("gp106_directory", type=Path)
    raise SystemExit(observe(parser.parse_args().gp106_directory))
