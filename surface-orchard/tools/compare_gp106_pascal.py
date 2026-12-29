"""Compare the saved SB2 window with pinned Pascal readers. No device operation."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import resource
import stat
import subprocess
import tempfile

import check_gp106_vbios as bios

REV = "be3dcf1c6bfbb255380645ac77970b9ecee02262"
# Inclusive line ranges of the pinned data readers only. No kernel or register code.
FILES = {
    "le": ("le.rs", "c324ae07f0b0e0f05361bf2339b59ea59930036e5b0648875b5c3c29fbb4086b",
           ((1, 179), (245, 245))),
    "rom_validate": ("gpu/rom_validate.rs", "21f9ab29873b224fb67f3bbcfa39927f121072ee3bbf732dcd680bd4a7e6432e",
                     ((4, 8), (17, 76), (205, 427))),
    "p100": ("gpu/gp100_vbios_devinit.rs", "9287fce98a4d692fd43a144934571f2dd6746e71922c1459d5286c33f6fb747e",
             ((1, 402),)),
    "pascal": ("gpu/vbios_devinit.rs", "02e41a5755845c00e051decf79baf5f441d36fedb0197e49e92eeedc5751fedf",
               ((119, 174), (318, 811))),
}
# Same extension method as the e4159100 fixture for the local Rust 1.77.
COMPAT = b"""
trait NoneOr<T> { fn is_none_or(self, f: impl FnOnce(T) -> bool) -> bool; }
impl<T> NoneOr<T> for Option<T> {
    fn is_none_or(self, f: impl FnOnce(T) -> bool) -> bool { self.map_or(true, f) }
}
"""


def source(repo):
    parts = [b"#![forbid(unsafe_code)]"]
    for module, (name, pin, spans) in FILES.items():
        raw = subprocess.check_output(
            ["/usr/bin/git", "--no-replace-objects", "-C", repo, "cat-file", "blob",
             REV + ":src/nvidia/src/" + name], timeout=20,
            env=dict(os.environ, GIT_NO_LAZY_FETCH="1", GIT_TERMINAL_PROMPT="0", GIT_ALLOW_PROTOCOL=""))
        if hashlib.sha256(raw).hexdigest() != pin:
            raise ValueError("Unexpected reference reader")
        lines = raw.splitlines(keepends=True)
        parts.append(f"#[allow(dead_code)] mod {module} {{".encode())
        if module == "pascal":
            parts.append(COMPAT)
        parts.extend(b"".join(lines[first-1:last]) for first, last in spans)
        parts.append(b"}")
    parts.append(Path(__file__).with_name("gp106_pascal_review.rs").read_bytes())
    return b"\n".join(parts)


def build(repo, work):
    target = work/"nvdriver-counts"
    subprocess.run(["rustc", "--edition=2021", "-Dwarnings", "-Copt-level=1", "-Coverflow-checks=yes",
                    "-", "-o", target], input=source(repo), timeout=160, check=True)
    return (bios.window_reader(work), "--counts"), (target,)


def read_counts(command, data):
    r = subprocess.run(command, input=data, capture_output=True, timeout=20)
    if r.returncode != 77 or r.stderr or not 0 < len(r.stdout) < 128:
        raise ValueError("No complete host comparison")
    values = json.loads(r.stdout)
    if (not isinstance(values, list) or len(values) != 12 or
            any(type(n) is not int or not 0 <= n <= 65536 for n in values)):
        raise ValueError("Unexpected host result")
    return values


def read_private(path):
    initial = path.lstat()
    owner = os.getuid()
    if (not owner or owner != os.geteuid() or initial.st_uid != owner or
            not stat.S_ISREG(initial.st_mode) or initial.st_mode & 0o077 or
            initial.st_nlink != 1 or initial.st_size != bios.BOARD_BYTES):
        raise ValueError("Use a private, single-link 576 KiB capture")
    data = bios.read_saved(path)
    if len(data) != bios.BOARD_BYTES or not bios._unchanged(initial, path.lstat()):
        raise ValueError("Capture changed")
    return initial, data


def compare(readers, path):
    initial, data = read_private(path)
    a, b = (read_counts(command, data) for command in readers)
    if not bios._unchanged(initial, path.lstat()) or a != b:
        raise ValueError("Changed capture or different readings")
    return a


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--nvdriver", type=Path, required=True, help="Local Git repo with the pinned v0.5.0 blobs")
    parser.add_argument("image", type=Path)
    args = parser.parse_args()
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    try:
        with tempfile.TemporaryDirectory() as tmp:
            counts = compare(build(args.nvdriver, Path(tmp)), args.image)
    except (OSError, ValueError, subprocess.SubprocessError):
        print("Comparison incomplete. No controller request.")
        return 77
    print("Independent parsers, same local source. Both report:")
    for label, offset in (("DEVINIT", 0), ("PRE_OS", 4)):
        blocks, pad, words, span = counts[offset:offset+4]
        print(f"  {label}: {blocks} instruction blocks ({pad} padding bytes), {words} initial data words, "
              f"{span} staged data bytes.")
    print(f"Staged vs direct: {counts[8]} additional table bytes ({counts[9]} nonzero), "
          f"{counts[10]} different script bytes, {counts[11]} trailing zeros.")
    print("This is not a second source, a safe transfer policy or a GPU execution result.")
    return 77


if __name__ == "__main__":
    raise SystemExit(main())
