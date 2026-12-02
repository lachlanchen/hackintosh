"""Compare the native GR decoder to an independent unpack of the pinned GP106 tables."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
TABLES = (
    ("sw_nonctx.bin", 312, "29b22445ed536a852908ec6f1600fe757951de7dd7eff73c627f614639543172"),
    ("sw_ctx.bin", 518, "eec97c35ccf2c66125c490c12a33f73d8a44fd6826d083100c6ef7f11f0ed0e6"),
    ("sw_bundle_init.bin", 960, "5f543872e72731f164e9e9f1fc19fc30e73a508629d2c6d0724fe6247c976c50"),
    ("sw_method_init.bin", 1536, "1123176ec93df9046b3fb5071141235424c101e405294f505494e00ba925a719"),
)


def check(folder):
    with tempfile.TemporaryDirectory() as temp:
        exe = Path(temp) / "check-table"
        subprocess.run(["c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                        ROOT/"tests/gp106_gr_table.cpp", "-o", exe], check=True)
        subprocess.run([exe], check=True)
        for kind, (name, count, digest) in enumerate(TABLES):
            with (folder/name).open("rb") as f:
                data = f.read(65537)
            if hashlib.sha256(data).hexdigest() != digest:
                raise ValueError(f"{name}: not the reviewed firmware")
            native = subprocess.run([exe, str(kind)], input=data, capture_output=True, check=True)
            decoded = [tuple(map(int, line.split())) for line in native.stdout.splitlines()]
            expected = []
            for record in struct.iter_unpack("<III" if kind == 1 else "<II", data):
                address, value = record[0], record[-1]
                if kind == 3:
                    expected.append(((address // 65536)*4, value, 0, address % 65536))
                else:
                    expected.append((address, value, record[1] if kind == 1 else 0, 0))
            if len(expected) != count or decoded != expected:
                raise ValueError(f"{name}: native decode mismatch")
            print(f"{name}: {count} records match")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("gr_directory", type=Path)
    check(p.parse_args().gr_directory)
