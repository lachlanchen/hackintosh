"""Verify the 24G720 card-capability cache ABI offline. No driver activation."""
from hashlib import sha256
import struct

from native_layout import Image, KERNEL, require


# Named functions only. The loader tries WCL first; checking only its
# alternate path would miss a change in how the actual getter is chosen.
REVIEW = (
    ("__ZN17IO80211Controller20loadCardCapabilitiesEP23IO80211SkywalkInterface", 176,
     "a6a7e38022446f6910a61e072c9eec6e526577076dda0ebe0f8720136a3806e5"),
    ("__ZN17IO80211Controller21isCardCapabilitiesSetE26apple80211_card_capability", 44,
     "9d71a99570e2c77db4d17751acef997252e8cd38e6cf67720e60872d0b51da69"),
    ("__Z30apple80211getCARD_CAPABILITIESP23IO80211SkywalkInterfaceP26apple80211_capability_data", 100,
     "ea3fae4fc79dc709f66d8ba8d124f2ba2ad57fff2405ed45ca8909a2702bcd4c"),
    ("__ZL19setOS_FEATURE_FLAGSP17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req", 237,
     "19c9bab2996eebabe7b6bb2b9d4c1397fec3b144eaeb24931849a91488a76bc9"),
    ("__ZN21IO80211InfraInterface14resetInterfaceEPvm", 364,
     "de938f465373b57c98cda1884854ebdf88270afa6d6c47f0c4f455033347fa8e"),
    ("__ZN23IO80211SkywalkInterface13getControllerEv", 18,
     "b793e2958438e3706b1e1a5bd4e68b2c0564f417576e598d5180c7687c3a5c44"),
    ("__ZN23IO80211SkywalkInterface19isCommandProhibitedEi", 40,
     "e9fa4055ed0041a39107b3e1f5081e34829f1e7c7e1837da33f1e7728211017a"),
    ("__ZN11IO80211Glue13sendIOUCToWclEjjPvmRb", 798,
     "cc0f23f9fe76b499988970f4a81848231e6917fc1fedebb43412314c434b000a"),
)
CACHE_LINK = {REVIEW[0][0], REVIEW[1][0]}
CALLS = ((0, 91, 7), (0, 124, 2), (3, 185, 0), (4, 126, 0))
SKYWALK = ((373, REVIEW[5][0]), (408, REVIEW[6][0]))
GET = "20getCARD_CAPABILITIESEP23IO80211SkywalkInterfaceP26apple80211_capability_data"


def check(kernel):
    try:
        for name, length, pin in REVIEW:
            body = kernel.read(kernel.symbols[name], length)
            require(len(body) == length and sha256(body).hexdigest() == pin,
                    "Recheck the Apple card capability cache path")
        for caller, offset, target in CALLS:
            src = kernel.symbols[REVIEW[caller][0]] + offset
            opcode, delta = struct.unpack("<Bi", kernel.read(src, 5))
            require(opcode == 0xe8 and src + 5 + delta == kernel.symbols[REVIEW[target][0]],
                    "Card capability call target changed")
        infra = kernel.table("IO80211InfraProtocol", 655)[1]
        for index, name in SKYWALK:
            require(kernel.family_names(infra[index]) == {name}, "Card capability interface slot changed")
        base = kernel.table("IO80211Controller", 463)[1]
        reference = kernel.table("AppleBCMWLANCore", 463, exact=False)[1]
        require(kernel.family_names(base[410]) == {"___cxa_pure_virtual"} and
                kernel.family_names(reference[410]) == {"__ZN16AppleBCMWLANCore" + GET},
                "Apple card capability getter changed")
    except (IndexError, KeyError, struct.error) as exc:
        raise ValueError("Incomplete Apple card capability path") from exc


def check_station(tables):
    controller = tables.get("MarvellW8897Controller", {})
    infra = tables.get("OrchardInfra", {})
    require(controller.get(410) == (15, "__ZN22MarvellW8897Controller" + GET) and
            all(infra.get(i) == (1, name) for i, name in SKYWALK),
            "Unexpected station capability getter or interface")


if __name__ == "__main__":
    check(Image(KERNEL, 12))
    print("24G720: 8 capability methods, 4 calls, 3 dispatch slots match. No requests sent.")
