import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).parents[1] / "tools"))
import stage_test_efi


class StagingTests(unittest.TestCase):
    def test_only_one_kernel_entry_changes(self):
        original = {"ACPI": {"Quirks": {"EnableForAll": False}},
                    "Kernel": {"Add": [{"BundlePath": "Lilu.kext", "Enabled": True}]},
                    "NVRAM": {"Add": {"csr-active-config": b"\xff\x0f"}},
                    "DeviceProperties": {"disable-external-gpu": b"\x01\x00\x00\x00"}}
        saved = copy.deepcopy(original)
        candidate = stage_test_efi.candidate_config(original)
        entry = candidate["Kernel"]["Add"].pop()
        self.assertEqual(candidate, saved)
        self.assertEqual(original, saved)
        self.assertTrue(entry["Enabled"])
        self.assertEqual(entry["Arch"], "x86_64")
        self.assertEqual(entry["MaxKernel"], "24.99.99")

    def test_duplicate_driver_rejected(self):
        with self.assertRaises(ValueError):
            stage_test_efi.candidate_config({"Kernel": {"Add": [{"BundlePath": "Marvell.kext"}]}})

    def test_validation_keeps_real_errors(self):
        a = stage_test_efi.normalized_validation("bad key\nCompleted a.plist in 1 ms.", "a.plist")
        b = stage_test_efi.normalized_validation("bad key\nCompleted b.plist in 9 ms.", "b.plist")
        self.assertEqual(a, b)
        c = stage_test_efi.normalized_validation("different error\nCompleted b.plist in 9 ms.", "b.plist")
        self.assertNotEqual(a, c)


if __name__ == "__main__":
    unittest.main()
