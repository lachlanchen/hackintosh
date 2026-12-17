"""Offline checks for the 24G720 Apple80211 routes used by the peer fixture."""
from hashlib import sha256
from struct import unpack

from native_layout import Image, KERNEL, require
from peer_layout import READERS, WRITERS


# Request number, method suffix, typed payload, internal GET and SET slots.
ROUTES = (
    (94, "VIRTUAL_IF_CREATE", "virt_if_create_data", None, 546),
    (116, "AWDL_SYNC_PARAMS", "awdl_sync_params", 504, 529),
    (117, "AWDL_SYNC_ENABLED", "awdl_sync_enabled", 505, 530),
    (129, "AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE", "awdl_sync_channel_sequence", 509, 535),
    (132, "AWDL_MASTER_CHANNEL", "awdl_master_channel", 511, 536),
    (134, "AWDL_SYNC_STATE", "awdl_sync_state", 512, 537),
    (136, "AWDL_PRESENCE_MODE", "awdl_presence_mode", 514, 539),
)

# In the virtual BSD path, 32/40-byte envelopes are normalized and routed
# through the legacy tables. Gated Skywalk requests take a different branch.
# Pin the selectors as well as the indexed tables. Do not call these methods.
DISPATCH = (
    ("__Z50IO80211InterfaceUserSpaceToKernelApple80211RequestPvP13apple80211reqmRb", 109,
     "c4e37322e245a00a474e9819276acab51e84aa6b84ebeb87b378c36be5d46a76"),
    ("__ZN23IO80211VirtualInterface17processBSDCommandEP7__ifnetjPv", 20,
     "129dc20a03f0751a92227cb746d73d6837890462ff08438164fa58b2f145a452"),
    ("__ZN23IO80211VirtualInterface11handleIoctlEP7__ifnetmPv", 152,
     "6e200aa6f3dc232a5f87817c75f092cc347b36171b777f160239e7e6d5e0e802"),
    ("__ZN23IO80211VirtualInterface16handleIoctlGatedEPvS0_S0_S0_S0_", 378,
     "3cdc3543033a59b9f3beea50dfac052c2a17e0020952ce1bb318ba4e179fa464"),
    ("__ZN23IO80211SkywalkInterface23performGatedCommandIOUCEjPv", 98,
     "1bdf3d5589107650a02eb10255d4dd786bad0da404a5efacaf02bfe65b679fef"),
    ("__Z23apple80211RouteExternalP23IO80211SkywalkInterfacemP13apple80211reqbb", 660,
     "61531e2e704509fdb4653a15dc2a4565865b9a6aec01105df53d24fd9aa2a4c6"),
    ("__ZN18IO80211PeerManager8do_ioctlEjjPvb", 156,
     "599eb7c7fee6963a3066168a6255fe3eb431feff6a57af6e4e2e1086d956b7f4"),
    ("__Z23apple80211RouteInternaljiP23IO80211SkywalkInterfacePv", 608,
     "928061290d32115f97e8caaee224887ad92eb94b84974af073371c1213d166eb"),
)


# Request 151 carries an indirect payload, unlike every timing pair. Pin
# both ends of the reviewed internal route, including the unused getter.
TEMPLATE_METHODS = (
    ("__ZN30AppleBCMWLANProximityInterface27setAWDL_SYNC_FRAME_TEMPLATEEP35apple80211_awdl_sync_frame_template", 306,
     "29728ac75bb91b2205e4bb98bd3712d7bf08148e1535e902f238c914c42a5624"),
    ("__Z37apple80211getAWDL_SYNC_FRAME_TEMPLATEP23IO80211SkywalkInterfaceP35apple80211_awdl_sync_frame_template", 11,
     "9e4580f0175946d7624b2451e6ffda84a93e91e3e2d852d7a2c7998ee2d78576"),
    ("__Z37apple80211setAWDL_SYNC_FRAME_TEMPLATEP23IO80211SkywalkInterfaceP35apple80211_awdl_sync_frame_template", 85,
     "e4568d3541e47ae9750d2584c0d849a117ff2fd6b6898806dfd6ccc92a600d75"),
    ("__ZN22IO80211AWDLPeerManager23updateSyncFrameTemplateEb", 1120,
     "59e63e7105e41978cec379ee00e3f99a407db1a83e9192b3d46abecbdb534565"),
    ("__ZN22IO80211AWDLPeerManager24setAwdlSyncFrameTemplateEP35apple80211_awdl_sync_frame_template", 8,
     "5b1ee01dedea0fcb3ecce46b2207fda587d289c2e69a0afdb9d54f2595762f2e"),
)


def targets(number, suffix, record, operation):
    if operation == "get" and number == 94:
        return None, None, None
    ext = operation + suffix
    core = "apple80211" + ext
    payload = "apple80211_" + record
    legacy = ("__ZL25setVirtualInterfaceCreateP17IO80211ControllerP23IO80211SkywalkInterface"
              "P13apple80211reqb" if number == 94 else None)
    return (f"__ZL{len(ext)}{ext}P17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req",
            f"__Z{len(core)}{core}P23IO80211SkywalkInterfaceP{len(payload)}{payload}", legacy)


def check_entry(kernel, table, number, expected):
    require(table in kernel.symbols, f"Missing {table}")
    entry, = unpack("<Q", kernel.read(kernel.symbols[table] + 8 * (number - 1), 8))
    if expected is None:
        require(not entry, f"Unexpected {table} handler {number}")
    else:
        require(entry and expected in kernel.family_names(entry), f"Wrong {table} handler {number}")


