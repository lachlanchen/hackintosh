"""Evaluate Orchard Enhanced on synthetic RAW10 charts from local SKY references."""
import argparse
from math import sqrt
from pathlib import Path
import struct
import subprocess
import tempfile

from camera_calibration import profiles


def gains(rear):
    # Only the qualified SVGA rear grid. Average all four planes so the
    # simulation never assumes a mapping from profile channels to Bayer sites.
    if rear.shading != (5, 51, 39):
        raise ValueError("Unexpected rear lens shading dimensions")
    count, width, height = rear.shading
    sites = width * height
    row = struct.Struct(f"<8x{sites * 4}H")
    if len(rear.grids) != row.size * count:
        raise ValueError("Truncated lens tables")
    for grid in row.iter_unpack(rear.grids):
        for i in range(sites):
            values = grid[i::sites]
            if not all(3072 <= v <= 16384 for v in values) or (
                    i == sites // 2 and values != (4096,) * 4):
                raise ValueError("Unexpected gain scale")
            yield sum(values) / 16384


def simulate(tmp, name, samples, rows, cols):
    root = Path(__file__).resolve().parents[1]
    exe = tmp / name
    subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-O3", "-Wall", "-Wextra", "-Werror",
                    "-Icamera/core", f"tests/camera_{name}.c", "camera/core/oc_isp.c",
                    "camera/core/oc_enhance.c", "-o", exe], cwd=root, timeout=60, check=True)
    output = subprocess.check_output([exe, "--reference"], input=" ".join(map(str, samples)),
                                     text=True, timeout=20)
    data = [list(map(float, row.split())) for row in output.splitlines()]
    if len(data) != rows or any(len(row) != cols or not all(0 <= x <= 255 for x in row) for row in data):
        raise ValueError("Invalid synthetic chart result")
    return data


def check(volume):
    modules = profiles(volume)
    colors = [ratio for name in ("Front", "Rear") for pair in modules[name].lights for ratio in pair]
    grid = list(gains(modules["Rear"]))
    with tempfile.TemporaryDirectory() as tmp:
        errors = simulate(Path(tmp), "balance", colors, 12, 2)
        gaps = simulate(Path(tmp), "lens", grid, 5, 1)
    print("Synthetic RAW10 only; 8-bit output levels, not live sensor measurements.")
    for sensor, values in (("Front", errors[:6]), ("Rear", errors[6:])):
        neutral, mixed = [sqrt(sum(v * v for v in column) / 6) for column in zip(*values)]
        print(f"{sensor}: neutral RMSE {neutral:.2f}, competing color RMSE {mixed:.2f}")
    print("Rear center-corner differences:", ", ".join(f"{v:.2f}" for v, in gaps))
    if max(map(max, errors)) >= 3 or not all(0 < v < 48 for v, in gaps):
        raise ValueError("Lighting regression; check the synthetic scenes before release")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("windows", type=Path, help="already mounted Windows volume")
    check(parser.parse_args().windows)
