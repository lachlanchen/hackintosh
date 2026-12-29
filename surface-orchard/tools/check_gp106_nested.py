#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the nested GP106M driver without a controller or a real-image pin."""
import argparse
from pathlib import Path
import resource
import subprocess
import tempfile

import check_gp106_vbios as bios
from compare_gp106_pascal import read_private


def build(work, sanitizer, nvgpu, port_headers=None, *, poll=False,
          decode=False, post=False, load=False, routes=False):
    flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize="+sanitizer, "-fno-sanitize-recover=all"]
    cxx = ["/usr/bin/clang++", "-std=c++17", *flags, "-include", "gpu/gp106/NestedProfile.hpp"]
    reference = bios.nvgpu_reference(nvgpu, work, flags) if nvgpu else []
    if nvgpu:
        reference.extend(bios.power_reference(nvgpu, work, flags))
    test = work/"fixture"
    port = (["-DORCHARD_PMU_PORT", "-DORCHARD_NESTED_PORT", "-I", port_headers,
             "-Ibuild/pascal-launch"] if port_headers else [])
    if poll:
        if not port_headers:
            raise ValueError("The nested poller requires the host PCI fixture")
        port.extend(["-DORCHARD_PMU_POLL", "-DORCHARD_NESTED_POLL"])
    if decode:
        if not poll:
            raise ValueError("The nested decode pass needs the message-disabled poller")
        port.extend(["-DORCHARD_PMU_DECODE", "-DORCHARD_NESTED_DECODE"])
    survey_sources = []
    if post:
        if not decode:
            raise ValueError("The post survey needs the nested decode owner")
        port.extend(["-DORCHARD_NESTED_POST", "-DORCHARD_PMU_POST", "-DORCHARD_CAPACITY_ONLY",
                     "-DORCHARD_INVENTORY_ONLY", "-DORCHARD_ENGINE_PATHS"])
        survey_sources = ["gpu/gp106/FrameProbe.cpp", "gpu/gp106/FrameArena.cpp"]
    if load:
        if not post:
            raise ValueError("Load receipts require the fenced post inventory")
        port.append("-DORCHARD_NESTED_LOAD")
    if routes:
        if not load:
            raise ValueError("The read-only queue survey needs the stopped load receipt")
        port.extend(["-DORCHARD_NESTED_ROUTES", "-DORCHARD_PMU_ROUTES", "-DORCHARD_ROUTE_PROBE"])
        survey_sources.append("gpu/gp106/EngineRoute.cpp")
    subprocess.run([*cxx, *reference, *port, "-DORCHARD_PMU_SEQUENCE", "tests/gp106_vbios.cpp",
                    "gpu/gp106/Vbios.cpp", "gpu/gp106/Devinit.cpp", "gpu/gp106/PmuSequence.cpp",
                    *survey_sources, "-Wl,-dead_strip", "-o", test],
                   check=True, timeout=600, cwd=bios.ROOT)
    # Post replays the entire transfer for each fault. This timeout
    # affects only the instrumented host process, never a device deadline.
    subprocess.run([test, "--nested"], check=True, timeout=600 if post else 300)
    # The real input must not reach a test pin, reference code or a recorder.
    reader = work/"survey"
    subprocess.run([*cxx, "tools/gp106_nested.cpp", "gpu/gp106/Vbios.cpp",
                    "gpu/gp106/BankCatalog.cpp", "-o", reader],
                   check=True, timeout=600, cwd=bios.ROOT)
    return reader


def check(reader, data, *, matched):
    result = subprocess.run([reader], input=data, capture_output=True, timeout=30)
    # Even a complete survey must refuse to supply a programming layout.
    expected = b"[63,324,365,4982,60,40]\n" if matched else b""
    if result.returncode != 77 or result.stderr or result.stdout != expected:
        raise ValueError("Unexpected survey result")


def survey(reader, path):
    initial, data = read_private(path)
    check(reader, data, matched=True)
    for invalid in (data[:-1], data+b"\x00", data[:0x40000]*2+data[:0x10000],
                    data[:-1]+bytes([data[-1]^1]), bytes([data[0]^1])+data[1:]):
        check(reader, invalid, matched=False)
    if not bios._unchanged(initial, path.lstat()):
        raise ValueError("Capture changed")
    print("Saved window: 63 code blocks; data, table and script: 324, 365 and 4982 words; "
          "60 and 40 bytes untouched. Five invalid windows refused. No trusted image.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sanitizer", choices=("address,undefined", "thread"))
    parser.add_argument("--port-headers", type=Path, help="Use the host-only PCI fixture headers")
    parser.add_argument("--poll", action="store_true", help="Run through the message-disabled PCI owner")
    parser.add_argument("--decode", action="store_true", help="Exercise four PCI command changes on the fixture")
    parser.add_argument("--post", action="store_true", help="Read back engine inventory and capacity on the fixture")
    parser.add_argument("--load", action="store_true", help="Check one-word loading and readback")
    parser.add_argument("--routes", action="store_true", help="Check the optional idle queue lease")
    parser.add_argument("--nvgpu", type=Path, help="Pinned drivers/gpu/nvgpu source (generated data only)")
    parser.add_argument("--image", type=Path, help="Optional private 576 KiB capture for a counts-only survey")
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    with tempfile.TemporaryDirectory() as tmp:
        reader = build(Path(tmp), args.sanitizer, args.nvgpu, args.port_headers,
                       poll=args.poll, decode=args.decode, post=args.post, load=args.load, routes=args.routes)
        check(reader, bytes(bios.BOARD_BYTES), matched=False)
        if args.image:
            try:
                survey(reader, args.image)
            except (ValueError, OSError, subprocess.SubprocessError):
                print("Saved capture not verified. No controller request.")
                return 77
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
