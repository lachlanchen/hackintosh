"""Assemble an inactive second controller build, never an installable driver."""
from hashlib import sha256
import shutil
from pathlib import Path
import subprocess

from native_layout import Image, KERNEL, TABLES, require
from peer_layout import CLASS, COUNT, GROUP_LINK, PORT, entries


CREATE = "__ZN12OrchardInfra20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data"
LINK_HASH = "59e7837313d6f1d40615fe6adfdf9da5032d9fc0c9b6190a8f995f0bdec41ee9"
# Binding 18 already imports getRegistryEntryID and gIOServicePlane. The
# expected set is its verified station plus the same binding-12 additions.
LINKS = {12: (1058, LINK_HASH),
         18: (1067, "4f17754661df99e44c1edf3bc9990db63511ecbaba14ca1086471652e66fdafa")}


def stage_owner(source, tmp, work, revision=12):
    from check_peer_build import CONTROLLERS, ROOT, WIFI, host_sources

    require(host_sources(source) == CONTROLLERS.get(revision), f"Invalid binding-{revision} sources")
    # Keep one definition of the controller and station across every C++
    # translation unit. Exclude firmware, kext entry points and old rejects.
    work.mkdir()
    for folder, suffixes in ((WIFI, (".cpp", ".hpp", ".inc")), (Path("orchard"), (".inc", ".hpp"))):
        (work/folder).mkdir(parents=True)
        for path in sorted((source/folder).iterdir()):
            if path.suffix not in suffixes or path.name == "MarvellW8897EmbeddedFirmware.cpp":
                continue
            read = path
            if path.name in ("MarvellW8897MlanHost.cpp", "NativeHost.inc"):
                read = tmp/WIFI/path.name
            require(read.is_file() and not read.is_symlink(), "Invalid peer build source")
            shutil.copyfile(read, work/folder/path.name)
    patches = ["peer-owner.patch"]
    if revision == 12:
        shutil.copyfile(ROOT/"radio/personal/StationScratch.hpp", work/WIFI/"StationScratch.hpp")
        for name in ("StationSpan.hpp", "RadioTrial.hpp"):
            shutil.copyfile(ROOT/"radio/mapper"/name, work/WIFI/name)
        patches.extend(("native-stack.patch", "station-span.patch"))
    for patch in patches:
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials"/patch],
                       cwd=work, stdin=subprocess.DEVNULL, check=True, timeout=30)
    return sorted((work/WIFI).glob("*.cpp"))+[ROOT/"radio/peer"/f"Peer{name}.cpp" for name in ("Virtual", "Port")]


def check_station(old, new, cls):
    require(set(old) == set(new), "Station table length changed")
    for index in old:
        if cls=="OrchardInfra" and index==546:
            require(old[index] == (14, CREATE) and new[index] == (15, CREATE),
                    "Unexpected virtual interface request binding")
        else:
            require(old[index] == new[index], f"Station slot changed: {cls} {index}")


def check_combined(tmp, station, combined, baseline, imports, provided, revision=12):
    from check_peer_build import IMAGE_SYMBOL, IMPORTS, PROBES
    # Keep the original digest as an independent check on the entire
    # pre-multicast interface, and admit exactly the three list functions.
    previous = imports - GROUP_LINK
    require(len(baseline) == IMPORTS.get(revision) and baseline <= imports and IMAGE_SYMBOL in imports and
            GROUP_LINK <= imports - baseline and
            (len(previous), sha256("\n".join(sorted(previous)).encode()).hexdigest()) == LINKS.get(revision),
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
          f"903 peer slots unchanged. {len(imports - baseline)-1} additional system names. No activation.", flush=True)
