import hashlib
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gp106_firmware as fw
import check_gp106_loaders as loader


class FirmwareTests(unittest.TestCase):
    @staticmethod
    def components():
        # No vendor code or key material. Distinct fills make padding and copy lengths visible.
        blobs = [bytearray([i + 1]) * size for i, (_, size, _) in enumerate(fw.FILES)]

        def words(index, offset, *values):
            struct.pack_into(f"<{len(values)}I", blobs[index], offset, *values)

        for i in range(4):
            length = len(blobs[i])
            words(i, 0, 0x10de, 1, length, 256, 512, length - 512)
        for boot, tag, start, size in ((0, 253, 10496, 4096), (2, 256, 2560, 256)):
            words(boot, 256, tag, 0, 0, 512, 512, 256)
            words(boot + 1, 256, 288, 16, 304, 16, 320, 324, 328, 36)
            location = 2560 if boot else 14368
            words(boot + 1, 320, location, 0, 0, 256, start, size, 1, 256, start - 256, 256, 0)
            words(boot + 1, 288, *([0x12345678] * 4))
            words(boot + 1, 512 + location, 0, 0, 0, 0)
        words(1, 512 + 10496 + 528, *([0] * 18))
        words(4, 0, 656, 25344, 2, 22859582)
        words(4, 80, 0, 402, 64768, 64768, 512, 109056, 0, 1280, 0, 1280, 8624, 21248, 21620, 14, 15)
        words(4, 652, 0)
        for sig, engine, version, dependencies in ((6, 7, 1, 7), (10, 2, 2, 0), (14, 3, 2, 0)):
            words(sig, 64, 1, 0, engine, 1, version, dependencies)
        for i, tag in ((7, 92), (11, 52)):
            words(i, 0, 0x3b1d14f0, 1, 0, 32, 64, 512)
            words(i, 32, tag, 0, 0, 256, 256, 256)
        return blobs

    def test_relative_bank(self):
        files = self.components()
        bank = fw.reference_bank(files, fw.reference(files))
        self.assertEqual(len(bank), 262144)
        self.assertEqual(struct.unpack_from("<6I", bank), (7, 768, 7, 0, 1, 1))
        self.assertEqual(struct.unpack_from("<I", bank, 72)[0], 0xffffffff)
        self.assertEqual(bank[768:960], files[6])
        # Revision 1 firmware selects the *v2* DMEM structure, not loader_config_v1.
        sec = memoryview(bank)[113664:113664+256]
        self.assertEqual(sec[:32], bytes(32))
        self.assertEqual(struct.unpack_from("<IQ", sec, 32), (6, 4608))
        self.assertEqual(struct.unpack_from("<5I", sec, 44), (1280, 8624, 0, 0, 1280))
        self.assertEqual(struct.unpack_from("<Q3I", sec, 64), (25856, 21620, 1, 0x01000000))
        self.assertEqual(sec[84:], bytes(256-84))
        self.assertEqual(struct.unpack_from("<Q", bank, 138240 + 36)[0], 114944)
        self.assertEqual(bank[114944 + 20927:114944 + 20992], bytes(65))
        self.assertEqual(bank[155136:], bytes(262144 - 155136))
        self.assertNotEqual(hashlib.sha256(bank).hexdigest(), fw.BANK_SHA256)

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

    def test_unreviewed_source_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            first = Path(tmp)/next(iter(loader.SOURCES))
            first.parent.mkdir(parents=True)
            first.write_bytes(b"untrusted source")
            with self.assertRaisesRegex(ValueError, "pinned"):
                loader.sections(Path(tmp))

    def test_only_loader_address_words_change(self):
        records = loader.records(self.components())
        self.assertEqual(len(records), 656+6*256)
        for i in range(3):
            off = 656+i*512
            before, after = records[off:off+256], records[off+256:off+512]
            self.assertEqual([n for n in range(256) if before[n]!=after[n]], [40, 68])
            for base in (36,64):
                self.assertEqual(struct.unpack_from("<Q",after,base)[0] -
                                 struct.unpack_from("<Q",before,base)[0], 1<<32)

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
                            fw.ROOT / "tests/gp106_firmware.cpp", fw.ROOT / "gpu/gp106/FirmwareBank.cpp",
                            "-o", exe], check=True)
            subprocess.run([exe], check=True)
            for bad in (b"", struct.pack("<I", 0xffffffff), struct.pack("<I", 257) + bytes(256),
                        b"".join(struct.pack("<I", size) + bytes(size) for _, size, _ in fw.FILES)):
                result = subprocess.run([exe, "layout"], input=bad, capture_output=True)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, b"")
            files = self.components()
            frames = b"".join(struct.pack("<I", len(f)) + f for f in files)
            bank = fw.reference_bank(files, fw.reference(files))
            subprocess.run([exe, "layout"], input=frames + bank, capture_output=True, check=True)
            for image in (1, 3):
                incomplete = bytearray(frames)
                start = sum(len(f)+4 for f in files[:image]) + 4
                struct.pack_into("<2I", incomplete, start+272, 0, 0)
                result = subprocess.run([exe, "layout"], input=incomplete + bank, capture_output=True)
                self.assertEqual(result.returncode, 2)
                self.assertEqual(result.stdout, b"")
            for offset in (0, 72, 768, 4096, 113684, 113696, 113708, 113744, 114944, 138276, 154944, 262143):
                changed = bytearray(bank)
                changed[offset] ^= 1
                result = subprocess.run([exe, "layout"], input=frames + changed, capture_output=True)
                self.assertEqual(result.returncode, 4)
                self.assertEqual(result.stdout, b"")
