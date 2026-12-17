"""Check the typed 24G720 Wi-Fi peer request paths without issuing an ioctl."""
from hashlib import sha256
import struct

from native_layout import Image, KERNEL, require
from peer_capabilities import REVIEW as CACHE


# Plain 32-byte record, bounded copy-in/out, typed dispatch, controller
# copy helpers, reference infrastructure slot, role dispatch and AWDL init.
METHODS = (
    ("__ZL20setVIRTUAL_IF_CREATEP17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req", 190,
     "7846136f6f8338c72ab86cf65208ebc2aa00be50f430cbaac8fe032e65166333"),
    ("__ZL25setVirtualInterfaceCreateP17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211reqb", 257,
     "c05b8097f5649abc6883ead8e8b43a391628ffcf222e781f6948cfb2ad8ee727"),
    ("__Z30apple80211setVIRTUAL_IF_CREATEP23IO80211SkywalkInterfaceP30apple80211_virt_if_create_data", 85,
     "94c321edbe22c0763ddb62cd7a54d6d14d1fa1b6e914f813cf8a185dfe339e15"),
    ("__ZN17IO80211Controller6copyInEyPvm", 464,
     "7b7656567642f7e9bf1c320b1df3b2cf816480601d98269261401aa768d4881f"),
    ("__ZN17IO80211Controller7copyOutEPKvym", 464,
     "28baf73190ed252d131cc689dfcfaef489f485854cef26fa1b2ca7393e8f4cd8"),
    ("__ZN25AppleBCMWLANInfraProtocol20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data", 28,
     "1dca44fd177d9afea2b74c523d8856b8b1a034334114f272bf33636a52bb3d1f"),
    ("__ZN16AppleBCMWLANCore20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data", 1746,
     "f08659bb7da6033a710a46727ed8e4bb0bf409a322ce838dd5368d13692a8522"),
    ("__ZN16AppleBCMWLANCore19createProxInterfaceEP30apple80211_virt_if_create_data", 634,
     "1a9dc12867acd397d3b2230f9322f0af25e541a7ecef7fa39a302333e00d2d0b"),
    CACHE[7],  # WCL can consume either request before the typed fallback.
)
CREATE = "__ZN12OrchardInfra20setVIRTUAL_IF_CREATEEP30apple80211_virt_if_create_data"
PROHIBITED = CACHE[6][0]
META = "__ZN20IO80211InfraProtocol10gMetaClassE"
CAST = "__ZN15OSMetaClassBase12safeMetaCastEPKS_PK11OSMetaClass"
FACTORY = "__ZN30AppleBCMWLANProximityInterface11withOptionsEP16AppleBCMWLANCoreP10ether_addrPc"

# Method, offset within it, instruction before the relative operand, target.
# 0xe9 is the tail jump, not a second call. Do not infer a buffer size
# from the role number: the typed method gets no caller length.
EDGES = (
    (0, 99, b"\xe8", METHODS[8][0]), (0, 180, b"\xe9", METHODS[2][0]),
    (1, 107, b"\xe8", METHODS[3][0]), (1, 167, b"\xe8", METHODS[8][0]),
    (1, 193, b"\xe8", METHODS[2][0]), (1, 216, b"\xe8", METHODS[4][0]),
    (2, 36, b"\x48\x8d\x35", META), (2, 46, b"\xe8", CAST),
    (3, 353, b"\xe8", "_copyin"), (4, 353, b"\xe8", "_copyout"),
    (6, 745, b"\xe8", METHODS[7][0]), (7, 175, b"\xe8", FACTORY),
)
SLOTS = (
    ("IO80211InfraProtocol", 655, True, {408: PROHIBITED, 546: "___cxa_pure_virtual"}),
    ("AppleBCMWLANInfraProtocol", 655, False, {408: PROHIBITED, 546: METHODS[5][0]}),
    ("AppleBCMWLANCore", 615, False, {614: METHODS[6][0]}),
    ("IO80211Controller", 463, True, {397: "__ZNK17IO80211Controller12getWorkQueueEv"}),
)


def check(kernel):
    try:
        for name, n, pin in METHODS:
            data = kernel.read(kernel.symbols[name], n)
            require(len(data) == n and sha256(data).hexdigest() == pin,
                    "Changed Wi-Fi creation method")
        for method, offset, prefix, target in EDGES:
            at = kernel.symbols[METHODS[method][0]] + offset
            data = kernel.read(at, len(prefix) + 4)
            delta, = struct.unpack("<i", data[len(prefix):])
            require(data.startswith(prefix) and at + len(data) + delta == kernel.symbols[target],
                    "Changed Wi-Fi creation dispatch")
        for cls, count, exact, slots in SLOTS:
            table = kernel.table(cls, count, exact=exact)[1]
            for i, name in slots.items():
                require(kernel.family_names(table[i]) == {name}, "Changed Wi-Fi creation slot")
    except (IndexError, KeyError, struct.error) as exc:
        raise ValueError("Incomplete Wi-Fi creation dispatch") from exc


def check_station(tables):
    infra = tables.get("OrchardInfra", {})
    require(infra.get(408) == (1, PROHIBITED) and infra.get(546) == (15, CREATE),
            "Wrong local peer creation dispatch")


if __name__ == "__main__":
    check(Image(KERNEL, 12))
    print("24G720: 9 methods, 12 relative targets and 6 slots match. No peer request sent.")
