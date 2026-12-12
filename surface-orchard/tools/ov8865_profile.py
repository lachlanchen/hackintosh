# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate one fixed, standby-only SVGA colour-bar setup. No downloads or device access."""
import argparse
from hashlib import sha256
from pathlib import Path
import subprocess
import tempfile

SOURCE = "c96358b1f97bd3ed28d6ef64746acb745ebba3b198ed36e8b5df575e9edf985c"
TRACE = "c18482c73fef6bd47057f13c1ae7c557a27a985f457cf9e1020ad89f48d337bb"


def record(path):
    raw = path.read_bytes()
    if sha256(raw).hexdigest() != SOURCE:
        raise ValueError("Require unmodified torvalds/linux v6.12 drivers/media/i2c/ov8865.c")
    source = raw.decode()
    def section(start, end):
        i = source.index(start)
        return source[i:source.index(end, i)] + "\n"
    # Compile the reference calculations with an in-memory sensor and a logging
    # bus. No Linux I/O, framework glue or input from an unsigned config file.
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        (tmp / "definitions.h").write_text(section("/* Register definitions */", "struct ov8865_ctrls {"))
        (tmp / "modes.h").write_text(section("/* Static definitions */", "/* Input/Output */"))
        (tmp / "configure.h").write_text(
            section("static int ov8865_write_sequence(", "static int ov8865_update_bits(") +
            section("static int ov8865_charge_pump_configure(", "static int ov8865_vts_configure("))
        exe = tmp / "record"
        subprocess.run(["/usr/bin/clang", "-std=c11", "-Werror", "-I", tmp,
                        Path(__file__).with_name("ov8865_trace.c"), "-o", exe], check=True, timeout=20)
        return subprocess.check_output([exe], timeout=5)


def header(trace):
    if sha256(trace).hexdigest() != TRACE:
        raise ValueError("Unrecognized OV8865 register sequence")
    steps = [tuple(int(v, 16) for v in line.split()) for line in trace.splitlines()]
    if len(steps) != 274 or steps[-1] != (0x5e00, 0xff, 0x80):
        raise ValueError("Static test pattern not enabled")
    for reg, mask, bits in steps:
        if (reg >> 8 not in {3, 0x30, 0x31, 0x35, 0x36, 0x37, 0x38, 0x3f, 0x40,
                            0x45, 0x46, 0x48, 0x50, 0x59, 0x5e} or not mask or bits & ~mask):
            raise ValueError("Unexpected sensor register or mask")
    return ("// Generated from Linux v6.12 ov8865.c (GPL-2.0-or-later). Do not edit.\n" +
            "".join("    {0x%04x,0x%02x,0x%02x},\n" % step for step in steps))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("directory", type=Path)
    args = parser.parse_args()
    text = header(record(args.reference))
    (args.directory / "OV8865Profile.inc").write_text(text, encoding="ascii")
    print("Verified OV8865 SVGA register profile:", TRACE[:16])
