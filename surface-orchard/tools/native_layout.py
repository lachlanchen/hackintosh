"""Build-time Wi-Fi ABI comparison for the recorded 24G720 files only."""
from collections import defaultdict
from hashlib import sha256
from pathlib import Path
import re
import struct

KERNEL = Path("/System/Library/KernelCollections/BootKernelExtensions.kc")
KERNEL_HASH = "56cdedb7f188d70f819761121579615340bb1890bc9ce955b41f26a515548ab6"
CLASSES = ("IO80211Controller", "IO80211InfraProtocol", "IO80211InfraInterface",
           "IO80211SkywalkInterface", "IOSkywalkInterface", "IOSkywalkNetworkInterface",
           "IOSkywalkEthernetInterface", "IO80211WorkQueue", "IOEthernetInterface")
TABLES = (("IO80211Controller", "MarvellW8897Controller", "AppleBCMWLANCore", 463),
          ("IO80211InfraProtocol", "OrchardInfra", "AppleBCMWLANInfraProtocol", 655),
          ("IOEthernetInterface", "OrchardPort", None, 340))
PROVIDERS = {"com.apple.kernel", "com.apple.driver.AppleBCMWLANCoreMac", "com.apple.iokit.IO80211Family",
             "com.apple.iokit.IONetworkingFamily", "com.apple.iokit.IOSkywalkFamily"}


def load_commands(data, header):
    count, size = struct.unpack_from("<II", data, header + 16)
    off = header + 32
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", data, off)
        require(8 <= length <= len(data) - off, "Truncated load command")
        yield cmd, off
        off += length
    require(off == header + 32 + size, "Incomplete Mach-O image")


def require(value, message):
    if not value:
        raise ValueError(message)


class Image:
    """Read only the thin x86_64 files emitted by the trial build and this OS."""
    def __init__(self, path, kind, *, providers=PROVIDERS):
        data = self.data = path.read_bytes()
        if kind == 12:
            require(sha256(data).hexdigest() == KERNEL_HASH, "Unqualified kernel collection")
        magic, arch, _, filetype = struct.unpack_from("<4I", data)
        require((magic, arch, filetype) == (0xfeedfacf, 0x1000007, kind), "Wrong Mach-O format")
        self.segments = []
        self.commands = {}
        entries = {}
        for cmd, off in load_commands(data, 0):
            if cmd == 0x19:  # LC_SEGMENT_64
                addr, _, start, span = struct.unpack_from("<4Q", data, off + 24)
                if span:
                    self.segments.append((addr, start, span))
            elif cmd in (2, 11):  # LC_SYMTAB, LC_DYSYMTAB
                self.commands[cmd] = off
            elif kind == 12 and cmd == 0x80000035:  # LC_FILESET_ENTRY
                header, name = struct.unpack_from("<QI", data, off + 16)
                key = data[off + name:data.index(b"\0", off + name)].decode("ascii")
                if key in providers:
                    entries[key] = header
        require(self.segments and (kind != 12 or (providers and entries.keys() == providers)), "Incomplete Mach-O image")
        self.base = min(seg[0] for seg in self.segments)
        self.symbols = {}
        self.names = defaultdict(set)
        # Xcode 16 nm does not enumerate nested filesets. Only read the selected
        # provider tables from the pinned collection and our driver symbols.
        for header in entries.values() if kind == 12 else (0,):
            symtab = dict(load_commands(data, header))[2]
            table, count, strings, size = struct.unpack_from("<4I", data, symtab + 8)
            require(table + 16 * count <= len(data) and strings + size <= len(data), "Bad symbol table")
            for index, flags, addr in struct.iter_unpack("<IB3xQ", data[table:table + 16 * count]):
                if (flags & 0xee) != 0x0e or not index:  # Non-debug N_SECT definitions only
                    continue
                start = strings + index
                symbol = data[start:data.index(b"\0", start, strings + size)].decode("ascii")
                self.symbols[symbol] = addr
                self.names[addr].add(symbol)

    def read(self, address, length):
        for base, start, span in self.segments:
            if base <= address and address + length <= base + span:
                off = start + address - base
                require(off + length <= len(self.data), "Invalid segment")
                return self.data[off:off + length]
        raise ValueError("Missing Mach-O data")

    def bindings(self, *, branches=False):
        # x86_64 external unsigned 64-bit pointers, or 32-bit PC-relative
        # branches for a separate check that no reserved slot is called.
        table, count, strings, size = struct.unpack_from("<4I", self.data, self.commands[2] + 8)
        rel, total = struct.unpack_from("<II", self.data, self.commands[11] + 64)
        require(rel + total * 8 <= len(self.data) and strings + size <= len(self.data), "Bad link tables")
        result = {}
        for address, info in struct.iter_unpack("<II", self.data[rel:rel + total * 8]):
            if info >> 24 != (0x2d if branches else 0x0e):
                continue
            index = info & 0xffffff
            require(index < count and address not in result, "Unexpected external relocation")
            offset, = struct.unpack_from("<I", self.data, table + index * 16)
            start = strings + offset
            end = self.data.find(b"\0", start, strings + size)
            require(end > start, "Missing external name")
            result[address] = self.data[start:end].decode("ascii")
        return result

    def table(self, name, count, exact=True):
        key = str(len(name)) + name
        start = self.symbols["__ZTV" + key]
        if exact:
            end = self.symbols["__ZTVN" + key + "9MetaClassE"]
            require(end - start == (count + 3) * 8 and self.read(end - 8, 8) == bytes(8),
                    f"Unexpected {name} table length")
        require(self.read(start, 16) == bytes(16), "Unexpected C++ table prefix")
        return start + 16, struct.unpack(f"<{count}Q", self.read(start + 16, count * 8))

    def rebase(self, entry):
        # dyld_chained_ptr_64_kernel_cache_rebase, unauthenticated, cache level 0.
        require(entry and not entry & 0x8007ffffc0000000, "Unexpected kernel pointer format")
        return self.base + (entry & 0x3fffffff)

    def family_names(self, entry):
        names = self.names.get(self.rebase(entry))
        require(names, "Missing kernel family method name")
        return names


