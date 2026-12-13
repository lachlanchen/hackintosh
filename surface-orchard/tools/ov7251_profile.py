"""Check SB2 IR timing and passive readbacks against Linux v6.12 data. No device I/O."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import struct
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SOURCE = "7f18ae6eb76ab40c92877c3ea7ca8a6251adcadb88ff04376c6651e144c51e6b"
VGA = "b37816891af5bdcda341855ad72ded6312b0c04018dc4689dcd6e022e36a2310"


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


def standby(raw):
    if len(raw) != 105*3 or sha256(raw).hexdigest() != VGA:
        raise ValueError("Unexpected OV7251 30 fps data")
    entries = list(struct.iter_unpack(">HB", raw))
    if len({k for k, _ in entries}) != len(entries) or any(
            not 0x3012 <= k <= 0x5001 or k >> 8 in (0x3b, 0x3d) for k, _ in entries):
        raise ValueError("Unexpected standby register")
    return ("// SPDX-License-Identifier: GPL-2.0-only\n"
            "// Local Linux v6.12 ov7251_setting_vga_30fps subset. No pad or strobe control.\n" +
            "".join(f"{{0x{k:04x},0x{v:02x}}},\n" for k, v in entries))


def check(source, pattern_build=None):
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
        if pattern_build is not None:
            folder = pattern_build.absolute()
            if (folder.resolve(strict=True) != folder or not folder.is_dir() or
                    ROOT/"build" not in folder.parents):
                raise ValueError("Use a private ordinary subdirectory of build")
            raw = subprocess.check_output([program, "--standby-data"], timeout=15)
            data = standby(raw)
            with (folder/"OV7251Standby.inc").open("x", encoding="ascii") as f:
                f.write(data)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--pattern-build", type=Path, help="Emit private standby data for the pattern fixture")
    args = parser.parse_args()
    check(args.source, args.pattern_build)
