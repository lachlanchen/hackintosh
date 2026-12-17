from hashlib import sha256
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import peer_events as events


class PeerEventsTests(unittest.TestCase):
    def setUp(self):
        self.entries = {s: i for i, (s, _, _) in enumerate(events.REVIEW)}
        self.data = [bytearray(n) for _, n, _ in events.REVIEW]
        struct.pack_into("<3i", self.data[3], 10692, *(offset-10692 for offset in (2169, 2111, 2227)))
        self.tables = {}
        for cls, count, slots in events.SLOTS:
            table = [None]*count
            for i, idx in slots:
                table[i] = events.REVIEW[idx][0]
            self.tables[cls] = table
        self.kernel = SimpleNamespace(symbols=self.entries, table=lambda name, n: (0, self.tables[name]),
                                      family_names=lambda name: {name}, read=lambda idx, n: self.data[idx])
        pins = [(name, n, sha256(self.data[i]).hexdigest()) for i, (name, n, _) in enumerate(events.REVIEW)]
        patched = patch.object(events, "REVIEW", pins)
        patched.start()
        self.addCleanup(patched.stop)

    def test_both_virtual_calls_and_manager(self):
        events.check(self.kernel)
        for cls, _, slots in events.SLOTS:
            for i, _ in slots:
                saved = self.tables[cls][i]
                self.tables[cls][i] = None
                self.assertRaises(ValueError, events.check, self.kernel)
                self.tables[cls][i] = saved
        with patch.dict(self.entries, clear=True):
            self.assertRaises(ValueError, events.check, self.kernel)

    def test_every_consumer_and_switch_target(self):
        for body in self.data:
            body[-1] ^= 1
            self.assertRaises(ValueError, events.check, self.kernel)
            body[-1] ^= 1
        for pos in (10692, 10696, 10700):
            self.data[3][pos] ^= 1
            self.assertRaises(ValueError, events.dispatch, self.data[3])
            self.data[3][pos] ^= 1
        self.assertRaises(ValueError, events.dispatch, self.data[3][:-1])
        events.check(self.kernel)


if __name__ == "__main__":
    unittest.main()
