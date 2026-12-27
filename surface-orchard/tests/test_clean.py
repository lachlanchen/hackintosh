from copy import deepcopy
from hashlib import sha256
from pathlib import Path
import plistlib
import sys
import unittest
from unittest.mock import patch
from uuid import uuid4

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import stage_clean as clean
import stage_daily


class BluetoothIsolation(unittest.TestCase):
    def setUp(self):
        self.row = dict(BundlePath="BlueToolFixup.kext", Enabled=True, Comment="V2.6.9")
        self.cfg = {"Kernel": {"Add": [dict(BundlePath="USBPorts.kext", Enabled=True), self.row], "Force": []},
                    "Misc": {"Boot": {"ShowPicker": True, "Timeout": 5}},
                    "UEFI": {"Quirks": {"RequestBootVarRouting": True}},
                    "NVRAM": {"Add": {"unchanged": b"test"}}}
        expected = deepcopy(self.cfg)
        expected["Kernel"]["Add"][1]["Enabled"] = False
        self.expected = self.fixture(expected)
        self.source = self.fixture(self.cfg)
        for mod, files in [(clean, self.expected[0]), (clean.work, self.source[0])]:
            pin = patch.object(mod, "TREE", clean.fingerprint(files))
            pin.start()
            self.addCleanup(pin.stop)

    @staticmethod
    def fixture(cfg):
        raw = plistlib.dumps(cfg, sort_keys=False)
        return {str(i): "pin" for i in range(387)} | {"config.plist": sha256(raw).hexdigest()}, raw

    def test_only_the_plugin_flag_changes(self):
        self.assertEqual(clean.project(*self.source), self.expected)
        self.assertEqual(clean.CLEAN.shortcut, b"if chainloader /SB2/clean/OpenCore.efi; then\n  boot\nfi\n")
        files, data = self.source
        self.assertRaises(ValueError, clean.project, files, data+b" ")
        self.assertRaises(ValueError, clean.project, files | {"1": "different"}, data)
        with patch.object(clean, "TREE", clean.work.TREE):
            self.assertRaises(ValueError, clean.project, *self.source)

    def test_ambiguous_plugin_is_rejected_before_output_pin(self):
        for field, value in [("Force", [self.row]), ("Add", []), ("Add", [self.row, self.row]),
                             ("Add", [self.row | {"Enabled": False}]), ("Add", [self.row | {"Comment": ""}])]:
            files, data = self.fixture(self.cfg | {"Kernel": self.cfg["Kernel"] | {field: value}})
            with patch.object(clean.work, "TREE", clean.fingerprint(files)):
                self.assertRaisesRegex(ValueError, "ambiguous", clean.project, files, data)

    def test_no_substitute_payload_or_shortcut(self):
        with patch.object(stage_daily, "verify_inputs", return_value=(None,)*4), \
                patch.object(stage_daily, "publish_verified") as publish:
            for entry, files in [(clean.CLEAN, self.source[0]),
                                 (clean.Trial("clean", "", ""), self.expected[0])]:
                self.assertRaisesRegex(ValueError, "isolation", stage_daily.add_profile,
                                       Path("/unused"), None, entry, files, lambda *_: True)
            publish.assert_not_called()

    def test_absence_needs_recognized_inventory(self):
        kernel = " as.vit9696.Lilu (1.7.2) id\n art.lazying.driver.OrchardFrontVideo (0.1.0) id\n"
        plugin = " as.acidanthera.BlueToolFixup (2.6.9) id\n"
        self.assertFalse(clean.plugin_loaded(kernel))
        self.assertTrue(clean.plugin_loaded(kernel + plugin))
        for output in ("", plugin, kernel + 2*plugin, kernel + plugin.replace("2.6.9", "2.7.0"),
                       kernel + " BTLEAdvFixup ", kernel.replace("Lilu", "unknown")):
            self.assertRaises(ValueError, clean.plugin_loaded, output)

    def test_live_check_refuses_original_boot_or_loaded_plugin(self):
        data = {"boot_session": str(uuid4())}
        audit = clean.audit
        with (patch.object(audit, "report", return_value=data),
              patch.object(audit.native, "startup_profile", return_value="native"),
              patch.object(audit.native, "registry", return_value=[{"QuietTimeAfterTyping": 400}]),
              patch.object(audit.typing_status, "status", return_value=(0, "")),
              patch.object(clean.subprocess, "check_output", return_value="inventory"),
              patch.object(clean, "plugin_loaded", return_value=True) as loaded,
              patch.object(audit, "baseline", return_value=True) as same):
            self.assertRaisesRegex(ValueError, "plugin state", clean.station, before=False)
            same.assert_not_called()
            loaded.return_value = False
            self.assertRaisesRegex(ValueError, "different boot", clean.station, before=False)
            same.return_value = False
            self.assertEqual(clean.station(before=False)[0], data)
