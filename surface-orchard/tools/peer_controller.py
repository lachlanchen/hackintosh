"""Assemble an inactive second controller build, never an installable driver."""
from hashlib import sha256
import shutil
from pathlib import Path
import subprocess

from native_layout import Image, KERNEL, TABLES, require
from peer_create import CREATE
from peer_layout import CLASS, COUNT, GROUP_LINK, PORT, PORT_LOCK_LINK, entries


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
ACTION_EVENT = "__ZN30AppleBCMWLANProximityInterface20handleActionFrame_rxERK19IO80211BufferCursor"
ACTION_INPUT = "__ZN23IO80211VirtualInterface11bpfTapInputEP13IO80211BufferjPvm"
PEER_INPUT = "__ZN22IO80211AWDLPeerManager16actionFrameInputEP13IO80211BufferjPvm"
MANAGEMENT_LINK = frozenset((
    "__ZN17IO80211Controller16getMgmtFramePoolEv",
    "__ZN13IO80211Buffer12returnBufferEv",
    "__ZN13IO80211Buffer14getBytesNoCopyEv",
    "__ZN13IO80211Buffer9setLengthEm",
    "__ZNK13IO80211Buffer9getLengthEv",
    "__ZNK13IO80211Buffer11getCapacityEv",
    ACTION_INPUT,
))


def verify_action_call(code, origin, target):
    # Reviewed x86_64 handoff: r8d = length, edx = event, call rel32.
    require(len(code) >= 1679 and code[1657:1659] == b"\x41\xb8" and
            int.from_bytes(code[1659:1663], "little") == 72 and code[1669] == 0xba and
            int.from_bytes(code[1670:1674], "little") == 12 and code[1674] == 0xe8 and
            origin + 1679 + int.from_bytes(code[1675:1679], "little", signed=True) == target,
            "Different action buffer handoff")


def verify_action_layout(kernel):
    # On 24G720 both event variants populate rate, RSSI and MAC time at
    # 40/44/48. Do not infer timestamp units from the width of the stores.
    require({ACTION_EVENT, ACTION_INPUT} <= kernel.symbols.keys(), "Missing action receive path")
    source, target = kernel.symbols[ACTION_EVENT], kernel.symbols[ACTION_INPUT]
    receive = kernel.read(source, 2060)
    verify_action_call(receive, source, target)
    require(sha256(receive).hexdigest() ==
            "dd8c1d1e59e3482bbc5889c1e21d09a883dc256f4ee6f158187ca85eee2e2c3a" and
            sha256(kernel.read(target, 174)).hexdigest() ==
            "5a2b1acaa17c70ec9d8b5e907ca375f72afd01180b376465f02d8b3ad4ad1169",
            "Recheck the native action record layout for this OS")
    verify_action_consumer(kernel)


def verify_action_consumer(kernel):
    # The manager receives the same metadata pointer at slot 70. The
    # report byte-swaps the word at 48; the firmware-time getter does not.
    _, slots = kernel.table("IO80211AWDLPeerManager", 98)
    require(kernel.family_names(slots[70]) == {PEER_INPUT}, "Changed peer input slot")
    for name, span, digest in (
        (PEER_INPUT, 1806,
         "196ea570dba029c85e5d78b234c4592f14c1f2acae4e8ad30436442eb4bf4496"),
        ("__ZN22IO80211AWDLPeerManager23actionFrameProcessInputEP13IO80211BufferjPvm", 4526,
         "c0bcb653ca3b0b67fb4b93042cc399fe76ca1a403d5f0057f8d9dff65fa9a084"),
        ("__ZN15IO80211AWDLPeer17actionFrameReportEP24actionFrameReportContext", 13650,
         "8e9906d8f30209af259c6d95f7f68436b8440520ee8e75f50718330230a89416"),
        ("__ZN15IO80211AWDLPeer23getFwAFReceiveTimeStampEv", 16,
         "baf15de5349a7d8563853024d37df2223970dac45bd1bc91258b89dc6f4e0831"),
    ):
        require(name in kernel.symbols and
                sha256(kernel.read(kernel.symbols[name], span)).hexdigest() == digest,
                "Recheck the peer receive timestamp convention for this OS")


