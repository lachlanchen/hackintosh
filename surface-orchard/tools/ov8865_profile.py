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


def framing(steps):
    """Nominal sample-pitch coverage, not the sensor's auto-selected crop origin."""
    values, known = {}, {}
    for address, mask, bits in steps:
        values[address] = (values.get(address, 0) & ~mask) | bits
        known[address] = known.get(address, 0) | mask

    def field(address, mask=0xff):
        if known.get(address, 0) & mask != mask:
            raise ValueError("Incomplete OV8865 framing registers")
        return values[address] & mask

    if (field(0x3841, 0x3f) != 0x3f or field(0x3846) != 0x88 or
            not field(0x5002, 0x04)):
        raise ValueError("OV8865 auto-size, margins or Variopixel changed")
    width = (field(0x3808) << 8) | field(0x3809)
    height = (field(0x380a) << 8) | field(0x380b)
    # One Bayer pair takes an odd step and an even step before subsampling.
    x_pair = (field(0x3814) + field(0x3815)) * (1 + (field(0x5901, 12) >> 2))
    y_pair = (field(0x382a) + field(0x382b)) * (1 + field(0x5901, 3))
    if (width, height, x_pair, y_pair) != (800, 600, 8, 8):
        raise ValueError("OV8865 output size or Bayer-pair pitch changed")
    return width * x_pair // 2, height * y_pair // 2


def verified_steps(trace):
    if sha256(trace).hexdigest() != TRACE:
        raise ValueError("Unrecognized OV8865 register sequence")
    steps = [tuple(int(v, 16) for v in line.split()) for line in trace.splitlines()]
    if len(steps) != 274 or steps[-1] != (0x5e00, 0xff, 0x80):
        raise ValueError("Static test pattern not enabled")
    for reg, mask, bits in steps:
        if (reg >> 8 not in {3, 0x30, 0x31, 0x35, 0x36, 0x37, 0x38, 0x3f, 0x40,
                            0x45, 0x46, 0x48, 0x50, 0x59, 0x5e} or not mask or bits & ~mask):
            raise ValueError("Unexpected sensor register or mask")
    return steps


def header(trace):
    steps = verified_steps(trace)
    framing(steps)
    return ("// Generated from Linux v6.12 ov8865.c (GPL-2.0-or-later). Do not edit.\n" +
            "".join("    {0x%04x,0x%02x,0x%02x},\n" % step for step in steps))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("directory", type=Path, nargs="?")
    parser.add_argument("--check", action="store_true", help="report framing without writing a profile")
    args = parser.parse_args()
    if args.check == bool(args.directory):
        parser.error("provide an output directory or --check")
    trace = record(args.reference)
    if args.check:
        x, y = framing(verified_steps(trace))
        print(f"OV8865: 800x600; nominal pitch span {x}x{y} on 3264x2448 active "
              f"({100*x/3264:.2f}% x {100*y/2448:.2f}%). Optical edges unmeasured.")
        raise SystemExit(0)
    (args.directory / "OV8865Profile.inc").write_text(header(trace), encoding="ascii")
    print("Verified OV8865 SVGA register profile:", TRACE[:16])