def check_class_size(kernel, name, expected):
    # The registration constructor passes (name, superclass, sizeof(T))
    # to OSMetaClass. Verify both the referenced name and call target.
    entry = kernel.symbols[f"__ZN{len(name)}{name}9MetaClassC1Ev"]
    code = kernel.read(entry, 33)
    literal = entry + 16 + struct.unpack_from("<i", code, 12)[0]
    actual, delta = struct.unpack_from("<Ixi", code, 24)
    text = name.encode("ascii") + b"\0"
    require(code[23] == 0xb9 and code[28] == 0xe8 and
            entry + 33 + delta == kernel.symbols["__ZN11OSMetaClassC2EPKcPKS_j"] and
            kernel.read(literal, len(text)) == text and actual == expected,
            "Class size or registration mismatch: " + name)


def check_sizes(kernel, driver):
    base = driver.symbols["__ZZN12_GLOBAL__N_114differentClassEvE7classes"]
    for i, name in enumerate(CLASSES):
        pointer, expected = struct.unpack("<QI4x", driver.read(base + 16 * i, 16))
        text = name.encode("ascii") + b"\0"
        require(driver.read(pointer, len(text)) == text, "Driver class name mismatch: " + name)
        check_class_size(kernel, name, expected)


# The base spells IOService* using the C++ substitution for its own
# declaring class. Do not apply that substitution to a subclass's S_.
SERVICE_SIGNATURES = {
    "__ZN9IOService5probeEPS_Pi": "5probeEP9IOServicePi",
    "__ZN9IOService13willTerminateEPS_j": "13willTerminateEP9IOServicej",
    "__ZN9IOService22powerStateWillChangeToEmmPS_": "22powerStateWillChangeToEmmP9IOService",
    "__ZN9IOService21powerStateDidChangeToEmmPS_": "21powerStateDidChangeToEmmP9IOService",
}


