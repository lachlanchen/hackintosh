"""Compile the isolated Marvell peer receive experiment. Never build or install a kext."""
import argparse
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from native_layout import Image, KERNEL, require, signature

ROOT = Path(__file__).resolve().parents[1]
MLAN = Path("nxp-mwifiex/mlan")
WIFI = Path("Contents/MacOS")
HEADERS = Path("driver/AirportItlwm/include/Airport/macOS15")
INPUTS = {
    MLAN / "mlan_txrx.c": "c9ced8299b149ce1aabbeef27bb7db55925f4dd5a8c03a04b961aac06db6ce55",
    MLAN / "mlan_cmdevt.c": "3026770d587bb748504add15841c3bd83c48a1094a87f408826f2f0a5bd85cb7",
    WIFI / "MarvellW8897MlanHost.cpp": "4919e02bcbe1e56b9d93edbf5635048d633c4e38aa79e79a5a94b92c6ab17f31",
}
PEER = {
    "IO80211AWDLProtocol.h": "ba02a5a2fd4b0aa37030be93a350d675e5f8468292c8f6aa5c9941b4588de823",
    "IO80211VirtualInterface.h": "791f4cbf9e5027d00673b15f3bcf3f8792e68c6fc495b2c37f9417703ea5e96e",
}
UNITS = ("shim init txrx cmdevt misc cfp wmm pcie 11n_aggr 11n_rxreorder 11n 11ac 11ax 11d 11h "
         "meas scan sta_ioctl sta_rx sta_tx sta_event sta_cmd sta_cmdresp join uap_ioctl uap_cmdevent uap_txrx").split()


def verify_peer(kernel, ast):
    require(ast.get("kind") == "CXXRecordDecl" and ast.get("completeDefinition") and
            ast.get("name") == "IO80211AWDLProtocol", "Missing typed peer declaration")
    methods = [decl for decl in ast["inner"] if decl.get("pure")]
    base = kernel.table("IO80211AWDLProtocol", 563)[1]
    concrete = kernel.table("AppleBCMWLANProximityInterface", 566)[1]
    abstract = [i for i, v in enumerate(base) if "___cxa_pure_virtual" in kernel.family_names(v)]
    require(len(methods) == 63 and abstract == [415, *range(500, 563)], "Different peer protocol")
    for i in abstract:
        expected = "13setMacAddressER10ether_addr"
        if i != 415:
            decl = methods[i - 500]
            require(decl["kind"] == "CXXMethodDecl" and decl.get("virtual") and
                    decl["type"]["qualType"].startswith("IOReturn ("), "Unexpected peer method")
            expected = signature(decl["mangledName"])
        names = {signature(s) for s in kernel.family_names(concrete[i])}
        require(expected and expected in names, f"Unverified peer argument types at slot {i}")


def copy_checked(src, dest, digest):
    require(not src.is_symlink() and src.is_file(), f"Missing {src.name}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dest)
    require(sha256(dest.read_bytes()).hexdigest() == digest, f"Unexpected input: {src.name}")


def check(source, reference, tmp):
    for path, digest in INPUTS.items():
        copy_checked(source / path, tmp / path, digest)
    for name, digest in PEER.items():
        copy_checked(reference / HEADERS / name, tmp / name, digest)
    subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-rx.patch"],
                   cwd=tmp, check=True, stdin=subprocess.DEVNULL, timeout=10)

    def clang(args, cxx=False):
        return subprocess.check_output(["/usr/bin/xcrun", "clang++" if cxx else "clang", *args],
                                       cwd=tmp, timeout=120)

    paths = [source / "MacKernelSDK/Headers", source / "wcl/include", source / "wcl/include/Airport",
             source / "wcl/AirportItlwm", source / "wcl/include/Airport/macOS15"]
    cpp = ["-target", "x86_64-apple-macos15.4", "-mkernel", "-std=gnu++20", "-nostdinc",
           "-fno-exceptions", "-fno-rtti", "-DKERNEL", "-DKERNEL_PRIVATE", "-fsyntax-only",
           "-Wno-deprecated-anon-enum-enum-conversion", "-Wno-inconsistent-missing-override",
           *[flag for path in paths for flag in ("-isystem", path)],
           "-I", source / MLAN, "-I", source / WIFI, "-I", source / "orchard", "-I", ROOT / "radio/peer"]
    ast = clang([*cpp, "-include", "NativeApple.hpp", "-include", tmp / "IO80211AWDLProtocol.h",
                 "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=IO80211AWDLProtocol",
                 "-x", "c++", "/dev/null"], cxx=True)
    verify_peer(Image(KERNEL, 12), json.loads(ast))
    print("Matched 63 peer declarations and the additional address slot on 24G720.", flush=True)

    core = ["-std=gnu99", "-fgnu89-inline", "-Wno-pointer-sign", "-Wno-address-of-packed-member",
            "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897", "-DSTA_SUPPORT", "-DUAP_SUPPORT",
            "-Dfallthrough=__attribute__((fallthrough))", "-I", source / MLAN, "-I", ROOT / "radio/peer"]

    def diagnostics(base, flags):
        warnings = Counter()
        units = [(base if name in ("txrx", "cmdevt") else source) / MLAN / f"mlan_{name}.c" for name in UNITS]
        for compiler, args in (
            ("clang", [*core, "-target", "x86_64-apple-macos15.4", "-mkernel", "-DKERNEL",
                       "-DDEBUG_LEVEL1", "-fsyntax-only", *units]),
            ("clang++", [*cpp, base / WIFI / "MarvellW8897MlanHost.cpp"]),
        ):
            result = subprocess.run(["/usr/bin/xcrun", compiler, "-fno-caret-diagnostics", *flags, *args],
                                    cwd=tmp, timeout=120, capture_output=True, text=True)
            for line in result.stderr.splitlines():
                if "error:" in line:
                    raise ValueError(line)
                if "warning:" in line:
                    key = re.sub(r"^.*?/([^/]+):\d+:\d+: warning: ", r"\1: ", line)
                    warnings[key] += 1
            result.check_returncode()
        return warnings

    direct = ["-DWIFI_DIRECT_SUPPORT"]
    baseline = diagnostics(source, [])
    trial = diagnostics(tmp, direct)
    for warning, count in (trial - baseline).items():
        print(f"New ({count}): {warning}")
    require(not trial - baseline, "New compiler diagnostics in the peer experiment")
    print(f"Syntax checked {len(UNITS)} MLAN units + C++ host. Warnings: {sum(baseline.values())} normal,"
          f" {sum(trial.values())} experimental.", flush=True)
    clang([*core, *direct, "-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
           "-fno-sanitize-recover=all", "-Wl,-dead_strip", tmp / MLAN / "mlan_txrx.c",
           tmp / MLAN / "mlan_cmdevt.c", ROOT / "tests/peer_rx.c", "-o", tmp / "peer-test"])
    subprocess.run([tmp / "peer-test"], cwd=tmp, timeout=15, check=True)
    print("No device access, peer registration, address assignment or AWDL transport.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_source", type=Path)
    parser.add_argument("peer_reference", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        check(args.native_source.resolve(strict=True), args.peer_reference.resolve(strict=True), Path(tmp))
