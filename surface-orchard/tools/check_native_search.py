"""Compare native station search requests on copies. No kext or radio access."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import tempfile

from native_layout import require

ROOT = Path(__file__).resolve().parents[1]
HOST = Path("Contents/MacOS/MarvellW8897MlanHost.cpp")
CONTROLLER = HOST.with_name("MarvellW8897Controller.cpp")
MLAN = Path("nxp-mwifiex/mlan")
INPUTS = {
    HOST: "1aca955ce84a464c68fa7bfcb772c1b0caf528c1d3d1abcfabbc9304e05411f6",
    CONTROLLER: "0b0b71e4988fe31a0c8888e37ec3207e8cf9c4d071c641357dbc64bda9dccf96",
    Path("orchard/NativeScan.hpp"): "22d31269e1433b05e640ebd1c6c1aa2496f99bf9af2ef893cdc5a283637abbbd",
    Path("orchard/NativeFlow.inc"): "3737c84b36325a99cd93dd8e41f9d1d259633c8c040b094ab694699a8e6a8105",
    MLAN / "mlan_scan.c": "3b842c1540c46d0f0a2ddd741719729407b8748337353f88537f6c9fc6458a58",
    MLAN / "mlan_cfp.c": "bf3be5c0003f660bcafb12d383256390f573e95de2ef6ddb51a00306e316d716",
    MLAN / "mlan_misc.c": "fb84cd39b4178dcfe15885d9e8e42e8f8e00bf35f2e0fb4df6aa09523e541a12",
    MLAN / "mlan_11h.c": "954357010d0808d5380e90451b399c5fb271b8db6107800bc15fe94ba19f2217",
    MLAN / "mlan_11d.c": "3ba56a369edcdbc610b849b26d4db3804070df930bdf5ba6b557438a7aa2cfd3",
    MLAN / "mlan_11ac.c": "0aa80e71ed22f474d87cc030ee95b057301c47eef49f2f39bcfa14c28c04c711",
    MLAN / "mlan_11ax.c": "3e2b99bfef698691ad3eedc2527135e384bdff1bf577e33cf13ff07a7dbecf89",
}


def check(source, tmp):
    source = source.resolve(strict=True)
    for name, expected in INPUTS.items():
        original = source/name
        require(not original.is_symlink() and sha256(original.read_bytes()).hexdigest() == expected,
                f"Need binding-7: {name}")
        if name.parent != MLAN:
            (tmp/name).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(original, tmp/name)

    # Keep quoted includes in NativeApple.hpp and NativeStation.inc on
    # the same snapshot as the host, including after the patch is applied.
    for path in (source/"orchard").iterdir():
        require(path.is_file() and not path.is_symlink(), "Unexpected station header")
        if not (tmp/"orchard"/path.name).exists():
            shutil.copyfile(path, tmp/"orchard"/path.name)

    def run(*cmd):
        subprocess.run(cmd, cwd=tmp, stdin=subprocess.DEVNULL, check=True, timeout=120)

    target = ["-target", "x86_64-apple-macos15.4"]
    sanitizers = ["-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                  "-fno-sanitize-recover=all"]
    common = ["/usr/bin/xcrun", "clang", *target, *sanitizers, "-flto", "-std=gnu99",
              "-fgnu89-inline", "-Wno-pointer-sign", "-Wno-address-of-packed-member",
              "-Dfallthrough=__attribute__((fallthrough))", "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897",
              "-DSTA_SUPPORT", "-DUAP_SUPPORT", "-isystem", source/MLAN]
    units = [ROOT/"tests/native_search_io.c", *[source/k for k in INPUTS
                                               if k.parent == MLAN and k.name != "mlan_scan.c"]]
    run(*common, "-c", *units)
    headers = [source/p for p in ("MacKernelSDK/Headers", "wcl/include", "wcl/include/Airport",
               "wcl/AirportItlwm", "wcl/include/Airport/macOS15", MLAN)]
    headers += [tmp/HOST.parent, tmp/"orchard", source/HOST.parent]
    cpp = ["/usr/bin/xcrun", "clang++", *target, "-std=gnu++20", "-nostdinc", "-fno-rtti",
           "-fno-exceptions", "-DKERNEL", "-DKERNEL_PRIVATE", "-Wall", "-Wextra", "-Werror",
           "-Wno-deprecated-anon-enum-enum-conversion", "-Wno-inconsistent-missing-override",
           *[flag for path in headers for flag in ("-isystem", path)]]
    for name in ("original", "search"):
        flags = []
        if name == "search":
            run("/usr/bin/patch", "-s", "-F", "0", "-p1", "-i", ROOT/"trials/native-search.patch")
            flags.append("-DORCHARD_SEARCH")
        run(*cpp, *sanitizers, *flags, "-Wl,-dead_strip", ROOT/"tests/native_search.cpp",
            *[u.stem+".o" for u in units], "-o", name)
        run(tmp/name)
    for unit in (HOST, CONTROLLER):
        run(*cpp, "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-implicit-int-conversion",
            "-mkernel", "-O2", "-c", tmp/unit, "-o", unit.stem+".o")
    print("Compiled the host and controller as unlinked kernel objects. No device access.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_build", type=Path)
    try:
        with tempfile.TemporaryDirectory(prefix="orchard-native-search-") as out:
            check(parser.parse_args().native_build, Path(out))
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"Surface Orchard: {Path(error.cmd[0]).name} exited {error.returncode}")
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(f"Surface Orchard: {error}")
