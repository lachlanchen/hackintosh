import contextlib
import io
from pathlib import Path
import plistlib
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import orchard_setup
import typing_status as typing


def surface():
    return {"IOClass": typing.CLASS, "CFBundleIdentifier": "com.xavier.BigSurfaceHIDDriver",
            "VendorID": 1118, "ProductID": 2338, "Transport": "USB", "QuietTimeAfterTyping": 400,
            "Digitizer": {"Transducer Count": 5, "Contact Count Element": {"ReportID": 4},
                          "Primary Button Element": {"ReportID": 4}, "Input Mode Element": {"ReportID": 7}},
            "Keyboard": {"Elements": [{"ReportID": 1, "UsagePage": 7, "Usage": 4},
                                      {"ReportID": 1, "UsagePage": 12},
                                      {"ReportID": 2, "UsagePage": 12},
                                      {"ReportID": 3, "UsagePage": 12}]},
            "OrchardTypingGuard": True, "SerialNumber": "must-not-print"}


class TypingTests(unittest.TestCase):
    def test_command_requires_explicit_marker_and_never_prints_identity(self):
        with patch.object(typing.subprocess, "check_output") as read:
            for marker in (True, False, None, 1, "1"):
                row = surface()
                if marker is None:
                    del row["OrchardTypingGuard"]
                else:
                    row["OrchardTypingGuard"] = marker
                read.return_value = plistlib.dumps([row])
                with contextlib.redirect_stdout(io.StringIO()) as out:
                    self.assertEqual(orchard_setup.main(["typing"]), 0 if marker is True else 77)
                self.assertIn("400 ms", out.getvalue())
                self.assertNotIn("must-not-print", out.getvalue())
                read.assert_called_with(["/usr/sbin/ioreg", "-a", "-r", "-d", "1", "-c", typing.CLASS],
                                        timeout=10)

    def test_missing_ambiguous_or_mismatched_profile(self):
        for rows in (None, {}, [], [False], [{}], [surface(), surface()]):
            self.assertEqual(typing.status(rows)[0], 77)
        for key, value in (("ProductID", 2339), ("VendorID", 0), ("Transport", "I2C"),
                           ("QuietTimeAfterTyping", 0), ("QuietTimeAfterTyping", 1001),
                           ("QuietTimeAfterTyping", True), ("Keyboard", []), ("Digitizer", {})):
            self.assertEqual(typing.status([{**surface(), key: value}])[0], 77)
        for key in surface()["Digitizer"]:
            row = surface()
            del row["Digitizer"][key]
            self.assertEqual(typing.status([row])[0], 77)
        for key, value in (("UsagePage", 12), ("ReportID", 2), ("Usage", 224), ("ReportID", True)):
            row = surface()
            row["Keyboard"]["Elements"][0][key] = value
            self.assertEqual(typing.status([row])[0], 77)
