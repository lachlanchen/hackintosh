"""Assemble an inactive second controller build, never an installable driver."""
from hashlib import sha256
import shutil
from pathlib import Path
import subprocess

from native_layout import Image, KERNEL, TABLES, require
from peer_layout import CLASS, COUNT, GROUP_LINK, PORT, PORT_LOCK_LINK, entries


CREATE = "__ZN12OrchardInfra20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data"
OWNER_SERVICE = frozenset((
    "__ZN16OrchardPeerOwner7serviceEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyb",
    "__ZN16OrchardPeerOwner12ownsCreationEP17IO80211ControllerPKvj",
    "__ZN16OrchardPeerOwner6submitEP23IO80211SkywalkInterfaceRNS_8CreationE",
    "__ZN16OrchardPeerOwner13typedCreationEP23IO80211SkywalkInterfaceR30apple80211_virt_if_create_data",
    "__ZN16OrchardPeerOwner18dispatchManagementEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEy",
    "__ZN15OrchardPeerPump7installEP22MarvellW8897Controller",
    "__ZN15OrchardPeerPump3armEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEy",
    "__ZN15OrchardPeerPump8measuredEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEy",
    "__ZN15OrchardPeerPump5firedEPvS0_",
    "__ZN15OrchardPeerPump4turnEv",
    "__ZN15OrchardPeerPump12didTerminateEP9IOServicejPb",
    "__ZN15OrchardPeerPump6finishEv",
    "__ZN22MarvellW8897Controller9peerReadyEPN20MarvellW8897MlanHost7ContextEy",
    "__ZN22MarvellW8897Controller12peerMeasuredEPN20MarvellW8897MlanHost7ContextEy",
))
LINK_HASH = "59e7837313d6f1d40615fe6adfdf9da5032d9fc0c9b6190a8f995f0bdec41ee9"
# Binding 18 already imports getRegistryEntryID and gIOServicePlane. The
# expected set is its verified station plus the same binding-12 additions.
LINKS = {12: (1058, LINK_HASH),
         18: (1067, "4f17754661df99e44c1edf3bc9990db63511ecbaba14ca1086471652e66fdafa")}
MANAGEMENT_LINK = frozenset((
    "__ZN17IO80211Controller16getMgmtFramePoolEv",
    "__ZN13IO80211Buffer12returnBufferEv",
    "__ZN13IO80211Buffer14getBytesNoCopyEv",
    "__ZN13IO80211Buffer9setLengthEm",
    "__ZNK13IO80211Buffer9getLengthEv",
    "__ZNK13IO80211Buffer11getCapacityEv",
    "__ZN23IO80211VirtualInterface11bpfTapInputEP13IO80211BufferjPvm",
))


def check_management(kernel):
    require(MANAGEMENT_LINK <= kernel.symbols.keys(), "Missing management buffer operation")
    kernel.table("IO80211Buffer", 35)
    for name in ("IO80211BufferPool", "IO80211StaticBufferPool", "IO80211DynamicBufferPool"):
        _, entries = kernel.table(name, 42)
        expected = f"__ZN{len(name)}{name}9getBufferEv"
        require(kernel.family_names(entries[35]) == {expected}, f"Changed {name} allocation slot")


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
    patches = ["peer-owner.patch", "peer-pump.patch"]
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
    # Keep the original digest. Require each new multicast, management
    # and data-link serialization dependency separately.
    additions = GROUP_LINK | MANAGEMENT_LINK | PORT_LOCK_LINK
    previous = imports - additions
    require(len(baseline) == IMPORTS.get(revision) and baseline <= imports and IMAGE_SYMBOL in imports and
            additions <= imports - baseline and
            (len(previous), sha256("\n".join(sorted(previous)).encode()).hexdigest()) == LINKS.get(revision),
            "Unexpected integrated controller imports")
    require(PROBES <= provided and OWNER_SERVICE <= provided and CREATE in provided and
            not {IMAGE_SYMBOL, "_MarvellW8897_start", "_MarvellW8897_stop",
                 "_kmod_info", "__realmain", "__antimain"}.intersection(provided),
            "Incomplete owner or unexpected firmware/loader")
    kernel = Image(KERNEL, 12)
    check_management(kernel)
    require(imports - baseline - {IMAGE_SYMBOL} <= kernel.symbols.keys(),
            "Missing new dependency in recorded family")
    a,b = Image(station, 1),Image(combined, 1)
    for _,cls,_,count in TABLES:
        check_station(entries(a, cls, count), entries(b, cls, count), cls)
    for cls,count,path in ((CLASS,COUNT,"peer-if.o"), (PORT,340,"peer-port.o")):
        require(entries(Image(tmp/path, 1), cls, count) == entries(b, cls, count),
                f"Combined {cls} differs from isolated object")
    print("Peer owner: 1,458 station slots, only virtual creation changed. "
          f"903 peer slots unchanged. {len(imports - baseline)-1} additional system names. No activation.", flush=True)
