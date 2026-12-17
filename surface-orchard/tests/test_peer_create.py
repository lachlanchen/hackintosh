from hashlib import sha256
from pathlib import Path
import struct
import sys
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import peer_create as create


class CreationTests(unittest.TestCase):
    def setUp(self):
        self.data = bytearray(2048 * len(create.METHODS))
        self.symbols = {name: 2048*i for i, (name, _, _) in enumerate(create.METHODS)}
        for method, pos, op, target in create.EDGES:
            addr = self.symbols.setdefault(target, 2048 * len(self.symbols))
            start = 2048*method + pos
            self.data[start:start+len(op)] = op
            struct.pack_into("<i", self.data, start+len(op), addr-start-len(op)-4)
        self.tables = {(cls, n, exact): slots.copy() for cls, n, exact, slots in create.SLOTS}
        self.kernel = SimpleNamespace(
            symbols=self.symbols, read=lambda start, n: self.data[start:start+n],
            table=lambda cls, n, exact: (0, self.tables[cls, n, exact]),
            family_names=lambda value: {value})

    def pins(self):
        methods = [(name, n, sha256(self.data[i*2048:i*2048+n]).hexdigest())
                   for i, (name, n, _) in enumerate(create.METHODS)]
        return patch.object(create, "METHODS", methods)

    def test_methods(self):
        with self.pins():
            create.check(self.kernel)
            for name, size, _ in create.METHODS:
                at = self.symbols[name] + size - 1
                self.data[at] ^= 1
                self.assertRaises(ValueError, create.check, self.kernel)
                self.data[at] ^= 1
            with patch.dict(self.symbols, clear=True):
                self.assertRaises(ValueError, create.check, self.kernel)

    def test_wrong_targets_even_if_body_is_approved(self):
        for method, pos, op, _ in create.EDGES:
            for byte in (0, len(op)):
                at = 2048*method + pos + byte
                self.data[at] ^= 1
                with self.pins():
                    self.assertRaises(ValueError, create.check, self.kernel)
                self.data[at] ^= 1

    def test_dispatch(self):
        with self.pins():
            for slots in self.tables.values():
                for i in slots:
                    with patch.dict(slots, {i: "another method"}):
                        self.assertRaises(ValueError, create.check, self.kernel)
        infra = {408: (1, create.PROHIBITED), 546: (15, create.CREATE)}
        table = {"OrchardInfra": infra}
        create.check_station(table)
        self.assertRaises(ValueError, create.check_station, {})
        for i, (kind, name) in infra.items():
            for wrong in ((kind ^ 1, name), (kind, name + "x")):
                with patch.dict(infra, {i: wrong}):
                    self.assertRaises(ValueError, create.check_station, table)


if __name__ == "__main__":
    unittest.main()
