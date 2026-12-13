import json
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_wifi_binding as check


class BindingObservation(unittest.TestCase):
    def test_only_fixed_categories(self):
        prefix = "Apple80211BindToInterfaceWithService: "
        for detail, expected in (("Driver version query failed", "driver version query failed"),
                                 ("Hardware version query failed", "hardware version query failed"),
                                 ("other", "other service binding message")):
            row = {"processImagePath": "/usr/libexec/airportd", "eventMessage": prefix + detail + " PRIVATE"}
            self.assertEqual(check.signature(row), expected)
            self.assertIsNone(check.signature(row | {"processImagePath": "notairportd"}))
        for row in ([], None, {}, {"processImagePath": 7, "eventMessage": prefix},
                    {"processImagePath": "airportd", "eventMessage": []}):
            self.assertIsNone(check.signature(row))
        row = {"processImagePath":"/usr/libexec/airportd",
               "eventMessage":"No scan done event monitored for live scan: PRIVATE"}
        self.assertEqual(check.signature(row),"scan completion not monitored")
        self.assertIsNone(check.signature(dict(row,processImagePath="/tmp/helper")))

    @patch("check_wifi_binding.subprocess.Popen")
    def test_no_network_identifiers_or_requests(self, popen):
        with self.assertRaises(ValueError):
            check.measure(31)
        popen.assert_not_called()
        log = popen.return_value.__enter__.return_value
        log.wait.return_value = 0
        event = json.dumps({"processImagePath": "airportd", "eventMessage": "IO80211APIUserClient: PRIVATE"})
        log.stdout = [b"bad", event, b"{}", event]
        self.assertEqual(check.measure(2), {"Wi-Fi API client message": 2})
        self.assertEqual(popen.call_args.args[0][:2], ["/usr/bin/log", "stream"])
        log.wait.return_value = 1
        with self.assertRaises(ValueError):
            check.measure(1)
