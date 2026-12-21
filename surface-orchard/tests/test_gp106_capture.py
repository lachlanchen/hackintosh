import os
from pathlib import Path
from struct import pack_into
import sys
import tempfile
import unittest
from zlib import crc32

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gp106_capture as slot


def record(*, state=7, body=b"\x55\xaa" + bytes(510)):
    result = bytearray(slot.SIZE)
    result[:16] = slot.MARKER
    pack_into("<II", result, 16, state, len(body))
    result[slot.HEADER:slot.HEADER+len(body)] = body
    return checked(result)


def checked(result):
    pack_into("<I", result, 24, 0)
    pack_into("<I", result, 24, crc32(result))
    return bytes(result)


class CaptureTests(unittest.TestCase):
    def test_valid_checksum_is_not_a_layout_or_source_check(self):
        for size in (512, 0x7fe00, 0x80000, 0x90000):
            body = b"\x55\xaa" + bytes([0x5a]) * (size - 2)
            self.assertEqual(slot.decode(record(body=body)), ("Surface metadata only", body))
        for index, label in enumerate(slot.STATES):
            if index != 7:
                self.assertEqual(slot.decode(record(state=index, body=b"")), (label, b""))
                self.assertRaises(ValueError, slot.decode, record(state=index))
        self.assertRaises(ValueError, slot.decode, record(state=9, body=b""))
        for body in (b"", bytes(512), b"\x55\xaa", b"\x55\xaa" + bytes(511)):
            self.assertRaises(ValueError, slot.decode, record(body=body))

    def test_torn_or_foreign_slots(self):
        data = record()
        for invalid in (slot.ARMED, data[:-1], data+b"x", bytes(slot.SIZE)):
            self.assertRaises(ValueError, slot.decode, invalid)
        for i in (0, 15, 16, 20, 24, 28, 511, 512, 513, 514, 1023, 1024, -1):
            changed = bytearray(data)
            changed[i] ^= 1
            self.assertRaises(ValueError, slot.decode, changed)
            if i not in (24, 514, 1023):
                self.assertRaises(ValueError, slot.decode, checked(changed))

    def test_create_is_exclusive_and_read_does_not_follow_links(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            root = os.open(parent, os.O_RDONLY | os.O_DIRECTORY)
            self.addCleanup(os.close, root)
            dev = os.fstat(root).st_dev
            slot.create_slot(root, dev)
            self.assertEqual(slot.read_slot(root, dev), slot.ARMED)
            self.assertRaises(ValueError, slot.read_slot, root, dev + 1)
            path = parent / slot.NAME
            path.write_bytes(record())
            self.assertRaises(FileExistsError, slot.create_slot, root, dev)
            self.assertEqual(slot.read_slot(root, dev), record())
            source = path.rename(parent / "old")
            os.link(source, path)
            self.assertRaises(ValueError, slot.read_slot, root, dev)
            path.unlink()
            path.symlink_to(source)
            self.assertRaises(OSError, slot.read_slot, root, dev)
            self.assertRaises(FileExistsError, slot.create_slot, root, dev)
            self.assertEqual(source.read_bytes(), record())

    def test_private_save_never_reuses_a_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            self.assertRaises(ValueError, slot.save_private, parent, slot.ARMED)
            self.assertRaises(ValueError, slot.save_private, parent, record(state=0, body=b""))
            self.assertFalse(list(parent.iterdir()))
            path = slot.save_private(parent, record())
            self.assertEqual(path.read_bytes(), slot.decode(record())[1])
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(path.parent.stat().st_mode & 0o777, 0o700)
            self.assertNotEqual(slot.save_private(parent, record()), path)
            parent.chmod(0o750)
            self.assertRaises(ValueError, slot.save_private, parent, record())
