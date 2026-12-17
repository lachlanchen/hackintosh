from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_defaults as defaults
import orchard_setup


class DefaultTests(unittest.TestCase):
    def test_selected_profile_is_not_evidence_for_installed_files(self):
        data = {"macos_build": "24G720", "compute_trial": "physical-v2"}
        with patch.object(defaults.os, "getuid", return_value=501), \
             patch.object(defaults.os, "geteuid", return_value=501), \
             patch.object(defaults, "report", return_value=data), \
             patch.object(defaults, "startup_profile", return_value=None) as active, \
             patch.object(defaults, "trusted", return_value=True) as dispatch, \
             patch.object(defaults, "radio_job", return_value=True) as radio, \
             patch.object(defaults, "camera_job", return_value=True) as camera, \
             patch.object(defaults, "verify_stream_release", return_value="team") as release, \
             patch.object(defaults, "menu", return_value=True) as menu, \
             patch.object(defaults, "login_power", return_value=None) as power, \
             patch.object(defaults, "touch", return_value=True) as touch, \
             patch.object(defaults, "verify_efi", return_value=True) as efi, \
             redirect_stdout(StringIO()) as out:
            self.assertEqual(orchard_setup.main(["check-defaults"]), 0)
            self.assertIn("GPU test profile", out.getvalue())
            self.assertIn("Turn On Wi-Fi at Login is on (default)", out.getvalue())
            self.assertIn("does not start the radio on this test boot", out.getvalue())
            self.assertIn("EFI not checked", out.getvalue())
            with patch.dict(data, fusion_trial="waiting", fusion_next="identify", station_video=True):
                self.assertEqual(defaults.check(), 0)
                self.assertIn("all.cfg: built-in Wi-Fi waiting for GTX checks", out.getvalue())
            with patch.dict(data, fusion_trial="stopped"):
                self.assertEqual(defaults.check(), 0)
                self.assertIn("Stopped for this boot", out.getvalue())
            efi.assert_not_called()
            active.return_value = "normal"
            self.assertEqual(orchard_setup.main(["check-defaults", "--efi", "/Volumes/ESP"]), 0)
            efi.assert_called_once_with(Path("/Volumes/ESP"))
            self.assertIn("direct-start station marker", out.getvalue())
            power.return_value = False
            self.assertEqual(defaults.check(), 77)
            self.assertIn("off by preference", out.getvalue())
            power.return_value = True
            self.assertEqual(defaults.check(), 0)
            self.assertIn("Turn On Wi-Fi at Login is on.", out.getvalue())
            for item in (dispatch, radio, camera, release, menu, touch, efi, power):
                item.side_effect = ValueError("test")
                self.assertEqual(defaults.check(Path("/Volumes/ESP")), 77)
                item.side_effect = None
            self.assertIn("Turn On Wi-Fi at Login is not confirmed", out.getvalue())
            data["macos_build"] = "other"
            self.assertEqual(defaults.check(), 77)

    def test_check_requires_exact_internal_read_only_tree_throughout(self):
        root = Path("/Volumes/ESP")
        d = dict(Content="EFI", FilesystemType="msdos", BusProtocol="PCI-Express",
                 DeviceIdentifier="disk0s1", DiskUUID="unit", WritableVolume=False)
        files = {str(i): "file" for i in range(400)}
        files["config.plist"] = defaults.AFTER
        with patch.object(Path, "resolve", return_value=root), patch.object(Path, "is_mount", return_value=True), \
             patch.object(defaults, "disk", return_value=d), patch.object(defaults, "mounted", return_value=d) as mount, \
             patch.object(defaults.os, "statvfs") as fs, patch.object(defaults, "inventory", return_value=files), \
             patch.object(defaults, "NORMAL_TREE", defaults.fingerprint(files)), \
             patch.object(defaults, "checked_source") as loader:
            fs.return_value.f_flag = os.ST_RDONLY
            self.assertTrue(defaults.verify_efi(root))
            self.assertEqual(loader.call_count, 2)
            for key, value in (("WritableVolume", True), ("BusProtocol", "USB"), ("DiskUUID", ""),
                               ("DeviceIdentifier", "disk2s1"), ("FilesystemType", "apfs"), ("Content", "other")):
                mount.return_value = d | {key: value}
                with self.assertRaises(ValueError):
                    defaults.verify_efi(root)
            mount.side_effect = [d, d | {"WritableVolume": True}]
            with self.assertRaises(ValueError):
                defaults.verify_efi(root)
            mount.side_effect = None
            mount.return_value = d
            fs.return_value.f_flag = 0
            with self.assertRaises(ValueError):
                defaults.verify_efi(root)
            fs.return_value.f_flag = os.ST_RDONLY
            for key in ("config.plist", "1", "extra"):
                with patch.dict(files, {key:"changed"}), self.assertRaises(ValueError):
                    defaults.verify_efi(root)
            with self.assertRaises(ValueError):
                defaults.verify_efi(Path("/tmp/ESP"))
