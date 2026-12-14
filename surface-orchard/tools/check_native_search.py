"""Compare native station search or join requests on copies. No kext or radio access."""
import argparse
from hashlib import sha256
from pathlib import Path
import shutil
import subprocess
import tempfile

from native_layout import Image, KERNEL, check_scan_requests, require

ROOT = Path(__file__).resolve().parents[1]
HOST = Path("Contents/MacOS/MarvellW8897MlanHost.cpp")
CONTROLLER = HOST.with_name("MarvellW8897Controller.cpp")
MLAN = Path("nxp-mwifiex/mlan")
INPUTS = {
    HOST.with_suffix(".hpp"): "a823c6ff600c2b593c4b05c6b8592aa825106416df930031c1ede1dbf9ba783d",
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
LOOKUP = {
    MLAN / "mlan_sta_ioctl.c": "868afc00cd50667c7fa1260a0bc1bc230d6584fd0dd1137c2c61637c91c32697",
    MLAN / "mlan_join.c": "26ce99a3b263d823c095d40d3e53647d92dcfec85bccd6cd638f1ee83666859d",
}


def check(source, tmp, *, confirm=False, targets=False):
    source = source.resolve(strict=True)
    inputs = {**INPUTS, **LOOKUP} if confirm else INPUTS
    if targets:
        require(not confirm, "Test target filtering separately from confirmation")
        check_scan_requests(Image(KERNEL, 12))
        inputs = {**inputs,
                  Path("orchard/NativeState.inc"): "4f89fb19deb81e83df29d7cdddacb5f2914c1c239f848d9c76dc58dae568409c",
                  Path("wcl/AirportItlwm/WCL/WCL.hpp"): "502a16e0e9247c226bc23c46dd62cfe884808ab8aa9d2b64e92c7f8f1de5e718"}
    for name, expected in inputs.items():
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
    fixture = "confirm" if confirm else "search"
    experiment = "targets" if targets else fixture
    if confirm:
        common.append("-DDEBUG_LEVEL1")
    units = [ROOT/f"tests/native_{fixture}_io.c", *[source/k for k in inputs
                                                      if k.parent == MLAN and k.name != "mlan_scan.c"]]
    run(*common, "-c", *units)
    headers = [source/p for p in ("MacKernelSDK/Headers", "wcl/include", "wcl/include/Airport",
               "wcl/AirportItlwm", "wcl/include/Airport/macOS15", MLAN)]
    headers += [tmp/HOST.parent, tmp/"orchard", source/HOST.parent]
    cpp = ["/usr/bin/xcrun", "clang++", *target, "-std=gnu++20", "-nostdinc", "-fno-rtti",
           "-fno-exceptions", "-DKERNEL", "-DKERNEL_PRIVATE", "-Wall", "-Wextra", "-Werror",
           "-Wno-deprecated-anon-enum-enum-conversion", "-Wno-inconsistent-missing-override",
           *[flag for path in headers for flag in ("-isystem", path)]]
    for name in ("original", experiment):
        flags = []
        if name == experiment:
            if confirm:
                (tmp/MLAN).mkdir(parents=True, exist_ok=True)
                shutil.copyfile(source/MLAN/"mlan_sta_ioctl.c", tmp/MLAN/"mlan_sta_ioctl.c")
                run("/usr/bin/patch", "-s", "-F", "0", "-p1", "-i", ROOT/"trials/native-start.patch")
                run(*common, "-I", tmp/MLAN, "-c", ROOT/"tests/native_start_io.c", "-o", "mlan_sta_ioctl.o")
                flags.append("-DORCHARD_START")
            if targets:
                shutil.copyfile(ROOT/"trials/NativeTargets.hpp", tmp/"orchard/NativeTargets.hpp")
            run("/usr/bin/patch", "-s", "-F", "0", "-p1", "-i", ROOT/f"trials/native-{name}.patch")
            flags.append("-DORCHARD_" + name.upper())
        run(*cpp, *sanitizers, *flags, "-Wl,-dead_strip", ROOT/f"tests/native_{experiment}.cpp",
            *[u.stem+".o" for u in units], "-o", name)
        run(tmp/name)
    for unit in (HOST, CONTROLLER):
        run(*cpp, "-Wno-gnu-variable-sized-type-not-at-end", "-Wno-implicit-int-conversion",
            "-mkernel", "-O2", "-c", tmp/unit, "-o", unit.stem+".o")
    print("Compiled the host and controller as unlinked kernel objects. No device access.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_build", type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--confirm", action="store_true", help="Test association lookup instead of discovery")
    mode.add_argument("--targets", action="store_true", help="Test additional WCL name filters without transmitting them")
    args = parser.parse_args()
    try:
        with tempfile.TemporaryDirectory(prefix="orchard-native-search-") as out:
            check(args.native_build, Path(out), confirm=args.confirm, targets=args.targets)
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"Surface Orchard: {Path(error.cmd[0]).name} exited {error.returncode}")
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(f"Surface Orchard: {error}")
