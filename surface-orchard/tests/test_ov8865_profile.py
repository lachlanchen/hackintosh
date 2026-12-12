from hashlib import sha256
from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import ov8865_profile as profile


class ProfileTests(unittest.TestCase):
    def test_unapproved_source_never_reaches_compiler(self):
        source = Mock()
        source.read_bytes.return_value = b"another version"
        with patch.object(profile.subprocess, "run") as build, self.assertRaises(ValueError):
            profile.record(source)
        build.assert_not_called()

    def test_unexpected_trace_rejected(self):
        with self.assertRaisesRegex(ValueError, "Unrecognized"):
            profile.header(b"0100 ff 01\n")

    def test_nominal_span_requires_full_profile_and_last_writes(self):
        steps = [(0x3808, 255, 3), (0x3809, 255, 32), (0x380a, 255, 2), (0x380b, 255, 88),
                 (0x3841, 255, 63), (0x3846, 255, 136), (0x5002, 4, 4), (0x5901, 255, 4),
                 (0x3814, 255, 3), (0x3815, 255, 1), (0x382a, 255, 5), (0x382b, 255, 3)]
        self.assertEqual(profile.framing(steps), (3200, 2400))
        for i, (addr, mask, bits) in enumerate(steps):
            with self.subTest(address=hex(addr)), self.assertRaises(ValueError):
                profile.framing(steps[:i] + steps[i + 1:])
            with self.subTest(address=hex(addr)), self.assertRaises(ValueError):
                profile.framing(steps + [(addr, mask, bits ^ (mask & -mask))])

    def test_standby_and_static_pattern_checked_separately_from_hash(self):
        for first, last in (("0100 ff 01", "5e00 ff 80"), ("3d80 ff 01", "5e00 ff 80"),
                            ("3808 00 00", "5e00 ff 80"), ("3808 01 80", "5e00 ff 80"),
                            ("3808 ff 03", "5e00 ff 00"), ("3808 ff 03", "5e00 ff c0")):
            data = ((first + "\n") * 273 + last + "\n").encode()
            with self.subTest(first=first, last=last), patch.object(profile, "TRACE", sha256(data).hexdigest()):
                with self.assertRaises(ValueError):
                    profile.header(data)
