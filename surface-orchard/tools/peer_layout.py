"""Check an unlinked x86_64 peer object against the recorded Wi-Fi family."""
from collections import Counter
from hashlib import sha256
import struct

from native_layout import Image, load_commands, require, signature

CLASS = "OrchardPeerInterface"
COUNT = 563
LOCAL = frozenset((0, 1, 7, 18, 415, *range(500, COUNT)))
READERS = frozenset((504, 505, 509, 511, 512, 514))
WRITERS = frozenset((529, 530, 535, 536, 537, 539))
TEMPLATE = ("__ZN17OrchardPeerTimingI19IO80211AWDLProtocol20OrchardPeerInterfaceE",
            "__ZN18OrchardPeerSettersI19IO80211AWDLProtocol20OrchardPeerInterfaceE")


def create_envelope(kernel):
    name = "__ZL20setVIRTUAL_IF_CREATEP17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req"
    require(name in kernel.symbols, "Missing virtual interface request")
    code = kernel.read(kernel.symbols[name], 190)
    require(code[32:36] == bytes.fromhex("837a1820") and sha256(code).hexdigest() ==
            "7846136f6f8338c72ab86cf65208ebc2aa00be50f430cbaac8fe032e65166333",
            "Recheck the 32-byte virtual interface request")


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


def verify_object(kernel, path, imports):
    create_envelope(kernel)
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


def check_port(kernel, table, imports, peer_symbols):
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
    require(PORT_GROUP_LINK <= imports and len(imports - PORT_GROUP_LINK) == 374 and
            imports - kernel.symbols.keys() == PORT_LINK and PORT_LINK <= peer_symbols,
            "Unreviewed port dependencies")
    print("Peer BSD port: 340 slots, 11 local, 329 inherited. Two peer imports. Not load-tested.", flush=True)
