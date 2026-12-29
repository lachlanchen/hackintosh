"""Check an unlinked x86_64 peer object against the recorded Wi-Fi family."""
from collections import Counter
from hashlib import sha256
import struct

from native_layout import Image, load_commands, require, signature
from peer_create import check as check_creation

CLASS = "OrchardPeerInterface"
COUNT = 563
LOCAL = frozenset((0, 1, 7, 18, 415, *range(500, COUNT)))
READERS = frozenset((504, 505, 509, 511, 512, 514))
WRITERS = frozenset((529, 530, 535, 536, 537, 539))
TEMPLATE = ("__ZN17OrchardPeerTimingI19IO80211AWDLProtocol20OrchardPeerInterfaceE",
            "__ZN18OrchardPeerSettersI19IO80211AWDLProtocol20OrchardPeerInterfaceE")


def sections(image):
    # The input is an MH_OBJECT. The table has relocations, not final
    # addresses or the external bindings of a linked kext.
    for cmd, at in load_commands(image.data, 0):
        if cmd != 0x19:
            continue
        count = struct.unpack_from("<I", image.data, at+64)[0]
        require(struct.unpack_from("<I", image.data, at+4)[0] == 72+80*count, "Bad section count")
        for index in range(count):
            offset = at+72+80*index
            section, segment, addr, size, _, _, rel, n = struct.unpack_from("<16s16sQQ4I", image.data, offset)
            if segment.rstrip(b"\0") == b"__DATA" and section.rstrip(b"\0") == b"__const":
                yield addr, size, rel, n


def entries(image, cls=CLASS, slots=COUNT):
    data = image.data
    start, words = image.table(cls, slots)
    require(not any(words), "Unexpected method addend")
    first, count, names, length = struct.unpack_from("<4I", data, image.commands[2]+8)
    require(first+16*count <= len(data) and names+length <= len(data), "Bad peer object symbols")
    tables = [s for s in sections(image) if s[0] <= start and start+8*slots <= s[0]+s[1]]
    require(len(tables) == 1, "Peer table is outside __DATA,__const")
    addr, size, rel, number = tables[0]
    require(rel+8*number <= len(data), "Truncated peer relocations")
    result = {}
    for pos, flags in struct.iter_unpack("<iI", data[rel:rel+8*number]):
        require(0 <= pos < size, "Unexpected section-relative relocation")
        displacement = addr+pos-start
        if not 0 <= displacement < 8*slots:
            continue
        # X86_64_RELOC_UNSIGNED, external symbol index, 8 bytes, no PC-relative addend.
        index, slot = flags & 0xffffff, displacement//8
        require(flags >> 24 == 0x0e and index < count and not displacement%8 and slot not in result,
                "Unexpected vtable relocation")
        key, tag = struct.unpack_from("<IB", data, first+16*index)
        require(tag in (1, 14, 15) and 0 < key < length, "Unknown peer symbol type or name")
        zero = data.find(b"\0", names+key, names+length)
        require(zero > names+key, "Missing peer method name")
        result[slot] = (tag, data[names+key:zero].decode("ascii"))
    require(set(result) == set(range(slots)), "Incomplete peer method table")
    return result


def check_entries(kernel, table):
    base = kernel.table("IO80211AWDLProtocol", COUNT)[1]
    example = kernel.table("AppleBCMWLANProximityInterface", 566)[1]
    require(len(table) == COUNT and all(i in table for i in range(COUNT)), "Missing peer method")
    for i, value in enumerate(base):
        tag, name = table[i]
        expected = kernel.family_names(value)
        require((tag != 1) == (i in LOCAL), f"Unexpected owner at peer slot {i}")
        if tag == 1:
            require(name in expected and name != "___cxa_pure_virtual", f"Bad inherited peer slot {i}")
            continue
        if "___cxa_pure_virtual" in expected:
            expected = kernel.family_names(example[i])
        # The CRTP base contributes the six typed reader/setter pairs.
        # Only strip the exact two reviewed template specializations.
        if i in READERS or i in WRITERS:
            stem = TEMPLATE[0 if i in READERS else 1]
            require(name.startswith(stem), f"Missing typed timing method at peer slot {i}")
            method = name[len(stem):]
        else:
            require(name.startswith(("__ZN20"+CLASS, "__ZNK20"+CLASS)), "Foreign peer override")
            method = signature(name)
        require(method and method in {signature(n) for n in expected}, f"Bad local peer slot {i}")
    require(Counter(tag for tag, _ in table.values()) == {1:495, 14:63, 15:5},
            "Peer method ownership changed")


