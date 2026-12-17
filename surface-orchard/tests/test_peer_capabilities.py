from hashlib import sha256
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import peer_capabilities as caps


class PeerCapabilitiesTests(unittest.TestCase):
    def setUp(self):
        self.image = bytearray(1024*len(caps.REVIEW))
        self.symbols = {name: 1024*i for i, (name, _, _) in enumerate(caps.REVIEW)}
        for src, pos, dst in caps.CALLS:
            struct.pack_into("<Bi", self.image, 1024*src+pos, 0xe8, 1024*(dst-src)-pos-5)
        self.tables = {
            "IO80211InfraProtocol": dict(caps.SKYWALK),
            "IO80211Controller": {410: "___cxa_pure_virtual"},
            "AppleBCMWLANCore": {410: "__ZN16AppleBCMWLANCore"+caps.GET},
        }
        self.kernel = SimpleNamespace(
            symbols=self.symbols, table=lambda cls, count, exact=True: (0, self.tables[cls]),
            family_names=lambda slot: {slot}, read=lambda offset, n: self.image[offset:offset+n])

    def pins(self):
        return patch.object(caps, "REVIEW", [(name, n, sha256(self.image[i*1024:i*1024+n]).hexdigest())
                                             for i, (name, n, _) in enumerate(caps.REVIEW)])

    def test_bodies_and_relative_calls(self):
        with self.pins():
            caps.check(self.kernel)
            for offset in self.symbols.values():
                self.image[offset] ^= 1
                self.assertRaises(ValueError, caps.check, self.kernel)
                self.image[offset] ^= 1
            with patch.dict(self.symbols, clear=True):
                self.assertRaises(ValueError, caps.check, self.kernel)
        for src, pos, _ in caps.CALLS:
            for offset in (1024*src+pos, 1024*src+pos+1):
                self.image[offset] ^= 1
                with self.pins():
                    self.assertRaises(ValueError, caps.check, self.kernel)
                self.image[offset] ^= 1

    def test_virtual_getter_and_base(self):
        with self.pins():
            for table in self.tables.values():
                for i in table:
                    with patch.dict(table, {i: "unexpected"}):
                        self.assertRaises(ValueError, caps.check, self.kernel)
        station = {"OrchardInfra": {i: (1, name) for i, name in caps.SKYWALK},
                   "MarvellW8897Controller": {410: (15, "__ZN22MarvellW8897Controller"+caps.GET)}}
        caps.check_station(station)
        for table in station.values():
            for i, (kind, name) in table.items():
                for wrong in ((kind ^ 1, name), (kind, name+"x")):
                    with patch.dict(table, {i: wrong}):
                        self.assertRaises(ValueError, caps.check_station, station)
        self.assertRaises(ValueError, caps.check_station, {})


if __name__ == "__main__":
    unittest.main()
