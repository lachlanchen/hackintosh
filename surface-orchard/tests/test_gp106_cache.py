import struct
import sys
from pathlib import Path
import unittest
from hashlib import sha256
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gp106_cache as cache
from check_gp106_cache import verify


class FirmwareApplicationTests(unittest.TestCase):
    header = 0x80
    optional = header + 24
    section = optional + 240

    def setUp(self):
        app = bytearray(1024)
        app[:2] = b"MZ"
        struct.pack_into("<I", app, 60, self.header)
        struct.pack_into("<4sHH12xH", app, self.header, b"PE\0\0", 0x8664, 1, 240)
        struct.pack_into("<H", app, self.optional, 0x20b)
        struct.pack_into("<I", app, self.optional + 16, 0x1000)
        struct.pack_into("<I", app, self.optional + 60, 512)
        struct.pack_into("<H", app, self.optional + 68, 10)
        struct.pack_into("<I", app, self.optional + 108, 16)
        struct.pack_into("<4I", app, self.section + 8, 300, 0x1000, 512, 512)
        struct.pack_into("<I", app, self.section + 36, 0x60000020)
        verify(app)
        self.app = app

    def refuse(self, offset, value, kind="<I"):
        app = self.app[:]
        struct.pack_into(kind, app, offset, value)
        with self.assertRaises(ValueError):
            verify(app)

    def test_not_a_driver_or_importer(self):
        for subsystem in (2, 3, 11, 12):
            self.refuse(self.optional + 68, subsystem, "<H")
        for slot in (0, 1, 9, 11, 12, 13, 14):
            self.refuse(self.optional + 112 + 8*slot, 0x1000)
            self.refuse(self.optional + 116 + 8*slot, 1)

    def test_cache_invocation_is_separate_from_direct_clock(self):
        app = bytes(self.app)
        with self.assertRaises(ValueError):
            cache.clock_files("empty", app)
        with patch.object(cache, "APP_HASH", sha256(app).hexdigest()):
            regular = cache.clock_files("direct", app)
            self.assertEqual(regular, {"gpu/check": cache.CLOCK_CHECK, "gpu/cache.efi": app})
            self.assertEqual(regular, cache.clock_files("return", app))
            for label in ("empty", "short", "fixture", "absent"):
                files = cache.clock_files(label, app)
                self.assertEqual(files.pop("boot/grub/grub.cfg"), b"configfile /gpu/check\n")
                self.assertEqual(files, regular if label != "absent" else {"gpu/check": cache.CLOCK_CHECK})
            with self.assertRaises(ValueError):
                cache.clock_files("other", app)
        self.assertEqual(cache.CLOCK_CHECK.splitlines()[-1], b"configfile /clock.cfg")
        self.assertEqual(cache.CLOCK_CHECK.count(b"chainloader "), 1)
        for label in ("empty", "../fixture", "short,invalid"):
            with self.assertRaises(ValueError):
                cache.virtual_card(label)

    def test_grub_must_return_with_only_the_expected_report(self):
        stamp = b"0" * 64
        digest = b"Cache SHA256: " + stamp + b"\r\n"
        for label in ("direct", "return", "absent", *cache.EXPECTED):
            expected = cache.EXPECTED.get(label)
            serial = cache.REPORT + expected + b"\r\n" if expected else b""
            if label == "fixture":
                serial += digest
            if label not in ("direct", "return"):
                with self.assertRaises(ValueError):
                    cache.check_return(label, serial, stamp)
                if expected:
                    with self.assertRaises(ValueError):
                        cache.check_return(label, cache.RESUME + b"\n" + serial, stamp)
                serial += cache.RESUME + b"\n"
            cache.check_return(label, serial, stamp)
            for extra in (cache.REPORT, digest, cache.RESUME, b"x" * (1024*1024+1)):
                with self.assertRaises(ValueError):
                    cache.check_return(label, serial + extra, stamp)
            if expected:
                with self.assertRaises(ValueError):
                    cache.check_return(label, b"", stamp)
        with self.assertRaises(ValueError):
            result = cache.REPORT + cache.EXPECTED["fixture"] + b"\r\n" + digest + cache.RESUME
            cache.check_return("fixture", result, b"1" * 64)

    def test_single_file_backed_entry(self):
        self.refuse(self.section + 36, 0xe0000020)
        self.refuse(self.section + 36, 0x40000040)
        self.refuse(self.optional + 16, 0x1000 + 300)
        self.refuse(self.section + 20, 0)
        self.refuse(self.section + 16, 0)
        self.refuse(self.section + 12, 0xfffffff0)
        start = self.section
        self.app[start + 40:start + 80] = self.app[start:start + 40]
        self.refuse(self.header + 6, 2, "<H")

    def test_truncation(self):
        self.refuse(60, 0xffffffff)
        self.refuse(self.optional + 60, 128)
        for n in range(len(self.app)):
            with self.assertRaises(ValueError):
                verify(self.app[:n])
