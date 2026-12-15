"""Assemble an inactive second controller build, never an installable driver."""
from hashlib import sha256
import shutil
from pathlib import Path
import subprocess

from native_layout import Image, KERNEL, TABLES, require
from peer_layout import CLASS, COUNT, PORT, entries


CREATE = "__ZN12OrchardInfra20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data"
LINK_HASH = "59e7837313d6f1d40615fe6adfdf9da5032d9fc0c9b6190a8f995f0bdec41ee9"


def stage_owner(source, tmp, work):
    from check_peer_build import RECOVERY_CPP, ROOT, WIFI, host_sources

    require(host_sources(source) == RECOVERY_CPP, "Invalid binding-12 sources")
    # Keep one definition of the controller and station across every C++
    # translation unit. Exclude firmware, kext entry points and old rejects.
    work.mkdir()
    for folder, suffixes in ((WIFI, (".cpp", ".hpp")), (Path("orchard"), (".inc", ".hpp"))):
        (work/folder).mkdir(parents=True)
        for path in sorted((source/folder).iterdir()):
            if path.suffix not in suffixes or path.name == "MarvellW8897EmbeddedFirmware.cpp":
                continue
            read = path
            if path.name in ("MarvellW8897MlanHost.cpp", "NativeHost.inc"):
                read = tmp/WIFI/path.name
            require(read.is_file() and not read.is_symlink(), "Invalid peer build source")
            shutil.copyfile(read, work/folder/path.name)
    shutil.copyfile(ROOT/"radio/personal/StationScratch.hpp", work/WIFI/"StationScratch.hpp")
    for name in ("StationSpan.hpp", "RadioTrial.hpp"):
        shutil.copyfile(ROOT/"radio/mapper"/name, work/WIFI/name)
    for patch in ("peer-owner.patch", "native-stack.patch", "station-span.patch"):
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials"/patch],
                       cwd=work, stdin=subprocess.DEVNULL, check=True, timeout=30)
    return sorted((work/WIFI).glob("*.cpp"))+[ROOT/"radio/peer"/f"Peer{name}.cpp" for name in ("Virtual", "Port")]


def station_callbacks(work):
    """Exercise the patched methods themselves, substituting only host I/O."""
    from check_peer_build import WIFI

    host = (work/WIFI/"MarvellW8897MlanHost.cpp").read_text()
    controller = (work/WIFI/"MarvellW8897Controller.cpp").read_text()
    begin = host.index("struct DmaMapping {")
    firmware = controller.index("class PcieFirmwareDevice final")
    source = (host[begin:host.index("\n};", begin)+3] + "\n" +
              host[host.index("void releaseMapping("):host.index("mlan_status completionHw(")] +
              controller[firmware:controller.index("\n};", firmware)+3])
    require(source.count("stationSpan(") == 9, "Unexpected mapping callbacks")
    require(host.count("c.orchard_receive = receiveCallback;") == 1, "Missing receive handoff")
    with (work/"station-span.inc").open("x") as out:
        out.write(source+"\n")


def check_station(old, new, cls):
    require(set(old) == set(new), "Station table length changed")
    for index in old:
        if cls=="OrchardInfra" and index==546:
            require(old[index] == (14, CREATE) and new[index] == (15, CREATE),
                    "Unexpected virtual interface request binding")
        else:
            require(old[index] == new[index], f"Station slot changed: {cls} {index}")


def check_combined(tmp, station, combined, baseline, imports, provided):
    from check_peer_build import IMAGE_SYMBOL, PROBES
    require(len(baseline) == 930 and baseline <= imports and IMAGE_SYMBOL in imports and
            len(imports) == 1058 and sha256("\n".join(sorted(imports)).encode()).hexdigest() == LINK_HASH,
            "Unexpected integrated controller imports")
    require(PROBES <= provided and CREATE in provided and
            not {IMAGE_SYMBOL, "_MarvellW8897_start", "_MarvellW8897_stop",
                 "_kmod_info", "__realmain", "__antimain"}.intersection(provided),
            "Incomplete owner or unexpected firmware/loader")
    require(imports - baseline - {IMAGE_SYMBOL} <= Image(KERNEL, 12).symbols.keys(),
            "Missing new dependency in recorded family")
    a,b = Image(station, 1),Image(combined, 1)
    for _,cls,_,count in TABLES:
        check_station(entries(a, cls, count), entries(b, cls, count), cls)
    for cls,count,path in ((CLASS,COUNT,"peer-if.o"), (PORT,340,"peer-port.o")):
        require(entries(Image(tmp/path, 1), cls, count) == entries(b, cls, count),
                f"Combined {cls} differs from isolated object")
    print("Peer owner: 1,458 station slots, only virtual creation changed. "
          "903 peer slots unchanged. 127 additional system names. No activation.", flush=True)