def signature(symbol):
    # Compare the encoded method, qualifiers and argument types, ignoring
    # only the declaring class.
    if symbol in SERVICE_SIGNATURES:
        return SERVICE_SIGNATURES[symbol]
    match = re.match(r"__ZN(K?)([0-9]+)", symbol)
    if not match:
        return None
    return match[1] + symbol[match.end() + int(match[2]):]


def match_slot(base, concrete, overrides, imported):
    if imported is not None:
        return not overrides and imported in base and imported != "___cxa_pure_virtual"
    if "___cxa_pure_virtual" in base:
        base = concrete
    return bool(({signature(s) for s in base} & {signature(s) for s in overrides}) - {None, ""})


def check_methods(kernel, driver):
    external = driver.bindings()
    local = inherited = 0
    for family, subclass, fallback, count in TABLES:
        _, original = kernel.table(family, count)
        start, built = driver.table(subclass, count)
        reference = kernel.table(fallback, count, exact=False)[1] if fallback else ()
        for index, value in enumerate(built):
            base = kernel.family_names(original[index])
            concrete = set()
            if "___cxa_pure_virtual" in base and fallback:
                concrete = kernel.family_names(reference[index])
                # The concrete station leaves setMacAddress to its Skywalk implementation.
                if family == "IO80211InfraProtocol" and index == 415:
                    skywalk = kernel.table("AppleBCMWLANSkywalkInterface", count, exact=False)[1]
                    concrete = kernel.family_names(skywalk[index])
            link = external.get(start + index * 8)
            own = {s for s in driver.names.get(value, ()) if re.match(rf"__ZNK?{len(subclass)}{subclass}", s)}
            require(bool(value) == (link is None) and match_slot(base, concrete, own, link),
                    f"Unverified {subclass} virtual method {index}")
            local += int(bool(value))
            inherited += int(not value)
    return local, inherited


MAPPER_CALLBACKS = {
    128: "__ZN9IOService13willTerminateEPS_j",
    257: "__ZN9IOService22powerStateWillChangeToEmmPS_",
    258: "__ZN9IOService21powerStateDidChangeToEmmPS_",
}


def check_mapper_callbacks(driver, *, mapped):
    # A valid inherited method still skips the mapper's invalidation fence.
    require(type(mapped) is bool, "Unknown station mapper policy")
    start, slots = driver.table("MarvellW8897Controller", 463)
    links = driver.bindings()
    for index, inherited in MAPPER_CALLBACKS.items():
        target = slots[index]
        imported = links.get(start + index*8)
        if mapped:
            local = "__ZN22MarvellW8897Controller" + SERVICE_SIGNATURES[inherited]
            match = target and target == driver.symbols.get(local) and imported is None
        else:
            match = not target and imported == inherited
        require(match, f"Wrong station mapper callback {index}")


def check_workers(driver):
    # A valid inherited createWorkLoop can delegate to a threadless Wi-Fi
    # queue. Require local dispatch of both pairs on this exact controller.
    _, slots = driver.table("MarvellW8897Controller", 463)
    for index in (209, 306, 395, 397):
        require(slots[index], f"Missing dedicated worker override at slot {index}")
    require(slots[209] != slots[397], "Network and Wi-Fi getter alias")


def check_binding(driver):
    _, slots = driver.table("OrchardPort", 340)
    for index in (208, 308, 309):
        require(slots[index], f"Missing port binding override at slot {index}")
    require(not slots[270], "Port must keep IONetworkInterface's stored controller")


# Pinned release: test stopping bit, write ESHUTDOWN to EAX, then select
# 32-bit zero when running. Do not accept the older byte-only AL return.
COMMAND_STATUS = bytes.fromhex("554889e58a875804000031c9a801b83a0000000f44c15dc3")


