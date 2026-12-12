"""Build the fixed Pascal training upload image on the host, without a GPU or PCI access."""
import argparse
import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"gpu"))
from cuda_pascal import training_image
from pascal_step_image import extract, step_results

REV = "9fdf5c4062007929d9f4e6cbad9c9771fe61b880"
URL = f"https://raw.githubusercontent.com/NVIDIA/open-gpu-doc/{REV}/classes/compute/clc1c0qmd.h"
HEADER_HASH = "e271812ed966abe84056512d32973633ceaa876e6acdfa7bb8080c4b058073e7"


def reference_header():
    rows = [", ".join(f"0x{word:08x}" for word in struct.unpack("<32I", data))
            for data in step_results()]
    return ("#pragma once\n#include <stdint.h>\nnamespace orchard::step {\n"
            "constexpr uint32_t expected[][32] = {\n    {" + "},\n    {".join(rows) + "}\n};\n}\n")


def build(supplied):
    out = ROOT/"build/pascal-launch"
    out.mkdir(parents=True,exist_ok=True)
    cached = out/"clc1c0qmd.h"
    if supplied is not None or cached.exists():
        header = (supplied or cached).read_bytes()
    else:
        header = subprocess.check_output(["curl","--proto","=https","-fsSL","--max-time","25",
                                          "--retry","1",URL],timeout=65)
    if hashlib.sha256(header).hexdigest() != HEADER_HASH:
        raise ValueError("Vendor QMD header checksum mismatch")
    data,_ = training_image(ROOT/"gpu/step.sm61.cubin")
    step = extract(data)
    notes = step.driver
    print(f"CUDA metadata API field {notes.api}, exit +{notes.exit_offset},"
          f" {', '.join(notes.workarounds)}, {len(notes.relocation_actions)} relocation-info bytes."
          " Native driver actions not applied.")
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        work = Path(tmp)
        (work/cached.name).write_bytes(header)
        (work/"OrchardStepImage.hpp").write_text(step.header(),encoding="ascii")
        (work/"OrchardExpectedWeights.hpp").write_text(reference_header(), encoding="ascii")
        executable, fixture = work/"launch-test",work/"fenced-training-v2.bin"
        subprocess.run(["/usr/bin/clang++","-std=c++17","-Wall","-Wextra","-Werror","-I",work,
                        ROOT/"tests/gp106_step_launch.cpp","-o",executable],check=True)
        subprocess.run([executable,fixture],check=True,timeout=10)
        for name in (cached.name,"OrchardStepImage.hpp","OrchardExpectedWeights.hpp",fixture.name):
            content = (work/name).read_bytes()
            target = out/name
            if target.exists():
                if target.read_bytes() != content:
                    raise ValueError(f"Existing {target.name} differs; refusing to overwrite")
            else:
                with target.open("xb") as f:
                    f.write(content)
        print(f"PASS: {len(step.text)} code bytes, {len(step.constants)} CB0 bytes,"
              f" 24 descriptors, pushbuffers, FIFO entries and release targets; {fixture.stat().st_size} bytes."
              " Host fixture only; no hardware submission.")


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--header",type=Path,help="Use a local copy of the pinned NVIDIA header")
    build(p.parse_args().header)
