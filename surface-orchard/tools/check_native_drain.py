"""Compile and compare native Wi-Fi shutdown on copies. Never link or load a kext."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import tempfile

from native_layout import Image, KERNEL, require

ROOT = Path(__file__).resolve().parents[1]
HOST = Path("Contents/MacOS/MarvellW8897MlanHost.cpp")
HOST_PIN = "8269690dc90eca2fe4e73a568488622e45698403253c3dd3aedeba29aff5bc37"


def compare(source):
    source = source.resolve(strict=True)
    host = source / HOST
    require(sha256(host.read_bytes()).hexdigest() == HOST_PIN, "Need the unchanged binding-4 native build")
    with tempfile.TemporaryDirectory(prefix="orchard-native-drain-") as work:
        tmp = Path(work)
        (tmp / HOST).parent.mkdir(parents=True)
        candidate = tmp / HOST
        shutil.copyfile(host, candidate)
        # Exact versioned SDK paths come from the existing offline Station build.
        headers = [source / path for path in ("MacKernelSDK/Headers", "wcl/include", "wcl/include/Airport",
                   "wcl/AirportItlwm", "wcl/include/Airport/macOS15", "nxp-mwifiex/mlan", "orchard")]
        cpp = ["/usr/bin/xcrun", "clang++", "-target", "x86_64-apple-macos15.4", "-std=gnu++20",
               "-nostdinc", "-fno-rtti", "-fno-exceptions", "-DKERNEL", "-DKERNEL_PRIVATE",
               "-Wall", "-Wextra", "-Werror", "-Wno-inconsistent-missing-override",
               "-Wno-deprecated-anon-enum-enum-conversion",
               *[flag for path in headers for flag in ("-isystem", str(path))],
               "-isystem", str(candidate.parent), "-isystem", str(host.parent)]

        def run(*args):
            subprocess.run(args, cwd=tmp, check=True, stdin=subprocess.DEVNULL, timeout=60)

        fixture = ROOT / "tests/native_drain.cpp"
        sanitizer = ["-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                     "-fno-sanitize-recover=all", "-Wl,-dead_strip", fixture]
        run(*cpp, *sanitizer, "-DORCHARD_PRE_DRAIN", "-o", "reference")
        run(tmp / "reference")
        run("/usr/bin/patch", "-s", "-F", "0", "-p1", "-i", ROOT / "trials/native-drain.patch")
        run(*cpp, *sanitizer, "-o", "candidate")
        run(tmp / "candidate")
        # Compile the real translation unit as a kernel object, not the fixture.
        objects = ("reference.o", "candidate.o")
        # The pinned vendor layout uses nonfinal flexible arrays and two
        # implicit narrowings. Keep all other warnings fatal in both objects.
        kernel_flags = ["-Wno-gnu-variable-sized-type-not-at-end", "-Wno-implicit-int-conversion"]
        for src, obj in zip((host, candidate), objects):
            run(*cpp, *kernel_flags, "-mkernel", "-O2", "-c", src, "-o", obj)

        def imports(obj):
            return set(subprocess.check_output(["/usr/bin/xcrun", "nm", "-ju", tmp / obj],
                                               text=True, timeout=20).splitlines())

        before, after = (imports(obj) for obj in objects)
        added = after - before
        require(added == {"_thread_call_allocate_with_options", "_IOLockSleep_darwin14",
                          "_IOLockWakeup_darwin14", "_mach_absolute_time"},
                "Unexpected new imports: " + ", ".join(sorted(added)))
        require(before - after == {"_thread_call_allocate"}, "Unexpected dropped imports")
        kernel = Image(KERNEL, 12, providers={"com.apple.kernel"})
        require(added <= kernel.symbols.keys(), "A new kernel symbol is absent on 24G720")
        print("24G720: four new object imports are present in the pinned boot collection.")
        print("Offline regression and kernel object only; no kext was linked, installed or loaded.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_build", type=Path, help="unchanged native binding-4 build directory")
    try:
        compare(parser.parse_args().native_build)
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        raise SystemExit("Surface Orchard: " + str(exc))