def check_command_status(kernel, driver):
    # Return types are absent from these C++ symbol names. On 24G720 the
    # version getter tests EAX after a Skywalk tail call, not just AL.
    _, station = kernel.table("IO80211InfraProtocol", 655)
    _, reference = kernel.table("AppleBCMWLANCore", 463, exact=False)
    _, controller = driver.table("MarvellW8897Controller", 463)
    relay = "__ZN23IO80211SkywalkInterface19isCommandProhibitedEi"
    example = "__ZN16AppleBCMWLANCore19isCommandProhibitedEi"
    getter = "__Z27apple80211getDRIVER_VERSIONP23IO80211SkywalkInterfaceP23apple80211_version_data"
    command = "__ZN22MarvellW8897Controller19isCommandProhibitedEi"
    require(relay in kernel.family_names(station[408]) and example in kernel.family_names(reference[394])
            and controller[394] == driver.symbols[command], "Unexpected Wi-Fi command dispatch")
    # Pin the reviewed driver-version check, forwarding thunk and status convention.
    for name, length, expected in (
            (getter, 100, "601ba73324ba17fb14456d07a12a129266f99cbe97082b98b323ace1c9ca474c"),
            (relay, 40, "e9fa4055ed0041a39107b3e1f5081e34829f1e7c7e1837da33f1e7728211017a"),
            (example, 352, "3859223ae00373b9f517f30c20e40dc1c309e3b7ee34dc0aefad6a6057d40d75")):
        require(sha256(kernel.read(kernel.symbols[name], length)).hexdigest() == expected,
                "Unreviewed 24G720 Wi-Fi command convention")
    require(driver.read(controller[394], len(COMMAND_STATUS)) == COMMAND_STATUS,
            "Need the audited 32-bit command status, not a Boolean")


STATION_EVENTS = {
    39: "RSSI_CHANGED", 49: "RESET_INTERFACE", 55: "DRIVER_AVAILABLE",
    201: "WCL_SCAN_RESULT", 203: "WCL_DEAUTH_DISSASOC_RECEIVED",
    211: "WCL_AUTH_ASSOC_COMPLETE", 212: "WCL_FIRST_BEACON_EVENT",
    213: "WCL_CONNECT_COMPLETE_EVENT", 214: "WCL_JOIN_ABORT_COMPLETE",
    216: "WCL_LINK_STATUS_IND", 237: "WCL_SCAN_DONE",
}


def check_station_messages(kernel):
    # On this x86_64 collection the event name table is RIP-relative. Resolve
    # it from the audited instruction, not a fixed address or a string search.
    event = kernel.symbols["__ZN11IO80211Glue18sendEventAndFilterEP21postMessageQueueEntry"]
    op, displacement = struct.unpack("<3si", kernel.read(event + 204, 7))
    require(op == b"\x48\x8d\x0d", "Unexpected station event table reference")
    table = event + 211 + displacement
    for number, name in STATION_EVENTS.items():
        entry, = struct.unpack("<Q", kernel.read(table + number * 8, 8))
        address = kernel.rebase(entry)
        expected = ("APPLE80211_M_" + name).encode("ascii") + b"\0"
        require(kernel.read(address, len(expected)) == expected, f"Unexpected Wi-Fi event {number}")

    # Check the actual size operands on both sides of the WCL boundary.
    # These offsets are specific to the collection pinned above.
    board = "ER20bulletinBoardMessage"
    scan = "__ZN14WCLScanManager"
    join = "__ZN14WCLJoinManager"
    getter = "P17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req"
    for symbol, offset, prefix, fmt, size in (
            (scan + "11sendRequestEP14WCLScanRequest", 52, "bf", "<I", 0x1550),
            (scan + "16handleScanResultEPv", 17, "488d56", "B", 64),
            (scan + "20scanDoneEventHandler" + board, 26, "49837e08", "B", 4),
            (join + "23firstBeaconEventHandler" + board, 29, "49837e08", "B", 20),
            (join + "27connectCompleteEventHandler" + board, 26, "48817b08", "<I", 164),
            (join + "29authAssocCompleteEventHandler" + board, 26, "48837b08", "B", 28),
            ("__ZN16WCLConfigManager15handleLqmUpdate" + board, 29, "48817e08", "<I", 336),
            ("__ZL20getWCL_CHANNELS_INFO" + getter, 36, "817a18", "<I", 3206),
            ("__ZL10getHW_ADDR" + getter, 36, "837a18", "B", 12)):
        expected = bytes.fromhex(prefix) + struct.pack(fmt, size)
        require(kernel.read(kernel.symbols[symbol] + offset, len(expected)) == expected,
                f"Unreviewed station message size: {symbol}")

    # The result handler rejects unsigned(length - (max + 1)) <= -(IE cap + 2).
    # Together with the offset above this admits 64..2112 bytes, inclusive.
    handler = kernel.symbols[scan + "22ScanResultEventHandler" + board]
    limit = (bytes.fromhex("48c7c0") + struct.pack("<i", -(64 + 2048 + 1)) +
             bytes.fromhex("48034308483d") + struct.pack("<i", -(2048 + 2)) + b"\x76\x11")
    require(kernel.read(handler + 26, len(limit)) == limit, "Unexpected station scan result limits")
    beacon = kernel.symbols["__ZN16IO80211BSSBeacon20setBeaconDataFromMsgER14BeaconMetaDataPh"]
    require(sha256(kernel.read(beacon, 878)).hexdigest() ==
            "e7308567dffb2836db700dd20e69d5e521d03f9f8f58f275cb3b94706be324be",
            "Unreviewed station beacon fields or flags")
    check_scan_requests(kernel)
    check_join_messages(kernel)


