from hashlib import sha256
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import camera_calibration as c
import orchard_setup


def entry(tag, payload, fmt=100):
    assert not len(payload) % 8
    return struct.pack("<IBBH", 8 + len(payload), fmt, 0, tag) + payload


def bundle(mono=False, **changes):
    identity = [65536, 0, 0, 0, 65536, 0, 0, 0, 65536]
    matrix = c.MATRIX.pack(1, 128, 192, 0, 0, *(identity * 2))
    count = 1 if mono else 5
    rows = {
        "general": entry(2, struct.pack("<4H", 1000, 800, 10, 0 if mono else 2)),
        "level": entry(5, struct.pack("<4H", *([1023]*4))),
        "lens": entry(13, bytes(6)+struct.pack("<5H", 100, 200, 200, 1000, 800)+bytes(56), 101),
        "shade": entry(10, struct.pack("<4H", 1, count, 3, 5) + bytes(count * (8 + 8*3*5))),
        "color": b"" if mono else entry(18, b"\x06\x00" + matrix*6 + bytes(6)),
        "other": entry(513, b"")*2,
    }
    body = b"".join((rows | changes).values())
    aiqb = struct.pack("<4sI", b"AIQB", 24 + len(body)) + bytes(16) + body
    data = struct.pack("<IHH", len(aiqb) + 8, 2, 1) + aiqb + bytes(8) + b"HALB" + bytes(4)
    return struct.pack("<4sI", b"CPFF", len(data)+24) + bytes(16) + data


def inspect(data, ir=False):
    return c.parse(data, sha256(data).hexdigest(), (1000, 800), ir)


class CalibrationTests(unittest.TestCase):
    def test_optics_units_and_module_identity(self):
        profile = inspect(bundle())
        self.assertAlmostEqual(profile.fov(profile.size)[0], 90)
        self.assertAlmostEqual(profile.fov((500, 400))[0], 53.13010235)
        self.assertEqual(profile.lights, ((.5, .75),)*6)
        self.assertEqual(inspect(bundle(True), True).lights, ())
        for size in [(0, 800), (1000, 801), (-2, 10), (1000,)]:
            with self.assertRaises(ValueError):
                profile.fov(size)

    def test_invalid_or_ambiguous_profiles(self):
        good = bundle()
        with self.assertRaises(ValueError):
            c.parse(good, "0"*64, (1000,800), False)
        with self.assertRaises(ValueError):
            inspect(good, True)
        bad = [bundle(True), bundle(level=b""), bundle(other=entry(2, bytes(8))),
               bundle(shade=entry(10,bytes(8))), bundle(color=entry(18,b"\x06\x00"+bytes(510))),
               bundle(lens=entry(13,bytes(72),101)), bundle(other=bytes(8)),
               bundle(other=struct.pack("<II", 0xfffffff8,0))]
        for offset in (0, 4, 24, 32, 36, 56, 61, 64, len(good)-8):
            broken = bytearray(good)
            broken[offset] ^= 1
            bad.append(broken)
        for item in bad + [good[:end] for end in range(len(good))]:
            with self.assertRaises(ValueError):
                inspect(item)

    def test_cli_reads_existing_volume_only(self):
        with tempfile.TemporaryDirectory() as temp, patch.object(c, "compare", return_value=0) as compare:
            self.assertEqual(orchard_setup.main(["optics", temp]), 0)
            compare.assert_called_once_with(Path(temp))
            with self.assertRaisesRegex(ValueError, "missing"):
                c.profiles(Path(temp))
            self.assertFalse(list(Path(temp).iterdir()))
