import copy
import hashlib
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import review_gpu_mapper as review


class MapperReviewTests(unittest.TestCase):
    def setUp(self):
        self.config = {
            "Misc": {"Boot": {"LauncherOption": "Disabled", "Timeout": 5},
                     "Security": {"AllowSetDefault": False}},
            "NVRAM": {"Add": {review.APPLE: {"boot-args": "-v dart=0 debug=0", "other": b"keep"}},
                      "Delete": {}, "LegacySchema": {}, "LegacyOverwrite": False, "WriteFlash": True},
            "UEFI": {"Quirks": {"RequestBootVarRouting": True},
                     "Drivers": [dict(Path=p, Enabled=True, LoadEarly=False, Arguments="")
                                 for p in ("OpenRuntime.efi", "ResetNvramEntry.efi")]},
            "Kernel": {"Quirks": {"DisableIoMapper": True, "DisableIoMapperMapping": False},
                       "Add": [dict(Arch="x86_64", Enabled=True, BundlePath=review.NEW+".kext",
                                    MinKernel="24.6.0", MaxKernel="24.6.0")]},
            "DeviceProperties": {"Add": {review.GPU: {review.OPT_IN: b"\1"}}},
            "ACPI": {"Delete": [], "Add": [], "Patch": []},
        }

    def test_private_review_only(self):
        original = copy.deepcopy(self.config)
        new = review.candidate(self.config)
        self.assertEqual(self.config, original)
        self.assertEqual(new["Misc"], original["Misc"])
        self.assertEqual(new["ACPI"], original["ACPI"])
        nv = new["NVRAM"]
        self.assertFalse(nv["WriteFlash"])
        self.assertEqual(nv["Add"][review.APPLE], {"boot-args": "-v debug=0", "other": b"keep"})
        self.assertEqual(nv["Delete"], {})
        self.assertEqual(nv["LegacySchema"], {review.APPLE: ["boot-args"]})
        drivers = new["UEFI"]["Drivers"]
        self.assertEqual([d["Path"] for d in drivers if d["LoadEarly"] and d["Enabled"]],
                         [review.VARIABLE, "OpenRuntime.efi"])
        self.assertFalse(drivers[-1]["Enabled"])
        self.assertEqual(new["DeviceProperties"]["Add"][review.GPU],
                         {review.OPT_IN: b"\1", review.TRIAL: b"\1"})
        self.assertFalse(new["Kernel"]["Quirks"]["DisableIoMapper"])
        trial = new["Kernel"]["Add"][-1]
        self.assertEqual((trial["MinKernel"], trial["MaxKernel"]), ("24.6.0", "24.6.0"))
        with self.assertRaises(ValueError):
            review.candidate(new)

    def test_ambiguous_changes_rejected(self):
        for path, value in (
            (("NVRAM", "Delete"), {review.APPLE: ["boot-args"]}),
            (("NVRAM", "LegacySchema"), {review.APPLE: ["*"]}),
            (("NVRAM", "Add", review.APPLE, "boot-args"), "dart=0 dart=1"),
            (("NVRAM", "Add", review.APPLE, "boot-args"), "-v"),
            (("Misc", "Boot", "Timeout"), 0),
            (("Misc", "Security", "AllowSetDefault"), True),
            (("Kernel", "Add", 0, "MaxKernel"), "24.99.99"),
            (("Kernel", "Quirks", "DisableIoMapperMapping"), True),
            (("DeviceProperties", "Add", review.GPU, review.OPT_IN), True),
            (("UEFI", "Quirks", "RequestBootVarRouting"), False),
            (("UEFI", "Drivers", 0, "LoadEarly"), True),
            (("UEFI", "Drivers", 1, "Path"), "OpenRuntime.efi"),
        ):
            bad = copy.deepcopy(self.config)
            obj = bad
            for step in path[:-1]:
                obj = obj[step]
            obj[path[-1]] = value
            with self.subTest(path=path), self.assertRaises(ValueError):
                review.candidate(bad)

    def test_missing_driver_rejected_before_parsing_archive(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            archive = root/"fake"
            archive.write_bytes(b"test")
            (root/"Drivers").mkdir()
            with patch.object(review, "ARCHIVE_SIZE", 4), \
                    patch.object(review, "ARCHIVE_HASH", hashlib.sha256(b"test").hexdigest()), \
                    self.assertRaisesRegex(ValueError, "inventory"):
                review.release(archive, root)