def check_scan_requests(kernel):
    # 24G720: 400 channel slots, then ten 56-byte name slots.
    # The user request, the driver request and the channel response
    # are three different layouts. Pin producer and consumer separately.
    for key, size, digest in (
            ("__ZN18IO80211ScanRequest23getScanRequestForDriverER21apple80211ScanRequestRjRyb",
             1832, "0524e27f8e3a66fb8540e1ea1a84e2c35efebb387aa515e7e1dffaca17536453"),
            ("__ZN23AppleBCMWLANScanAdapter14startEventScanEP21apple80211ScanRequest",
             12236, "5715b70f1715f77e24fe8de1fab3725480249b63c63dcd7fa396e084e80c5a66"),
            ("__ZN18IO80211ScanRequest12getShortSSIDEv",
             16, "51bad485c34b5c0bb5ee0f06efa4e240609db77d6eeba3feab525912b88f47ad"),
            ("__ZN18IO80211ScanManager16validateScanDataEP20apple80211_scan_data",
             164, "7a1fccb0090b9fba4c7383dbf98dcf7d62abad04c1564e8ee6dc6e17db792a85"),
            ("__ZN22WCLDeviceConfiguration19setValidChannelInfoEv",
             746, "25d993d86373e2a35e98621a3cd06a8f2f0602aa828e96798a1d0582b79b5db1"),
            ("__ZN16WCLConfigManager15loadChannelInfoEv",
             394, "aeb46ae64d281d23b080f61c106c71633a32911617c4874054d84199e4b79d59"),
    ):
        require(key in kernel.symbols and sha256(kernel.read(kernel.symbols[key], size)).hexdigest() == digest,
                f"Unreviewed station scan request fields: {key}")


