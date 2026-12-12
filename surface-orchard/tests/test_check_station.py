import io
import sys
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_station as check

PORT = {"IOObjectClass": "IOEthernetInterface", "BSD Name": "en7", "IORegistryEntryID": 456}
CTRL = {"IOObjectClass": "MarvellW8897Controller", "IOPCIPrimaryMatch": "0x2b3811ab",
        "CFBundleIdentifier": "brainworks.driver.MarvellW8897", "IORegistryEntryID": 123,
        "IORegistryEntryChildren": [PORT]}


class StationTests(unittest.TestCase):
    @patch("check_station.registry")
    def test_require_both_ids(self, registry):
        registry.return_value = [CTRL]
        self.assertEqual(check.station(), ("en7", (123, 456), "IOEthernetInterface"))
        for bad in (False, -1, 0, "123", 456):
            registry.return_value = [CTRL | {"IORegistryEntryID": bad}]
            self.assertIsNone(check.station())
        registry.return_value = [CTRL | {"IORegistryEntryChildren": [PORT, {"BSD Name": "en7"}]}]
        self.assertIsNone(check.station())

    @patch("check_station.subprocess.check_output")
    def test_no_auto_assigned_or_non_unicast(self, read):
        for text in ("", "not an address", "0.0.0.0", "169.254.1.2", "127.1.2.3", "224.0.0.1",
                     "255.255.255.255", "fe80::1", "192.0.2.2\n192.0.2.3"):
            read.return_value = text.encode()
            self.assertIsNone(check.ipv4("en7"))
        read.return_value = b"192.0.2.2\n"
        self.assertEqual(str(check.ipv4("en7")), "192.0.2.2")

    @patch("check_station.subprocess.run")
    @patch("check_station.ipv4", return_value="192.0.2.2")
    @patch("check_station.registry")
    def test_recheck_across_build_and_request(self, registry, addr, run):
        other = CTRL | {"IORegistryEntryID": 789}
        with patch("sys.stdout", new=io.StringIO()) as log:
            run.return_value.returncode = 0
            for snapshots, calls, code in (([[]], 0, 77), ([[CTRL], [other]], 1, 77),
                                           ([[CTRL], [CTRL], [other]], 2, 77), ([[CTRL]] * 3, 2, 0)):
                registry.side_effect = snapshots
                run.reset_mock()
                self.assertEqual(check.verify(), code)
                self.assertEqual(run.call_count, calls)
            self.assertEqual(run.call_args.args[0][1:], ["en7"])
            self.assertEqual(run.call_args.kwargs["input"], b"192.0.2.2\n")
            self.assertNotIn("192.0.2.2", log.getvalue())
            registry.side_effect = None
            registry.return_value = [CTRL]
            run.return_value.returncode = 77
            self.assertEqual(check.verify(), 77)
            run.return_value.returncode = 0
            addr.side_effect = ["192.0.2.2", "192.0.2.2", "192.0.2.3"]
            self.assertEqual(check.verify(), 77)
            run.reset_mock()
            addr.side_effect = [None]
            self.assertEqual(check.verify(), 77)
            run.assert_not_called()
