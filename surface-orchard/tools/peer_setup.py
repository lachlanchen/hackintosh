"""Check the exact 24G720 pre-sync controller APIs. Never submit a request."""
from hashlib import sha256
import json
import re

from native_layout import require
from peer_dispatch import check_entry, check_thunk, targets


# Command, direction, selector, record, bytes, vtable slot, internal
# thunk hash, external envelope bytes, compare offset and envelope hash.
# 341 is internal-only: require the typed consumer of the fifth byte.
ROUTES = (
    (122, "get", "ELECTION_ID", "election_id", 8, 507,
     "7efbbd1871853754568e65b0a090dfe286c462f0116fe3eb024aff478fc977bb",
     98, 11, "952861b23710d41128a800ee78bb1d7ca52efce8664d4d2e08de88172ad29d47"),
    (122, "set", "ELECTION_ID", "election_id", 8, 532,
     "32ae2af190c0c18096a90fd797252155d4b354057804bd162005080fc2d7acd3",
     98, 11, "ff1fd710702019d737bb3bdbbd2586f88f93d3093c4bc8e76a23d0b386bd9c39"),
    (125, "set", "BSSID", "bssid", 16, 533,
     "41c0427ad9e9d52cc22b66e3f9ce32ffc7d2404ea6b8d0646815284498ef7bf3",
     98, 11, "041c63c6022065d3664383132e6b68d70a018f992dea94b6d9f48c6895a2325e"),
    (126, "get", "ELECTION_METRIC", "election_metric", 12, 508,
     "0481831d38213f87fe099975cd6e08998d701dbb1924c87b7d29f6019dc6a960",
     98, 11, "fb1c61ec1e765fb0d4f3ac5c02157d32553e7636409a06fd0781ca37366a03be"),
    (126, "set", "ELECTION_METRIC", "election_metric", 12, 534,
     "5ff5f1721bbeeb0b3580aff7c72d931b5784c017a50a0a55590c0c0fceb0dc02",
     98, 11, "ae930db27da4f62d66f88e6ef99391ee3f859695ed4fae6b60dbca444352d35f"),
    (135, "get", "ELECTION_RSSI_THRESHOLDS", "election_rssi_thresholds", 20, 513,
     "46c175798860b10f860ec28e6b6748cf068613808e31d0f5d6b56352052a0e7b",
     111, 11, "15e2018ce3fbe51196e940d2f4984a9a76212c7c428a04d781f490142d53de72"),
    (135, "set", "ELECTION_RSSI_THRESHOLDS", "election_rssi_thresholds", 20, 538,
     "5370beec4d2eb33d47fd6ea1bc882b70cab7d32cb5493abbbba669b25d819eeb",
     98, 11, "1ee9546ad9538f7514fed3f62d62f4eb8b8afe934d5a1f28b9f4886497e852af"),
    (208, "get", "AF_TX_MODE", "af_tx_mode", 8, 518,
     "b27da58eab0224ab4d169e6eb35f4f6137ee3ae394d0d1662f7ad92d584ff611",
     98, 11, "6ba09aec5f1f6362131a0dfe5cea69218a675b66efb6663102d4d54bbc362c62"),
    (208, "set", "AF_TX_MODE", "af_tx_mode", 8, 546,
     "e8a94ec9306c4dbfd243b8267256401a5c45e96b4f508f4f1c62f06f76e9c440",
     98, 11, "022dbbb43421345a39700b2a426d7435a1c32a8c914c3780e232b9ec13a2bffa"),
    (213, "get", "MIN_RATE", "min_rate", 8, 519,
     "157dd48478e5d78509174871c2f02b83a516422be38e318d56c8cc5c0b808e9e",
     98, 5, "7941906bbfba79332166cb2ea5fb30d7a0f0df7af3dbe774ebe879d39cd546fb"),
    (213, "set", "MIN_RATE", "min_rate", 8, 547,
     "6f7b153abc7e08594f240f2290071a4c949ceecc78ae7da09b2e1c0c83ace0e7",
     98, 11, "a1cdbb94bb5115aea36d0b33bb0126ee0614dbc1ccf3585bce46cf84e27e4fd9"),
    (341, "get", "AF_SECONDARY_PAYLOAD_CAPABILITIES", "cap", 5, 525,
     "6653119506a3444f7b1e43a6c65d596fe621c167e99498ee54ead7217ab99aff",
     0, 0, None),
)
METHODS = (
    ("__ZN22IO80211AWDLPeerManager12setAwdlBssidEP21apple80211_awdl_bssid", 258,
     "3fd2d06bd1c6de6220a364e8ed5a6df1892b5df0cc70cc0f30ca9812f5c886c3"),
    ("__ZN22IO80211AWDLPeerManager14setAwdlMinRateEP24apple80211_awdl_min_rate", 206,
     "4eb38203da57eba302a3fd76b69034cab4d23a805590a672d743261825ca3823"),
    ("__ZN22IO80211AWDLPeerManager17setAwdlElectionIdEP27apple80211_awdl_election_id", 172,
     "cde0cbf9d0db6c636fa0cc594fd31300b5529b386118f5cfccc8da29a7618064"),
    ("__ZN22IO80211AWDLPeerManager20initParamsToDefaultsEv", 2464,
     "e45a84d77aa39e916c2389184144568b621da790ef9f29cb71c214c2b3f98adf"),
    ("__ZN22IO80211AWDLPeerManager21setAwdlElectionMetricEP31apple80211_awdl_election_metric", 420,
     "6cc1118298d89a1f0f36a21c3becb8c4300df06b0f5ef243f7c437a2a42113c6"),
    ("__ZN22IO80211AWDLPeerManager29setAwdlElectionRssiThresholdsEP40apple80211_awdl_election_rssi_thresholds", 194,
     "90dbb072d2fd73452cc7330280ab0143298a1845c104b9607873e0c0620548f1"),
    ("__ZN22IO80211AWDLPeerManager9configureEv", 3552,
     "f6e3507ebd8d9f6ad937d1e1e6d61a88a0c18246a3f8a05754113681481f9abc"),
    ("__ZN30AppleBCMWLANProximityInterface16setAWDL_MIN_RATEEP24apple80211_awdl_min_rate", 324,
     "245abd6a91586be828c84603bff5878acaec9352425d87b2bbe650550d86ce0b"),
    ("__ZN30AppleBCMWLANProximityInterface19setAWDL_ELECTION_IDEP27apple80211_awdl_election_id", 674,
     "3ba6cb595c4a8da63174ec3116d7ca46b74aa326e4161abbaa9bf03b8342edf2"),
    ("__ZN30AppleBCMWLANProximityInterface23getAWDL_ELECTION_METRICEP31apple80211_awdl_election_metric", 234,
     "2fa0b53564b871143380f82aef01a3d7fee2b17152dfe8ed2c770885a1820db7"),
    ("__ZN30AppleBCMWLANProximityInterface32setAWDL_ELECTION_RSSI_THRESHOLDSEP40apple80211_awdl_election_rssi_thresholds", 378,
     "650c0939711ea9f092044f5a989a19e69add93b33201216ec9838d335b5f5747"),
    ("__ZN30AppleBCMWLANProximityInterface13setAWDL_BSSIDEP21apple80211_awdl_bssid", 4808,
     "151c9493236e5f5e0b9e0543e686ba0a8681b169f6a3b7ad5c708751489661d4"),
    ("__ZN22IO80211AWDLPeerManager15getAwdlAfTxModeEP26apple80211_awdl_af_tx_mode", 236,
     "23d44314b6f64242f99303ac8971b7985dc61435c7e217b8392dd0f1f9989f14"),
    ("__ZN22IO80211AWDLPeerManager15setAwdlAfTxModeEP26apple80211_awdl_af_tx_mode", 178,
     "d9e4668ee631b028cb549ee50dbb9bb5c594f23e72957b8f72c073b47e21f1ab"),
    ("__ZN30AppleBCMWLANProximityInterface41getAWDL_AF_SECONDARY_PAYLOAD_CAPABILITIESEP19apple80211_awdl_cap", 742,
     "4432aceb9d93a20a85495154e1a113a953f56f21abc9b9c45e52eac9f6740a85"),
    ("__ZN18IO80211PeerManager14ioctl_internalEP18ioctl_internal_req", 98,
     "61755595303365fb381c3de2cd66d29da67d9e366c173c44f667a12d7ccb6d25"),
)
HANDLERS = frozenset(op+"AWDL_"+key for _, op, key, *_ in ROUTES)
SDK_SHA256 = "e6a0d84473143b669c9b476f3f14cd4dbfca4d6bb86cdb68a1d1666999fef097"