# The controller is assigned by Skywalk::start, not the virtual interface
# initializer. Check the superclass bodies, not only the two getters.
START_METHODS = (
    ("__ZN23IO80211SkywalkInterface13getControllerEv", 18,
     "b793e2958438e3706b1e1a5bd4e68b2c0564f417576e598d5180c7687c3a5c44"),
    ("__ZN23IO80211SkywalkInterface16getInterfaceRoleEv", 16,
     "17cb7117d53a7e7955c277e11519e9d0e51138a2056567050935a9322a77bc0c"),
    ("__ZN23IO80211SkywalkInterface16setInterfaceRoleEj", 148,
     "58883f7bc7f80581904ad6d5cb09353bc81a01dab3b35428e16d0b8f35455817"),
    ("__ZN23IO80211SkywalkInterface4initEP9IOServiceP10ether_addr", 176,
     "319f731b091164a4223b64a9c7cbd991553415f706bfba38443216f9eeb3afc5"),
    ("__ZN23IO80211VirtualInterface4initEP17IO80211ControllerP10ether_addrjPKc", 524,
     "3df69a05a5d89b0e41b962f8b33762e90261aafa906d82a560074ccf6e3241d8"),
    ("__ZN23IO80211SkywalkInterface5startEP9IOService", 1828,
     "33cd9cc67e7460288b7b9bf12d3ad664d31db02f1060a98d04de0b396a65f5d4"),
    ("__ZN23IO80211SkywalkInterface9initIvarsEv", 166,
     "e8494e9f44267f0f2b76e9fbfeec834fde3147d17e72d94fab5098b56405a060"),
    ("__ZN23IO80211VirtualInterface6attachEP9IOService", 66,
     "40cd6940274233ef486a07e874f5e44c4d855f12dcd9fce12de37253fc4626b5"),
    ("__ZN23IO80211VirtualInterface5startEP9IOService", 10,
     "4745390c11976be3c1c03041a8c525fe8adcb982c1de98c12b2ca836a0513bd0"),
)


def check_peer_start(kernel):
    for name, size, digest in START_METHODS:
        require(name in kernel.symbols and sha256(kernel.read(kernel.symbols[name], size)).hexdigest() == digest,
                "Review the 24G720 peer controller startup order")


def verify_object(kernel, path, imports):
    check_creation(kernel)
    check_entries(kernel, entries(Image(path, 1)))
    require(len(imports) == 538 and imports <= kernel.symbols.keys() and "___cxa_pure_virtual" not in imports,
            "Unreviewed peer dependencies")
    print("Peer MH_OBJECT: 563 slots, 68 local, 495 inherited. 538 symbol names present, not load-tested.",
          flush=True)


PORT = "OrchardPeerPort"
PORT_LOCAL = frozenset((0, 1, 7, 18, 208, 275, 276, 300, 308, 309, 312))
PORT_LINK = frozenset(("__ZNK20OrchardPeerInterface7currentEv",
                       "__ZN20OrchardPeerInterface7inspectEP23IO80211SkywalkInterfaceRN7orchard4wifi14PeerPortReportE"))
GROUP_LINK = frozenset(("_ifnet_get_multicast_list", "_ifnet_free_multicast_list", "_ifmaddr_address"))
PORT_LOCK_LINK = frozenset("_IORecursiveLock" + name for name in
                           ("Alloc", "Free", "Lock", "TryLock", "Unlock"))
# The port also copies and clears snapshots. Both routines were already
# linked elsewhere in each combined object.
PORT_GROUP_LINK = GROUP_LINK | PORT_LOCK_LINK | {"___bzero", "_memcpy"}


SUBTYPE = "__ZN18IONetworkInterface19setInterfaceSubTypeEj"


