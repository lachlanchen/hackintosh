import copy
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).parents[1] / "tools"))
import live_recovery_check as live
from prepare_usb_trial import trial_config
from stage_boot_menu import menu_config, partition_path
from verify_recovery import digest


class PickerTests(unittest.TestCase):
    disk = "00112233-4455-6677-8899-aabbccddeeff"
    chosen = f"PciRoot(0x0)/Pci(0x1,0x0)/NVMe(0x1,00)/HD(3,GPT,{disk},0x0,0x0)/VenMedia(x)"
    running = {"DiskUUID": disk, "ParentWholeDisk": "disk0"}
    esp = {"DiskUUID": disk, "ParentWholeDisk": "disk0", "Content": "EFI",
           "DeviceIdentifier": "disk0s2", "PartitionMapPartition": True,
           "DeviceBlockSize": 512, "PartitionMapPartitionOffset": 2097152, "TotalSize": 314572800}

    def test_real_partition_number_and_sectors(self):
        prefix = partition_path(self.chosen, self.running, self.esp)
        self.assertTrue(prefix.endswith(f"/HD(2,GPT,{self.disk.upper()},0x1000,0x96000)"))

    def test_external_trial_keeps_original_and_cannot_become_default_from_picker(self):
        original = {"Kernel": {"Add": []}, "Misc": {"Entries": [], "Boot": {"LauncherOption": "Full",
                    "ShowPicker": True, "Timeout": 5}, "Security": {"AllowSetDefault": True}}}
        saved = copy.deepcopy(original)
        menu = menu_config(original, "prefix")
        candidate = trial_config(original, menu)
        self.assertEqual(original, saved)
        self.assertEqual(candidate["Misc"]["Boot"]["LauncherOption"], "Disabled")
        self.assertFalse(candidate["Misc"]["Security"]["AllowSetDefault"])
        self.assertEqual(len(candidate["Kernel"]["Add"]), 1)
        menu["Misc"]["Boot"]["Timeout"] = 99
        with self.assertRaises(ValueError):
            trial_config(original, menu)

    def test_reject_another_disk_or_unaligned_partition(self):
        for update in ({"ParentWholeDisk": "disk9"}, {"DeviceIdentifier": "disk1s2"},
                       {"TotalSize": 10}, {"Content": "Linux"}):
            with self.subTest(update=update), self.assertRaises(ValueError):
                partition_path(self.chosen, self.running, dict(self.esp, **update))

    def test_menu_changes_only_entries_not_defaults_or_drivers(self):
        original = {"Misc": {"Entries": [], "Boot": {"HideAuxiliary": True}}, "Kernel": {"Add": []}}
        saved = copy.deepcopy(original)
        result = menu_config(original, "prefix")
        entries = result["Misc"]["Entries"]
        self.assertEqual([e["Path"] for e in entries],
                         [r"prefix/\EFI\ubuntu\shimx64.efi", r"prefix/\EFI\Microsoft\Boot\bootmgfw.efi"])
        self.assertTrue(all(e["Enabled"] and not e["Auxiliary"] for e in entries))
        with self.assertRaises(ValueError):
            menu_config(result, "prefix")
        entries.clear()
        self.assertEqual(result, saved)
        self.assertEqual(original, saved)


class LiveCheckTests(unittest.TestCase):
    def test_pin_before_accessing_efi(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(live, "check_linux_efi") as check:
            root = Path(tmp).resolve()
            kit = root / "kit"
            kit.mkdir()
            (kit / "manifest.json").write_text("{}")
            for path in ("kit", "../kit", "/kit"):
                with self.assertRaises(ValueError):
                    live.verify_kit(root, {"kit": path, "manifest_sha256": "incorrect"})
            check.assert_not_called()

    def test_mismatch_is_not_a_pass(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(live, "verify_backup",
                return_value={"files": {"a": "hash"}}), patch.object(live, "check_linux_efi") as check:
            root = Path(tmp).resolve()
            (root / "kit").mkdir()
            path = root / "kit" / "manifest.json"
            path.write_text("{}")
            settings = {"kit": "kit", "manifest_sha256": digest(path)}
            check.return_value = {"critical_files_match_backup": False}
            with self.assertRaises(ValueError):
                live.verify_kit(root, settings)
            check.return_value = {"critical_files_match_backup": True}
            self.assertEqual(live.verify_kit(root, settings), 1)