def check_thunk(code, number, slot):
    # The reviewed internal handlers check the specific command before
    # casting the interface, then tail-call a typed operation. This does
    # not establish the length or direction of any live pointer.
    require(len(code) == 85 and code[16:21] == b"\xbe" + number.to_bytes(4, "little")
            and code[21:27] == bytes.fromhex("ff90c00c0000")
            and code[59:66] == bytes.fromhex("488b80") + (8 * slot).to_bytes(4, "little"),
            f"Unexpected internal dispatch for request {number} slot {slot}")


INDICATION_METHODS = (
    ("__Z29apple80211getAWDL_OOB_REQUESTP23IO80211SkywalkInterfaceP27apple80211_awdl_oob_request", 11,
     "9e4580f0175946d7624b2451e6ffda84a93e91e3e2d852d7a2c7998ee2d78576"),
    ("__Z29apple80211setAWDL_OOB_REQUESTP23IO80211SkywalkInterfaceP27apple80211_awdl_oob_request", 85,
     "8fb4ac3ce280f7333fc5e4600d784cc6806d137d840528234ca3cb0a76d65a70"),
    ("__Z34apple80211getAWDL_OOB_AUTO_REQUESTP23IO80211SkywalkInterfaceP27apple80211_awdl_oob_request", 11,
     "9e4580f0175946d7624b2451e6ffda84a93e91e3e2d852d7a2c7998ee2d78576"),
    ("__Z34apple80211setAWDL_OOB_AUTO_REQUESTP23IO80211SkywalkInterfaceP27apple80211_awdl_oob_request", 85,
     "9360aa21f370b0c6b7f54dadc73997f12d5cabc5f6b65b4f124623f4fa58220b"),
    ("__ZN22IO80211AWDLPeerManager13sendUnicastMIEP15IO80211AWDLPeerjjPh", 1130,
     "c660b00b09ae31c4f20f0c8773a26ce5fb12ca16c4ba1c53ddc0de36ae069318"),
    ("__ZN22IO80211AWDLPeerManager17setAwdlOOBRequestEP27apple80211_awdl_oob_request", 8,
     "5b1ee01dedea0fcb3ecce46b2207fda587d289c2e69a0afdb9d54f2595762f2e"),
    ("__ZN22IO80211AWDLPeerManager22updatePrimaryPayloadMIE23MIPayloadUpdateReason_tbb", 830,
     "147b6d3bec936ef511d9331f866d7456562c0d5e6b6c293de40bceee50bb5c1d"),
    ("__ZN22IO80211AWDLPeerManager29buildMasterIndicationTemplateEPhjbjjbS0_P15IO80211AWDLPeer", 1788,
     "89f5d372b299774753fddafadc1a2ce70107feb052e2daf6791d42c783249888"),
    ("__ZN30AppleBCMWLANProximityInterface19setAWDL_OOB_REQUESTEP27apple80211_awdl_oob_request", 1376,
     "26caefe9cabeb846a96378b99d3bdb0a816433a6e630ad5a9683fc7bd31598fb"),
    ("__ZN30AppleBCMWLANProximityInterface24setAWDL_OOB_AUTO_REQUESTEP27apple80211_awdl_oob_request", 328,
     "e1d87ade7f06640f343f138aa383cbdfbc93c4b20462deef6eb1c7d444029c8c"),
)
INDIRECT = (
    (149, "AWDL_OOB_REQUEST", "awdl_oob_request", 541),
    (151, "AWDL_SYNC_FRAME_TEMPLATE", "awdl_sync_frame_template", 542),
    (225, "AWDL_OOB_AUTO_REQUEST", "awdl_oob_request", 550),
)


def check_indirect(kernel, number, suffix, record, slot):
    setter = targets(number, suffix, record, "set")[1]
    for action in ("Get", "Set"):
        check_entry(kernel, f"__ZL16g{action}HandlerTable", number, None)
        check_entry(kernel, f"_g{action}HandlerTableLegacy", number, None)
        check_entry(kernel, f"__ZL24gInternal{action}HandlerTable", number,
                    setter if action == "Set" else None)
    require(setter in kernel.symbols, "Missing internal template setter")
    check_thunk(kernel.read(kernel.symbols[setter], 85), number, slot)


def verify_dispatch(kernel):
    for name, size, digest in DISPATCH + TEMPLATE_METHODS + INDICATION_METHODS:
        require(name in kernel.symbols and sha256(kernel.read(kernel.symbols[name], size)).hexdigest() == digest,
                "Unreviewed Wi-Fi dispatch: " + name)
    for indirect in INDIRECT:
        check_indirect(kernel, *indirect)
    digest = sha256()
    for operation, slots in (("get", READERS), ("set", WRITERS)):
        action = operation.title()
        tables = (f"__ZL16g{action}HandlerTable", f"__ZL24gInternal{action}HandlerTable",
                  f"_g{action}HandlerTableLegacy")
        timing = set()
        for number, suffix, record, reader, writer in ROUTES:
            expected = targets(number, suffix, record, operation)
            for table, name in zip(tables, expected):
                check_entry(kernel, table, number, name)
            slot = reader if operation == "get" else writer
            if slot is None:
                continue
            if number != 94:
                timing.add(slot)
            code = kernel.read(kernel.symbols[expected[1]], 85)
            check_thunk(code, number, slot)
            digest.update(code)
        require(timing == slots, "Mismatch between Apple timing dispatch and peer slots")
    require(digest.hexdigest() == "25d9bf268089b71e725e12a36a9cdc5338feabfa26a1e82fa6f0bb4184c31d40",
            "Recheck typed peer handlers")


if __name__ == "__main__":
    verify_dispatch(Image(KERNEL, 12))
    print("Peer routing: 60 table entries and 16 typed operations. No IOCTL or interface request.")
