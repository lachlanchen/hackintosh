"""Check SB2 IR timing against local Linux v6.12 data. No driver, device or sensor writes."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "7f18ae6eb76ab40c92877c3ea7ca8a6251adcadb88ff04376c6651e144c51e6b"


def tables(path):
    if path.is_symlink() or not path.is_file() or path.stat().st_size > 128 * 1024:
        raise ValueError("Require an ordinary ov7251.c source file")
    data = path.read_bytes()
    if sha256(data).hexdigest() != SOURCE:
        raise ValueError("Use the exact unmodified drivers/media/i2c/ov7251.c from Linux v6.12")
    text = data.decode("utf-8")
    # Compile only the declarations and constant data, never kernel routines.
    types = text[text.index("#define OV7251_SC_MODE_SELECT"):text.index("struct ov7251 {")]
    values = text[text.index("static const struct ov7251_pll1_cfg ov7251_pll1_cfg_19_2"):
                  text.index("static int ov7251_regulators_enable")]
    return types + values


def check(source):
    data = tables(source)
    with tempfile.TemporaryDirectory() as td:
        directory = Path(td)
        (directory/"ov7251_tables.h").write_text(data, encoding="utf-8")
        program = directory/"reference"
        subprocess.run(["/usr/bin/xcrun", "clang", "-std=gnu11", "-O1", "-Wall", "-Wextra",
                        "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "-I", directory, "-I", ROOT/"camera/core", ROOT/"tests/ov7251_reference.c",
                        "-o", program], check=True, timeout=45)
        subprocess.run([program], check=True, timeout=15)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    check(parser.parse_args().source)