def check_management(kernel):
    require(MANAGEMENT_LINK <= kernel.symbols.keys(), "Missing management buffer operation")
    kernel.table("IO80211Buffer", 35)
    for name in ("IO80211BufferPool", "IO80211StaticBufferPool", "IO80211DynamicBufferPool"):
        _, entries = kernel.table(name, 42)
        expected = f"__ZN{len(name)}{name}9getBufferEv"
        require(kernel.family_names(entries[35]) == {expected}, f"Changed {name} allocation slot")


TRANSLATED_BAR = "__ZN18IOMemoryDescriptor18getPhysicalAddressEv"


def stage_owner(source, tmp, work, revision=12, *, handoff=False, mirror=False, span=False):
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
    patches = ["peer-owner.patch", "peer-pump.patch", "peer-window-wake.patch"]
    require(not span or mirror,"Physical BARs require the station selection")
    require(not mirror or handoff,"Mapped peer selection requires a retained handoff")
    if handoff:
        require(revision==18, "Retained handoff requires Fusion")
        patches.insert(0,"native-handoff.patch")
        if mirror:
            patches[1:1]=["native-owner.patch","native-mirror.patch"]
            if span:
                patches.insert(3,"native-span.patch")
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


GET_REFERENCE = "__ZN17IO80211Controller16getAwdlInterfaceEv"
ENTRY_FACTORY = "__ZN13IOCommandGate11commandGateEP8OSObjectPFiS1_PvS2_S2_S2_E"
ENTRY_PATH = {
    ENTRY_FACTORY: (96, "06aa149e95681f0f4a12b811b315c67a3e38e148ae730366cedd0e7f34581c76"),
    "__ZN13IOCommandGate13attemptActionEPFiP8OSObjectPvS2_S2_S2_ES2_S2_S2_S2_":
        (448, "8112e502be4aa45bfb2c7b72599ed077095d440f276c754d494a28283ce569d3"),
    "__ZN16IO80211WorkQueue9runActionEPFiP8OSObjectPvS2_S2_S2_ES1_S2_S2_S2_S2_":
        (18, "a2f5b68820e26330db5727c2c39edfca7521887308060648525bc30a298b0e97"),
    "__ZN10IOWorkLoop9runActionEPFiP8OSObjectPvS2_S2_S2_ES1_S2_S2_S2_S2_":
        (96, "42ddad5ca2b1ca4851b501da78fc0a811a324aa38b798c6d591b2f08195b6100"),
}
SET_REFERENCE = "__ZN17IO80211Controller16setAwdlInterfaceEP23IO80211VirtualInterface"
REFERENCE_LINK = {
    GET_REFERENCE: "20d141d2c9e2828a3e2e7d2d91e6ab9d35945e7f3bc40a2f64761e00f3709977",
    SET_REFERENCE: "d975211838de2fc3856b8cbbfdafd3d6f605ff1a98e7cd3197d9d400717d7d90",
}


def check_reference(kernel):
    for name, digest in REFERENCE_LINK.items():
        require(name in kernel.symbols and sha256(kernel.read(kernel.symbols[name], 20)).hexdigest() == digest,
                "Review the AWDL controller reference lifetime")
    assisted = "__ZN17IO80211Controller30isAwdlAssistedDiscoveryEnabledEv"
    require(assisted in kernel.symbols and sha256(kernel.read(kernel.symbols[assisted], 54)).hexdigest() ==
            "eba0eb23b00cfb48401d492431ec3096b81a79d3b837c02c9485cae99f029fac",
            "Review the controller's assisted discovery consumer")