def check_peer_role(kernel):
    # IO80211AWDLProtocol inherits the virtual interface's preparation and
    # configuration. Role 6 takes the peer path, not the station's setup.
    prepare = "__ZN23IO80211VirtualInterface19prepareBSDInterfaceEP7__ifnetj"
    config = "__ZN23IO80211VirtualInterface14configureIfnetEv"
    peer = "__ZN23IO80211VirtualInterface24peerToPeerConfigureIfnetEv"
    extra = "__ZNK18IONetworkInterface13getExtraFlagsEv"
    try:
        family = kernel.table("IO80211AWDLProtocol", COUNT)[1]
        port = kernel.table("IOEthernetInterface", 340)[1]
        require(kernel.family_names(family[285]) == {prepare} and
                kernel.family_names(family[476]) == {config} and
                kernel.family_names(port[280]) == {extra}, "Unexpected AWDL preparation slots")
        for name, size, digest in (
            (prepare, 92, "085f162cade63333f91c4c92654eb63320d2401927839582e88e70a5cf424124"),
            (config, 158, "c3584b10778be5350bb43300dc10e1fc7429dae36e6773760079e4bad985504a"),
            (peer, 252, "0b93893e8b06b482956e6a087bfa7752ee71eef3df5e610fa1d60792a6581457"),
            (extra, 38, "90870d3d1953d4431494010889c6cc27a8814e53ca0805e5ba868b03c7db1713"),
            (SUBTYPE, 38, "1a37e12268fa2f311eb9e1ddc0edaf96a7b23f09acaf3796a6a9548b66172737"),
        ):
            require(sha256(kernel.read(kernel.symbols[name], size)).hexdigest() == digest,
                    "Review Wi-Fi subtype and AWDL setup on this build")
        for name, pos, op, target in ((config, 145, 0xe9, peer),
                                      (peer, 116, 0xe8, "_ifnet_set_eflags"),
                                      (extra, 20, 0xe9, "_ifnet_eflags")):
            src = kernel.symbols[name] + pos
            actual, delta = struct.unpack("<Bi", kernel.read(src, 5))
            require(actual == op and src + 5 + delta == kernel.symbols[target], "AWDL role call changed")
    except (IndexError, KeyError, struct.error) as exc:
        raise ValueError("Incomplete AWDL role path") from exc


def check_linked_subtypes(driver, *, peer_subtype):
    # The isolated MH_OBJECT and the combined controller compile the port
    # separately. An import count cannot distinguish one call from two.
    calls = {p for p, name in driver.bindings(branches=True).items() if name == SUBTYPE}
    ports = ("11OrchardPort", "15OrchardPeerPort") if peer_subtype else ("11OrchardPort",)
    for cls in ports:
        start = driver.symbols.get("__ZN" + cls + "21attachToDataLinkLayerEjPv")
        require(start is not None, "Missing Wi-Fi attachment for " + cls)
        stop = min((addr for addr in driver.names if addr > start), default=start)
        found = {p for p in calls if start + 6 <= p <= stop - 4}
        require(len(found) == 1, "Missing or repeated Wi-Fi subtype request for " + cls)
        address, = found
        require(driver.read(address - 6, 6) == b"\xbe\x03\x00\x00\x00\xe8",
                "Review Wi-Fi subtype argument at attachment")
        calls.remove(address)
    require(not calls, "Unexpected additional Wi-Fi subtype setter")


def check_port(kernel, table, imports, peer_symbols, *, peer_subtype=False, flow=False):
    require(set(table) == set(range(340)), "Missing peer port method")
    for i, entry in enumerate(kernel.table("IOEthernetInterface", 340)[1]):
        tag, name = table[i]
        family = kernel.family_names(entry)
        if i not in PORT_LOCAL:
            require(tag == 1 and name in family and name != "___cxa_pure_virtual",
                    f"Unexpected parent method at port slot {i}")
        else:
            require(tag == (14 if i == 276 else 15) and name.startswith(("__ZN15"+PORT, "__ZNK15"+PORT))
                    and signature(name) in {signature(n) for n in family}, f"Bad port override at slot {i}")
    if peer_subtype:
        check_peer_role(kernel)
    clocks = {"_mach_continuous_time", "_absolutetime_to_nanoseconds"}
    require(imports & clocks == (clocks if flow else set()) and
            (SUBTYPE in imports) == peer_subtype and PORT_GROUP_LINK <= imports and
            len(imports - PORT_GROUP_LINK - {SUBTYPE} - clocks) == 374 and
            imports - kernel.symbols.keys() == PORT_LINK and PORT_LINK <= peer_symbols,
            "Unreviewed port dependencies")
    print("Peer BSD port: 340 slots, 11 local, 329 inherited. Two peer imports. Not load-tested.", flush=True)
