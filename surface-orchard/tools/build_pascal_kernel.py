"""Assemble and disassemble the GTX-only training module locally; never dispatch GPU work."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "gpu"))
from cuda_pascal import CUBIN_HASH, PTX, training_image
from pascal_step_image import extract


def build(blink=None, guest=None):
    output = ROOT / "build/pascal-sm61"
    output.mkdir(parents=True, exist_ok=True)
    if (blink is None) != (guest is None):
        raise ValueError("Supply both --blink and --guest-root, or neither for native tools")
    if guest is not None:
        guest = guest.resolve(strict=True)
        if (ROOT / "build" not in guest.parents or guest.stat().st_dev != output.stat().st_dev):
            raise ValueError("Use a private compiler root on the local build filesystem")
        prefix = [str(blink.resolve(strict=True)), "-C", str(guest)]
    else:
        prefix = []
    with tempfile.TemporaryDirectory(dir=guest or output) as directory:
        work = Path(directory)
        def run(tool, *args):
            if guest is not None:
                command = prefix + ["/" + tool, *args]
            else:
                program = shutil.which(tool)
                if not program:
                    raise ValueError(f"Missing {tool}")
                command = [program, *args]
            return subprocess.run(command, cwd=work, check=True, capture_output=True,
                                  text=True, timeout=90).stdout
        def toolpath(name):
            return "/" + work.name + "/" + name if guest is not None else name
        if "V12.4.131" not in run("ptxas", "--version"):
            raise ValueError("Expected NVIDIA ptxas V12.4.131")
        if "V12.4.127" not in run("nvdisasm", "--version"):
            raise ValueError("Expected NVIDIA nvdisasm V12.4.127")
        ptx, cubin = "step.ptx", "step.cubin"
        (work / ptx).write_bytes(PTX)
        run("ptxas", "-arch=sm_61", "-O3", "-o", toolpath(cubin), toolpath(ptx))
        data, _ = training_image(work / cubin)
        notes = extract(data).driver
        metadata = run("nvdisasm", "-ndf", toolpath(cubin))
        if (metadata.count("EIATTR_MIN_STACK_SIZE") != 2 or
                any(metadata.count("EIATTR_"+name+"_WAR") != 1 for name in notes.workarounds) or
                "SHT_CUDA_RELOCINFO" not in metadata or "EIATTR_EXIT_INSTR_OFFSETS" not in metadata):
            raise ValueError("Driver metadata does not match the disassembler")
        sass = run("nvdisasm", "-ndf", "-c", toolpath(cubin))
        if not all(term in sass for term in ("EF_CUDA_SM61", ".text.step", "LDG.E", "FFMA",
                                              "0.25", "STG.E", "EXIT")):
            raise ValueError("Unexpected disassembly of the pinned module")
        for name, contents in ((cubin, data), ("step.sass", sass.encode())):
            dest = output / name
            if dest.exists():
                if dest.read_bytes() != contents:
                    raise FileExistsError(f"{dest} differs; no overwrite")
            else:
                with dest.open("xb") as f:
                    f.write(contents)
    print(f"{output / 'step.cubin'}: {len(data)} bytes, sha256 {CUBIN_HASH}")
    print("Verified sm_61 assembly and disassembly only. No NVIDIA execution.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--blink", type=Path)
    parser.add_argument("--guest-root", type=Path)
    args = parser.parse_args()
    try:
        build(args.blink, args.guest_root)
    except subprocess.CalledProcessError as e:
        sys.exit(f"{e.cmd[0]} exited {e.returncode}: {e.stderr.strip()}")
