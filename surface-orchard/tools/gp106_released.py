"""Read only the two cached words published after the GP106 lease was released."""
import plistlib
import subprocess
from typing import NamedTuple
from uuid import UUID

from fusion_state import GPU, require
from independent_devices import LIMITS_UUID, LINES_UUID, loaded_once


RELEASED = {
    "CFBundleIdentifier": GPU, "IOClass": "OrchardGP106Qualification", "IOProviderClass": "IOPCIDevice",
    "OrchardBoot0": 0x136000a1, "OrchardBAR0Check": "physical-confirmed",
    "OrchardAperturePolicy": "board-audit-v1", "OrchardApertureState": "GP106-identified",
    "OrchardDomainPolicy": "direct-survey-v1", "OrchardHostMapping": "twelve-direct-and-released",
    "OrchardTrainingMemoryState": "training-memory-prepared-and-released",
    "OrchardTrainingMemoryStatus": 0, "OrchardCapacityState": "init-needed-and-released",
    "OrchardBoardBudget": "one-limits-v1", "OrchardBoardState": "power-observed-and-released",
    "OrchardLayoutPolicy": "state-v13", "OrchardPowerWindow": "drain-v1",
    "OrchardDecodeEnableIssued": True, "OrchardDecodeRestored": True,
    "OrchardPCICommand": 0, "OrchardPCIDState": 0, "OrchardMapperCheck": "private",
}


class Sample(NamedTuple):
    boot: UUID
    entry: int
    words: tuple[int, int]
    lines: bool


def cached(nodes, *, lines=False):
    require(type(nodes) is list and len(nodes) == 1 and type(nodes[0]) is dict,
            "No unique GP106 status publisher")
    node, = nodes
    expected = RELEASED
    if lines:
        expected = dict(RELEASED, OrchardBoardBudget="one-lines-v1", OrchardLayoutPolicy="state-v14")
    require(all(type(node.get(k)) is type(v) and node[k] == v for k, v in expected.items()),
            "Need the released GP106 capacity result. Do not repeat the request.")
    entry = node.get("IORegistryEntryID")
    words = (node.get("OrchardPmuStatus"), node.get("OrchardPmuTrace"))
    require(type(entry) is int and 0 < entry < 1 << 64 and
            all(type(v) is int and 0 < v < 1 << 32 for v in words), "Incomplete GP106 result")
    return entry, words


def snapshot():
    def observe(*args):
        return subprocess.check_output(args, stdin=subprocess.DEVNULL, timeout=15)

    boot = UUID(observe("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip())
    loaded = observe("/usr/bin/kmutil", "showloaded", "--list-only").decode()
    lines = loaded_once(loaded, GPU, "0.1.0", LINES_UUID)
    require(boot.int and observe("/usr/sbin/sysctl", "-n", "kern.osversion").strip() == b"24G720" and
            (lines or loaded_once(loaded, GPU, "0.1.0", LIMITS_UUID)), "No reviewed capacity build on this boot")
    nodes = plistlib.loads(observe("/usr/sbin/ioreg", "-arc", RELEASED["IOClass"], "-d", "1"))
    entry, words = cached(nodes, lines=lines)
    return Sample(boot, entry, words, lines)
