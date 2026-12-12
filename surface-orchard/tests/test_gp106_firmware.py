import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gp106_firmware as fw


class FirmwareTests(unittest.TestCase):
    def test_checked_read(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "component"
            digest = hashlib.sha256(b"good").hexdigest()
            with self.assertRaises(ValueError):
                fw.read_checked(path, 4, digest)
            for bad in (b"go", b"good-extra", b"evil"):
                path.write_bytes(bad)
                with self.assertRaises(ValueError):
                    fw.read_checked(path, 4, digest)
            path.write_bytes(b"good")
            self.assertEqual(fw.read_checked(path, 4, digest), b"good")

    def test_distinct_revision_and_extent(self):
        self.assertEqual(len(set(p for p, _, _ in fw.FILES)), 15)
        files = [bytearray(size) for _, size, _ in fw.FILES]
        struct.pack_into("<I12xI", files[4], 84, 402, 109056)
        for index in (7, 11):
            struct.pack_into("<I", files[index], 44, 256)
        self.assertEqual(fw.reference(files), [
            (768, 4096, 113664), (113920, 114688, 138240),
            (138496, 139264, 154880), (155136, 262144, 524288)])
        for wrong_size in (25344, 99072, 109567, 109569):
            files[5] = bytearray(wrong_size)
            with self.assertRaises(ValueError):
                fw.reference(files)

    def test_native_bounds(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "gp106-metadata"
            subprocess.run(["c++", "-std=c++11", "-Wall", "-Wextra", "-Werror",
                            fw.ROOT / "tests/gp106_firmware.cpp", "-o", exe], check=True)
            subprocess.run([exe], check=True)
            for bad in (b"", struct.pack("<I", 0xffffffff), struct.pack("<I", 257) + bytes(256),
                        b"".join(struct.pack("<I", size) + bytes(size) for _, size, _ in fw.FILES)):
                result = subprocess.run([exe, "layout"], input=bad, capture_output=True)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, b"")