# 24G720: JoinManager needs GET 427 (4 bytes) then SET 368 (6)
# before SET 442. NetManager consumes GET 460 (480), SET 454 (16)
# and SET 502 (2) after the association. These are kernel calls, not
# user-process ioctl buffers. Reject changed sizes, branches or dispatch.
JOIN_PATH = (
    ("__ZN14WCLJoinManager17handleJoinRequestEPv", 1056,
     "7ce36e79a510fa03451940b433a38d5d41dc6c6e002604c35f68cbd036b90423"),
    ("__Z33apple80211getWCL_LOW_LATENCY_INFOP23IO80211SkywalkInterfaceP27apple80211_low_latency_info", 85,
     "97159d8c6f7e9496ef3525bba29791d4eb513a3e806a2da9254f77aa55f484ea"),
    ("__ZN23IO80211SkywalkInterface18setSET_MAC_ADDRESSEP26apple80211_set_mac_address", 104,
     "6a50999f4ac2e9bc0dd1e0d8b1e8620064e5b983d7707b247665851c5b84a724"),
    ("__ZN22IO80211MacAddressAgent13setMacAddressER10ether_addrjb", 690,
     "acd030d1411d2f91e636d0a95edc096f2a10f7d63b4d8f9d4b7c0a6267150937"),
    ("__ZN22IO80211MacAddressAgent16updateMacAddressER10ether_addrjb", 516,
     "46020b3132967f6e05885096fde23f85c07c0f4def436950b4bde2d85c2c585b"),
    ("__ZN23IO80211SkywalkInterface14getSelfMacAddrEv", 44,
     "d813821035620ecfb7d1055cf9c64a0bafc1180d79049e2529f2cdcd1e72e17e"),
    ("__ZN26IOSkywalkEthernetInterface19setLinkLayerAddressEP10ether_addr", 124,
     "fe32cbb24b86771a4cfc37c43bafe5ccad46d5c790a7269120d66e074c6c0387"),
    ("__ZN13WCLNetManager13setCurrentBSSEP12WCLBSSBeaconbR30apple80211_bssid_change_reason", 1370,
     "3b29244109fb4030aa26204775a32d0649b80283356653ec3dc931087055700f"),
    ("__ZN13WCLNetManager15updateLinkStateEbbbj", 262,
     "34fbdf16700391b942a7ea0e6369d1409694b3528a4373989feea159a9f1b468"),
    ("__ZN21IO80211InfraInterface20setLinkStateInternalE16IO80211LinkStatejbj", 1502,
     "42239dcf9acb76263a176f8853dae0e4be55a2f8d5aa6489e4cb0a825e93404b"),
)


def check_join_messages(kernel):
    for method, size, digest in JOIN_PATH:
        require(method in kernel.symbols and
                sha256(kernel.read(kernel.symbols[method], size)).hexdigest() == digest,
                f"Unreviewed station join path: {method}")
    # The 24G720 command is larger than decodeJoin's bounded 716-byte prefix.
    # Pin the producer as well as the length: 536 + 10 * 18 ends at the first
    # byte the driver does not need. Never inspect a user's association data.
    send = kernel.symbols["__ZN14WCLJoinManager27handleSendCandidateToDriverEPv"]
    command = (b"\x41\xb8" + struct.pack("<I", 988) + bytes.fromhex("4889dfbe") +
               struct.pack("<I", 442) + bytes.fromhex("31d24c89f14531c9e8"))
    require(kernel.read(send + 759, len(command)) == command, "Unexpected station join command")
    request = "__ZN14WCLJoinRequest"
    candidates = "P25apple80211AssocCandidates"
    for method, size, digest in (
            ("23fillAssocCandidatesListE" + candidates + "29apple80211_battery_save_modesR14wnmStateInfo_tb",
             1114, "0d78bd43333da636839065c1aefe193ed8456f8de86129975ba0fbfcfaf13cbe"),
            ("18addAssocCandidatesEP16WCLJoinCandidate" + candidates,
             382, "bbafd258972360498734233ac11fb0add79b07122a3cfdbb6fa5a39c901e1a89"),
            ("12trimRsnIeLenEv", 172, "ff754b2c74a154ca2059c35fc1a391325d289283403ba6259940d1f3718325c8")):
        require(sha256(kernel.read(kernel.symbols[request + method], size)).hexdigest() == digest,
                f"Unreviewed station join fields: {method}")


def verify_layout(binary, *, archived=False, mapped=False):
    try:
        kernel = Image(KERNEL, 12)
        driver = Image(binary, 11)
        check_sizes(kernel, driver)
        check_workers(driver)
        check_binding(driver)
        check_mapper_callbacks(driver, mapped=mapped)
        if archived:
            require(sha256(driver.data).hexdigest() == "eee75a034700d274305eed442e342f37fb80189d51280434f87793dea50d1244",
                    "Only binding-5 may be checked as a historical baseline")
        else:
            check_command_status(kernel, driver)
            check_station_messages(kernel)
        return check_methods(kernel, driver)
    except (KeyError, struct.error) as exc:
        raise ValueError("Incomplete native layout records") from exc
