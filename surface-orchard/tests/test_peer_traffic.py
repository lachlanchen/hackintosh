import contextlib
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import peer_traffic as traffic


class PeerTraffic(unittest.TestCase):
    @unittest.skipUnless(sys.platform == "darwin", "requires the macOS interface MIB")
    def test_real_interface_abi(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "fixture"
            subprocess.run(["/usr/bin/xcrun", "clang", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            Path(__file__).with_name("peer_traffic.c"), "-o", exe], check=True, timeout=45)
            subprocess.run([exe], check=True, timeout=5)

    def test_samples_require_same_owners_and_bounded_counters(self):
        key = ("station", ("awdl0", "OrchardPeerPort", 8, 9), "join", 259)
        with patch.object(traffic, "identity") as owner, patch.object(traffic.subprocess, "check_output") as read:
            owner.return_value = None
            self.assertIsNone(traffic.sample("fixture"))
            read.assert_not_called()
            owner.return_value = key
            read.return_value = b"12 0 18446744073709551615\n"
            self.assertEqual(traffic.sample("fixture"), ((key, 12), 0, (1 << 64)-1))
            owner.side_effect = [key, key[:2]+("new", 259)]
            self.assertIsNone(traffic.sample("fixture"))
            owner.side_effect = None
            for bad in (b"0 1 1\n", b"1 -1 0\n", b"1 18446744073709551616 0\n",
                        b"1 2\n", b"1 2 3\n4 5 6\n", b"2147483648 1 2\n"):
                read.return_value = bad
                self.assertIsNone(traffic.sample("fixture"))
            read.side_effect = subprocess.TimeoutExpired("fixture", 4)
            self.assertIsNone(traffic.sample("fixture"))

    def test_named_port_without_completed_bind_is_not_sampled(self):
        node = {"OrchardPeerStartHistory": 11, "OrchardPeerBindHistory": 3, "OrchardPeerHandoff": 1,
                "OrchardStationMapper": "device-v1", "IOPCIUseDeviceMapper": True}
        pair = ("awdl1", "OrchardPeerPort", 7, 8)
        with patch("check_airdrop.registry", return_value=[node]), patch("check_airdrop.linked_port", return_value="s"), \
                patch("check_airdrop.peer_identity", return_value=pair), patch("check_airdrop.claimed_history", return_value=259), \
                patch("check_airdrop.join_totals", return_value=(0, 3, 3, 3, 0, 4, 4, 2, "latency", 0)) as joined:
            self.assertEqual(traffic.identity(), ("s", pair, (3, 4, 2), 259))
            joined.reset_mock()
            for key in ("OrchardPeerStartHistory", "OrchardPeerBindHistory", "OrchardPeerHandoff"):
                with patch.dict(node, {key: True}):
                    self.assertIsNone(traffic.identity())
            joined.assert_not_called()
            for last in ((0, 3, 3, 2, 1, 4, 4, 2, "latency", 0),
                         (0, 3, 3, 3, 0, 0xffffffff, 4, 2, "associated", 0),
                         (0, 3, 3, 3, 0, 4, 4, 2, "pending", 0)):
                joined.return_value = last
                self.assertIsNone(traffic.identity())

    def test_no_delta_across_reset_replacement_or_missing_sample(self):
        first = (("original", 3), 100, 200)
        for last in (None, (("replacement", 3), 110, 220), (("original", 5), 110, 220),
                     (first[0], 99, 220), (first[0], 110, 199)):
            with contextlib.redirect_stdout(io.StringIO()) as output:
                traffic.note("test", first, last)
            self.assertIn("no comparable", output.getvalue())
