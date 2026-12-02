import copy
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).parents[1] / "tools"))
from stage_gpu_visibility import candidate
from undo_radio import digest, inspect, replace_config


class LiveInstallTests(unittest.TestCase):
    def test_rollback_accepts_exact_candidate_and_missing_file_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            cfg = root / "EFI/OC/config.plist"
            cfg.parent.mkdir(parents=True)
            old = root / "radio-before.plist"
            old.write_bytes(b"normal")
            cfg.write_bytes(b"radio")
            loader = cfg.parent / "OpenCore.efi"
            loader.write_bytes(b"loader")
            pin = {"before": digest(old), "after": digest(cfg), "loaders": {"EFI/OC/OpenCore.efi":digest(loader)}}
            self.assertEqual(inspect(root, root, pin), "changed")
            cfg.write_bytes(b"other")
            with self.assertRaises(ValueError):
                inspect(root, root, pin)
            cfg.unlink()
            self.assertEqual(inspect(root, root, pin), "missing")
            replace_config(cfg, old, pin["before"])
            self.assertEqual(inspect(root, root, pin), "restored")
            loader.write_bytes(b"other")
            with self.assertRaises(ValueError):
                inspect(root, root, pin)

    def test_gpu_only_candidate(self):
        base = {"ACPI":{"Add":[{"Path":"SSDT-RMDGPU.aml", "Enabled":True}]},
                "DeviceProperties":{"Add":{"PciRoot(0x0)/Pci(0x2,0x0)":{"disable-external-gpu":b"\1\0\0\0",
                                                                        "model":"Intel"}}},
                "Kernel":{"Add":[]}, "NVRAM":{"Add":{}}}
        saved = copy.deepcopy(base)
        new = candidate(base)
        self.assertEqual(base, saved)
        self.assertFalse(new["ACPI"]["Add"][0]["Enabled"])
        self.assertEqual(new["DeviceProperties"]["Add"]["PciRoot(0x0)/Pci(0x2,0x0)"], {"model":"Intel"})
        with self.assertRaises(ValueError):
            candidate(new)
