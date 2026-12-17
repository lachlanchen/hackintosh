"""Review only the installed 24G720 availability-window ABI, without posting a message."""
from hashlib import sha256
import struct

from native_layout import Image, KERNEL, require

# IO80211VirtualInterface -> Skywalk -> IO80211AWDLPeerManager. Re-review
# the record consumers as well as the entry points on a different build.
REVIEW = (
    ("__ZN23IO80211VirtualInterface11postMessageEjPvmb", 484,
     "f2197e64c4c54d85416f11635b8eef93d1afd4a80976d7cbe807a0cc6a6cb68f"),
    ("__ZN23IO80211SkywalkInterface20reportDataPathEventsEjPvmb", 150,
     "8e1ed805563edb7e680edffda7e7492c6a8286112658dedcb608df4f6d881c5f"),
    ("__ZN23IO80211SkywalkInterface25reportDataPathEventsGatedEPvS0_S0_S0_S0_", 170,
     "dac660b3445ba78a61cc7b0066c5c6e190ed042071fd9de7021c2cd8b820b111"),
    ("__ZN22IO80211AWDLPeerManager20reportDataPathEventsEjPvm", 11020,
     "8d8890c22b83928d3e959a76f056f172a464d69af25283920f88c112f1b29063"),
    ("__ZN22IO80211AWDLPeerManager15monitorTimelineEP36apple80211_availability_window_start", 2390,
     "7b9e6eacbe64bb6abfa6c4bcdafb19a9af71e5535cf121a7ec34e4596170117c"),
    ("__ZN22IO80211AWDLPeerManager20getAwStartFwTimeUsecEv", 18,
     "bff59d592790c98fc2ab7de7b8b29e679487b202fd416f6b8543bc31deb62b20"),
    ("__ZN22IO80211AWDLPeerManager8logAWEndEP45apple80211_availability_window_extensions_end", 762,
     "1cf561e322695e7962d78746202baba9c12976f0b2b9f551980c4582c2aaf910"),
    ("__ZN22IO80211AWDLPeerManager16sanityCheckAWEndEv", 338,
     "f72dbe2b4b90197fb33a7c9915c7df915c1ee7452d838bb40e7bd8961071f999"),
    ("__ZN22IO80211AWDLPeerManager18sanityCheckAWStartEv", 2768,
     "ac13c6b6179fa6c55ebae8c9e03972fd24df798211fe4cc7bfd60ba67bdae4c8"),
    ("__ZN22IO80211AWDLPeerManager10logAWStartEP36apple80211_availability_window_start", 1692,
     "ddbeac8cc80e4f35ffeddc6508daa7bdd5e13ded849c438b1b96015a76a826c5"),
)
SLOTS = (("IO80211AWDLProtocol", 563, ((354, 0), (355, 1))),
         ("IO80211AWDLPeerManager", 98, ((81, 3),)))


def dispatch(body):
    # 24G720 indexes a relative switch table by (event - 41). Follow
    # all three entries, including the extension that we don't implement.
    table = 10692
    require(len(body) == REVIEW[3][1], "Unexpected Apple peer event dispatcher length")
    targets = tuple(table + d for d in struct.unpack_from("<3i", body, table))
    require(targets == (2169, 2111, 2227), "Unexpected Apple window events")


def check(kernel):
    try:
        for family, count, expected in SLOTS:
            _, slots = kernel.table(family, count)
            for index, entry in expected:
                require(kernel.family_names(slots[index]) == {REVIEW[entry][0]},
                        "Changed Apple window message slot")
        for i, (symbol, length, pin) in enumerate(REVIEW):
            body = kernel.read(kernel.symbols[symbol], length)
            if i == 3:
                dispatch(body)
            require(sha256(body).hexdigest() == pin, "Recheck the Apple window record layout")
    except (IndexError, KeyError, struct.error) as exc:
        raise ValueError("Incomplete Apple window event path") from exc


if __name__ == "__main__":
    check(Image(KERNEL, 12))
    print("24G720: 3 window message slots, 10 consumers and event cases 41/42/43 match. No event sent.")