def check_reference_calls(driver, enabled):
    calls = {p: name for p, name in driver.bindings(branches=True).items() if name in REFERENCE_LINK}
    if enabled:
        # An import alone cannot prove both installation and cleanup survived the final link.
        for method, expected in (
            ("__ZNK16OrchardPeerOwner17controllerCurrentEv", [GET_REFERENCE]),
            ("__ZN16OrchardPeerOwner19associateControllerEv", [GET_REFERENCE, SET_REFERENCE]),
            ("__ZN16OrchardPeerOwner19unpublishControllerEv", [GET_REFERENCE, SET_REFERENCE, GET_REFERENCE]),
            ("__ZN16OrchardPeerOwner6retireEv", [GET_REFERENCE]),
        ):
            start = driver.symbols.get(method)
            require(start is not None, "Missing controller reference owner: " + method)
            end = min((p for p in driver.names if p > start), default=start)
            sites = sorted(p for p in calls if start < p <= end-4)
            require([calls.pop(p) for p in sites] == expected, "Review controller calls in " + method)
            if SET_REFERENCE in expected:
                site = sites[expected.index(SET_REFERENCE)]
                clearing = "unpublishController" in method
                require(site >= start+3 and driver.read(site-1, 1) == b"\xe8" and
                        (driver.read(site-3, 2) == b"\x31\xf6") == clearing,
                        "Review controller reference setter argument")
    require(not calls, "Unexpected AWDL controller references")


def check_combined(tmp, station, combined, baseline, imports, provided, revision=12, *, span=False,
                   independent=False, policy=False, controller_peer=False, try_entry=False):
    from check_peer_build import IMAGE_SYMBOL, IMPORTS, PROBES
    from peer_capabilities import CACHE_LINK, check as check_cache
    # Keep the original digest. Require each new multicast, management
    # and data-link serialization dependency separately.
    additions = GROUP_LINK | MANAGEMENT_LINK | PORT_LOCK_LINK | CACHE_LINK
    if controller_peer:
        require(independent and policy, "Controller reference requires the isolated station")
        additions = additions | set(REFERENCE_LINK)
    if try_entry:
        require(controller_peer, "Peer admission requires a controller reference")
        additions = additions | {ENTRY_FACTORY}
    # The automatic gate schedules its own work and no longer decodes the
    # manual command dictionary or a numeric report from a sibling.
    removed={TRANSLATED_BAR} if span else set()
    if independent:
        require(span and revision==18, "Automatic startup requires the mapped span build")
        removed.add("__ZN8OSNumber9metaClassE")
        if not policy:
            removed.add("__ZN12OSDictionary9metaClassE")
        additions=additions | {"_thread_call_allocate"}
    policy_exports={"_orchard_host_policy_"+verb for verb in ("arm","return","phase")}
    require(not policy or independent,"No policy worker on the manual station")
    require(policy_exports.intersection(provided)==(policy_exports if policy else set()),
            "Unexpected policy worker bindings")
    previous = (imports - additions) | removed
    require(not span or (revision==18 and removed <= baseline and removed.isdisjoint(imports)),
            "Unexpected BAR import")
    require(len(baseline) == IMPORTS.get(revision) and baseline-removed <= imports and IMAGE_SYMBOL in imports and
            additions <= imports - baseline and
            (len(previous), sha256("\n".join(sorted(previous)).encode()).hexdigest()) == LINKS.get(revision),
            "Unexpected integrated controller imports")
    require(PROBES <= provided and OWNER_SERVICE <= provided and CREATE in provided and
            not {IMAGE_SYMBOL, "_MarvellW8897_start", "_MarvellW8897_stop",
                 "_kmod_info", "__realmain", "__antimain"}.intersection(provided),
            "Incomplete owner or unexpected firmware/loader")
    kernel = Image(KERNEL, 12)
    check_management(kernel)
    check_cache(kernel)
    if controller_peer:
        check_reference(kernel)
    if try_entry:
        for name, (length, digest) in ENTRY_PATH.items():
            require(name in kernel.symbols and sha256(kernel.read(kernel.symbols[name], length)).hexdigest() == digest,
                    "Review the peer entry path on this kernel")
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
