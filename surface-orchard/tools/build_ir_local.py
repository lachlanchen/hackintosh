"""Build and verify the optional attended IR dialogs. No installation or camera request."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from independent_infrared import LOCAL, ROOT, local_tools
from verify_recovery import digest


def main():
    build = ROOT / "build"
    if sys.platform != "darwin" or not os.getuid() or os.getuid() != os.geteuid() or build.is_symlink():
        raise SystemExit("Use an unprivileged account on the qualified Mac with a local build directory")
    build.mkdir(mode=0o700, exist_ok=True)
    compiler = ["xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror"]
    frameworks = ["-framework", "CoreFoundation", "-framework", "CoreGraphics"]
    sources = {"ir-guard": ["camera/tools/ir_guard.c"],
               "ir-still": ["-DORCHARD_IR_PREVIEW", "camera/tools/ir_pattern.c"]}
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        test = Path(tmp) / "consent-test"
        subprocess.run([*compiler, "-O1", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                        "tests/camera_ir_local.c", *frameworks, "-o", test], cwd=ROOT, check=True)
        subprocess.run([test], cwd=ROOT, check=True, timeout=15)
        for attempt in ("a", "b"):
            staged = Path(tmp) / attempt
            staged.mkdir(mode=0o700)
            for name, args in sources.items():
                binary = staged / name
                subprocess.run([*compiler, "-O2", "-Wl,-reproducible", "-DORCHARD_IR_LOCAL", *args,
                                "-framework", "IOKit", *frameworks, "-o", binary], cwd=ROOT, check=True)
                if digest(binary) != LOCAL[name]:
                    raise SystemExit(f"Unexpected {name} build. No new dialog helpers selected.")
        try:
            local_tools()
        except ValueError:
            output = Path(tempfile.mkdtemp(dir=build, prefix="ir-local."))
            for name in sources:
                (staged / name).rename(output / name)
            local_tools()
    print("Consent checks passed. Both local IR builds match. No camera or indicator request.")


if __name__ == "__main__":
    main()
