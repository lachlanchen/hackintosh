from hashlib import sha256
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import check_peer_final as final


class PeerLinkTests(unittest.TestCase):
    def test_final_symbols_must_match_at_their_own_slot(self):
        obj = {0: (1, "a"), 1: (1, "b"), 2: (14, "c"), 3: (15, "d")}
        good = {32: "a", 40: "b"}

        def run(imports=good, values=(0, 0, 80, 96), expected=obj):
            driver = SimpleNamespace(symbols={"c": 80, "d": 96}, table=lambda name, n: (32, values))
            final.check_table(driver, imports, "Port", expected)

        run()
        for wrong in ({32: "b", 40: "a"}, {32: "a"}, {**good, 48: "c"}, {**good, 33: "a"}):
            with self.assertRaises(ValueError):
                run(wrong)
        for words in ((0, 0, 96, 80), (0, 1, 80, 96), (0, 0, 80), (0, 0, 0, 96)):
            with self.assertRaises(ValueError):
                run(values=words)
        with self.assertRaises(ValueError):
            run(expected={1: (1, "a")})

    def test_exact_parts_from_both_builds(self):
        with TemporaryDirectory() as tmp, patch.object(final, "PARTS", {"main": sha256(b"k").hexdigest()}):
            src, audit, out = (Path(tmp).resolve()/n for n in ("src", "audit", "out"))
            out.mkdir()
            for folder in (src, audit):
                (folder/final.OBJECTS).mkdir(parents=True)
                (folder/final.OBJECTS/"main").write_bytes(b"k")
            board = SimpleNamespace(root=audit)
            self.assertEqual(final.ordered_inputs(src, board, out), ["main"])
            self.assertEqual((out/"main").read_bytes(), b"k")
            with self.assertRaises(FileExistsError):
                final.ordered_inputs(src, board, out)
            (out/"main").unlink()
            for root in (audit, src):
                (root/final.OBJECTS/"main").write_bytes(b"q")
                with self.assertRaises(ValueError):
                    final.ordered_inputs(src, board, out)
                self.assertFalse((out/"main").exists())

    def test_no_change_to_firmware_or_module_entry(self):
        fw = b"f"*723540
        symbols = {final.START: 8, final.STOP: 16, "__realmain": 24, "__antimain": 32,
                   "_kmod_info": 40, final.IMAGE_SYMBOL: 48}
        raw = bytes(8) + b"12345678abcdefgh" + struct.pack("<QQQ", 8, 16, 0) + fw

        def image(data):
            return SimpleNamespace(data=data, symbols=symbols, read=lambda i, n: data[i:i+n])

        with patch.object(final, "PINS", {final.IMAGE: sha256(fw).hexdigest()}):
            base = image(raw)
            final.check_endpoints(base, base)
            for bad in (raw+fw, raw[:-1]+b"x", raw[:8]+b"x"+raw[9:],
                        raw[:24]+raw[32:40]+raw[24:32]+raw[40:]):
                with self.assertRaises(ValueError):
                    final.check_endpoints(image(bad), base)

    def test_uuid_is_a_single_whole_record(self):
        def check(*records):
            head = bytes(16)+struct.pack("<II", len(records), sum(map(len, records)))+bytes(8)
            return final.uuid(SimpleNamespace(data=head+b"".join(records)))

        good = struct.pack("<II", 0x1b, 24)+b"a"*16
        self.assertEqual(check(good), b"a"*16)
        for bad in ((), (good, good), (good[:8]+bytes(16),),
                    (struct.pack("<II", 0x1b, 8), struct.pack("<II", 3, 16)+bytes(8))):
            with self.assertRaises(ValueError):
                check(*bad)


if __name__ == "__main__":
    unittest.main()
