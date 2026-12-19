"""Host-only checks against the actual staged 8897 DMA callbacks."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from native_layout import require

ROOT = Path(__file__).resolve().parents[1]
CONTENTS = Path("Contents/MacOS")


def station_callbacks(work, output):
    """Exercise the patched methods themselves, substituting only host I/O."""
    host = (work/CONTENTS/"MarvellW8897MlanHost.cpp").read_text()
    controller = (work/CONTENTS/"MarvellW8897Controller.cpp").read_text()
    begin = host.index("struct DmaMapping {")
    firmware = controller.index("class PcieFirmwareDevice final")
    source = (host[begin:host.index("\n};", begin)+3] + "\n" +
              host[host.index("void releaseMapping("):host.index("mlan_status completionHw(")] +
              controller[firmware:controller.index("\n};", firmware)+3])
    require(source.count("stationSpan(") == 9, "Unexpected mapping callbacks")
    require(host.count("c.orchard_receive = receiveCallback;") == 1, "Missing receive handoff")
    with (output/"station-span.inc").open("x") as out:
        out.write(source+"\n")


def clock_queue(mlan, tmp, *, roles=False, bridge=False, dock=False):
    from check_peer_build import UNITS
    # The fixture includes mlan_pcie.c so it can use the real response path.
    test = tmp/"station-clock"
    ring = ["-DORCHARD_STATION_RING", tmp/"span.o", "-lc++"] if (mlan/"StationObserve.h").is_file() else []
    units = [mlan/f"mlan_{u}.c" for u in UNITS if u != "pcie"]
    layout=(["-DWIFI_DIRECT_SUPPORT","-DORCHARD_ROLE_SURVEY"] if roles else ["-DORCHARD_SINGLE_STATION"])
    if dock:
        layout.extend(["-DORCHARD_LOCAL_ROLE","-DORCHARD_DOCK_ROLE"])
    flags=["xcrun", "clang", "-std=gnu99", "-fgnu89-inline", "-Wno-pointer-sign",
                    "-Wno-address-of-packed-member", "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897",
                    "-DSTA_SUPPORT", "-DUAP_SUPPORT", "-Dfallthrough=__attribute__((fallthrough))",
                    "-DDEBUG_LEVEL1", *layout,
                    "-isystem", mlan, "-O0", "-fsanitize=address,undefined",
                    "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
    if roles:
        owner=tmp/"role-owner"
        subprocess.run(["xcrun","clang++","-std=c++17","-Wall","-Wextra","-Werror",
                        "-DMLAN_64BIT","-DPCIE","-DPCIE8897","-DSTA_SUPPORT","-DUAP_SUPPORT",
                        "-DDEBUG_LEVEL1",*layout,"-isystem",mlan,"-O1","-fsanitize=address,undefined",
                        "-fno-sanitize-recover=all",ROOT/"tests/role_owner.cpp","-o",owner],
                       check=True,timeout=300)
        subprocess.run([owner],check=True,timeout=90)
        if (mlan/"StationDefaults.h").is_file():
            flags.append("-DORCHARD_STATION_DEFAULTS")
        if bridge:
            flags.append("-DORCHARD_PAIRED_ANTENNA")
        profile=tmp/"role-profile"
        subprocess.run([*flags, ROOT/"tests/peer_profile.c",*units,mlan/"mlan_pcie.c","-o",profile],
                       check=True,timeout=1200)
        subprocess.run([profile],check=True,timeout=180)
        if bridge and not dock:
            # Rehearse the shared-address case in a disposable MLAN tree.
            # Never modify the reviewed station inputs or Xcode settings.
            local=tmp/"local-role"
            shutil.copytree(mlan,local,ignore=shutil.ignore_patterns("*.o","*.a"))
            for name in ("RoleMode.h","PeerSecondary.h","PeerSecondaryHost.h","RoleLink.h","RoleSurvey.h"):
                shutil.copyfile(ROOT/"radio/peer"/name,local/name)
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/role-local.patch"],
                           cwd=local,stdin=subprocess.DEVNULL,check=True,timeout=10)
            candidate=tmp/"role-local"
            test_flags=[local if f==mlan else f for f in flags]
            subprocess.run([*test_flags,"-DORCHARD_LOCAL_ROLE",ROOT/"tests/peer_profile.c",
                            *(local/u.name for u in units),local/"mlan_pcie.c","-o",candidate],
                           check=True,timeout=1200)
            subprocess.run([candidate],check=True,timeout=180)
    subprocess.run([*flags,"-DORCHARD_STATION_TIMEBASE",
                    ROOT/"tests/peer_radio.c", *units, *ring, "-o", test], check=True, timeout=1200)
    subprocess.run([test], check=True, timeout=180)


def check(source, *, mapped=False, clock=False, fusion=False, roles=False):
    # Do not put test includes or stand-in objects in the driver's source
    # tree. A native station must never contain the separate peer build.
    mlan = source/"nxp-mwifiex/mlan"
    gate = (source/"orchard/NativeGate.inc").read_text()
    dock='"local-v1"' in gate
    bridge=dock or '"readback-v4"' in gate
    if bridge or '"readback-v3"' in gate:
        host=(source/CONTENTS/"MarvellW8897MlanHost.cpp").read_text()
        call="orchard_station_defaults(&device);"
        require(roles and (mlan/"StationDefaults.h").read_bytes()==(ROOT/"radio/peer/StationDefaults.h").read_bytes()
                and host.count(call)==1 and "indrstcfg" not in host
                and host.index("device.card_type = CARD_TYPE_PCIE8897;")<host.index(call)<host.index("mlan_register(&device,")
                and "pmadapter->init_para.indrstcfg = pmdevice->indrstcfg;" in (mlan/"mlan_shim.c").read_text(),
                "Station reset defaults not applied at registration")
    require(not clock or mapped, "Clock build requires the manual mapper profile")
    require(not fusion or clock, "Combined station requires the clock build")
    require(not roles or fusion, "Role survey requires the combined station")
    require(('"orchard,station-roles"' in gate)==roles, "Wrong role survey marker")
    revision = 18 if fusion else 17 if clock else 16 if mapped else 15
    require(f'"binding-{revision}"' in gate and f'"AttachStationV{revision}"' in gate and
            ('"orchard,station-mapped"' in gate) == mapped and
            ('"orchard,fusion"' in gate) == fusion and
            ('"orchard,station-clock"' in gate) == clock, "Missing manual gate")
    require((mlan/"mlan_decl.h").read_text().count("(*orchard_receive)") == 1,
            "Expected one MLAN receipt callback")
    pci = (mlan/"mlan_pcie.c").read_text()
    require(pci.count("pcb->orchard_receive(") == 2 and
            "orchard_predict_" not in (mlan/"mlan_shim.c").read_text(),
            "Unexpected station callback profile")
    with tempfile.TemporaryDirectory() as d:
        tmp = Path(d)
        test = tmp/"station-span"
        station_callbacks(source, tmp)
        flags = ["-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=address,undefined",
                 "-fno-omit-frame-pointer", "-fno-sanitize-recover=all"]
        if mapped:
            flags.append("-DORCHARD_MAPPED")
        subprocess.run(["xcrun", "clang++", "-std=c++17", *flags, "-I", tmp, "-I", source/CONTENTS,
                        ROOT/"tests/station_span.cpp", "-o", test], check=True, timeout=300)
        subprocess.run([test], check=True, timeout=120)
        obj = tmp/"span.o"
        ring = tmp/"pcie"
        subprocess.run(["xcrun", "clang++", "-std=c++17", *flags, "-I", tmp, "-I", source/CONTENTS,
                        "-DORCHARD_STATION_RING", "-c", ROOT/"tests/station_span.cpp", "-o", obj],
                       check=True, timeout=300)
        layout=["-DWIFI_DIRECT_SUPPORT","-DORCHARD_ROLE_SURVEY"] if roles else []
        subprocess.run(["xcrun", "clang", "-std=gnu99", "-fgnu89-inline", "-Wno-pointer-sign",*layout,
                        "-Wno-address-of-packed-member", "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897",
                        "-DSTA_SUPPORT", "-DUAP_SUPPORT", "-Dfallthrough=__attribute__((fallthrough))",
                        "-isystem", mlan, *flags[3:], "-flto", "-Wl,-dead_strip",
                        ROOT/"tests/station_pcie.c", mlan/"mlan_misc.c", obj, "-lc++", "-o", ring],
                       check=True, timeout=300)
        result = subprocess.run([ring], text=True, stdout=subprocess.PIPE, check=True, timeout=120)
        print(result.stdout.splitlines()[-1])
        if clock:
            clock_queue(mlan, tmp,roles=roles, bridge=bridge,dock=dock)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--mapped", action="store_true")
    parser.add_argument("--clock", action="store_true")
    parser.add_argument("--fusion", action="store_true")
    parser.add_argument("--roles", action="store_true")
    args = parser.parse_args()
    check(args.source.resolve(strict=True), mapped=args.mapped, clock=args.clock, fusion=args.fusion,
          roles=args.roles)