def verify_intent(kernel):
    # Both manager paths configure before enabling. In particular, the
    # state path issues a temporary disable (117), state (134), enable
    # (117). Neither the first SET nor the temporary disable is demand.
    methods = (
        ("18setAwdlSyncEnabledEP28apple80211_awdl_sync_enabled", 966,
         "e6e7a84fe7bf29a31a3868cc82b1c1615bb1724f315363313c6610ac1d1ccd07", ((571, 582, 117),)),
        ("16setAwdlSyncStateEP26apple80211_awdl_sync_state", 976,
         "050d27ad1f1c554ffaad158a71d8c5fa2cdbc07747604db3b921b357084c22ba",
         ((279, 287, 117), (402, 413, 134), (656, 667, 117))),
    )
    dispatch = kernel.symbols.get("__ZN18IO80211PeerManager8do_ioctlEjjPvb")
    for suffix, n, digest, calls in methods:
        source = kernel.symbols.get("__ZN22IO80211AWDLPeerManager"+suffix)
        require(source and dispatch, "Missing Apple activation manager")
        body = kernel.read(source, n)
        require(sha256(body).hexdigest() == digest, "Review Apple peer activation order")
        for move, call, request in calls:
            displacement = int.from_bytes(body[call+1:call+5], "little", signed=True)
            require(body[move:move+5] == b"\xba"+request.to_bytes(4, "little") and
                    body[call] == 0xe8 and source+call+5+displacement == dispatch,
                    "Changed Apple peer activation dispatch")


