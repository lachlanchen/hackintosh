"""Sample aggregate bytes around the native chooser; never decide delivery."""
from contextlib import contextmanager
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile


def identity():
    import check_airdrop as air
    nodes = air.registry("-c", "MarvellW8897Controller", 6)
    station = air.linked_port(nodes)
    pair = air.peer_identity(nodes)
    if not station or not pair or pair[1] != "OrchardPeerPort":
        return None
    node = nodes[0]
    # A published name alone is not a BSD bind. Restrict this diagnostic
    # to the deferred driver that reports all three successful transitions.
    for key, value in (("OrchardPeerStartHistory", 11), ("OrchardPeerBindHistory", 3),
                       ("OrchardPeerHandoff", 1)):
        if type(node.get(key)) is not int or node[key] != value:
            return None
    claim = air.claimed_history(node)
    if claim is None or node.get("OrchardStationMapper") != "device-v1" or node.get("IOPCIUseDeviceMapper") is not True:
        return None
    joined = join_identity(node)
    return (station, pair, joined, claim) if joined else None


def join_identity(node):
    import check_airdrop as air
    counts = air.join_totals(node, revision="binding-18")
    if (not counts or counts[4] or counts[2] != counts[3] or not counts[7] or
            max(counts[:8]) >= 0xffffffff or counts[8:] not in (("associated", 0), ("latency", 0))):
        return None
    return counts[2], counts[6], counts[7]


def sample(exe):
    try:
        first = identity()
        if not first:
            return None
        raw = subprocess.check_output([exe, first[1][0]], stderr=subprocess.DEVNULL, timeout=4)
        if not re.fullmatch(rb"[1-9][0-9]{0,9} [0-9]{1,20} [0-9]{1,20}\n", raw):
            return None
        index, tx, rx = map(int, raw.split())
        if index <= 0x7fffffff and max(tx, rx) < 1 << 64 and identity() == first:
            return (first, index), tx, rx
    except (OSError, ValueError, plistlib.InvalidFileException, subprocess.SubprocessError):
        pass
    return None


@contextmanager
def meter():
    # A missing counter/helper never prevents the independent return-file check.
    try:
        directory = tempfile.TemporaryDirectory(prefix="orchard-peer-")
    except OSError:
        yield lambda: None
        return
    with directory as folder:
        exe = Path(folder) / "traffic"
        try:
            subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            Path(__file__).with_suffix(".c"), "-o", exe], check=True,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=45)
        except (OSError, subprocess.SubprocessError):
            yield lambda: None
            return
        yield lambda: sample(exe)


def note(leg, first, last):
    if (not first or not last or first[0] != last[0] or
            last[1] < first[1] or last[2] < first[2]):
        print(f"{leg}: no comparable peer-interface counters.")
        return
    print(f"{leg}: macOS counted {last[1]-first[1]} bytes out, {last[2]-first[2]} bytes in "
          "on the Marvell peer interface. Includes other traffic; not proof of delivery.")