def verify(kernel):
    for name, n, digest in METHODS:
        require(name in kernel.symbols and sha256(kernel.read(kernel.symbols[name], n)).hexdigest() == digest,
                "Unreviewed Apple discovery setup or field layout")
    for num, op, key, payload, size, slot, inner, n, offset, outer in ROUTES:
        ext, internal, _ = targets(num, "AWDL_"+key, "awdl_"+payload, op)
        action = op.title()
        check_entry(kernel, "__ZL16g"+action+"HandlerTable", num, ext if outer else None)
        check_entry(kernel, "_g"+action+"HandlerTableLegacy", num, None)
        check_entry(kernel, "__ZL24gInternal"+action+"HandlerTable", num, internal)
        thunk = kernel.read(kernel.symbols[internal], 85)
        check_thunk(thunk, num, slot)
        require(sha256(thunk).hexdigest() == inner, f"Changed {op} peer setup route {num}")
        if outer:
            body = kernel.read(kernel.symbols[ext], n)
            require(body[offset:offset+4] == bytes((0x83, 0x7a, 0x18, size)) and sha256(body).hexdigest() == outer,
                    f"Changed {op} peer setup length {num}")


def records(source, tmp):
    """Replace only the mismatched pointer-free records in the private build.
    The pinned upstream SDK and all station-only builds remain untouched.
    """
    sdk = source / "wcl/include/Airport/apple80211_ioctl.h"
    data = sdk.read_bytes()
    require(sdk.resolve(strict=True) == sdk and sha256(data).hexdigest() == SDK_SHA256,
            "Unreviewed original Apple80211 header")
    for index, name in enumerate(("election_metric", "election_rssi_thresholds", "af_tx_mode",
                                  "min_rate", "sync_state", "sync_params")):
        pattern = rb"struct apple80211_awdl_" + name.encode() + rb"\s*\{[^{}]*\} __attribute__\(\(packed\)\);"
        data, count = re.subn(pattern, b'#include "PeerSetupRecords.h"' if not index else b'', data)
        require(count == 1, f"Missing or duplicate {name} declaration")
    overlay, header = tmp / "peer-vfs.json", tmp / "peer-apple80211.h"
    with header.open("xb") as out:
        out.write(data)
    with overlay.open("x") as out:
        json.dump({"version": 0, "use-external-names": False, "roots": [
            {"type": "file", "name": str(sdk), "external-contents": str(header)}]}, out)
    return ["-ivfsoverlay", overlay]
