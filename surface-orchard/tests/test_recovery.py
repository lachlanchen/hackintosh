import json
from pathlib import Path
import sys
import tempfile
import unittest

TOOLS = Path(__file__).parents[1] / "tools"
sys.path.insert(0, str(TOOLS))
import prepare_recovery
import verify_recovery


class RecoveryTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.source = self.root / "original/EFI"
        for name in verify_recovery.CRITICAL_FILES:
            path = self.source.parent / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(name.encode())
        self.kit = self.root / "recovery"
        self.uuid = "8774bc78-27eb-41f0-9241-ca49373bc929"

    def tearDown(self):
        self.directory.cleanup()

    def prepare(self):
        return prepare_recovery.prepare(self.source, self.kit, self.uuid)

    def test_round_trip_and_tamper_detection(self):
        self.assertEqual(self.prepare(), 5)
        verify_recovery.verify_backup(self.kit)
        (self.kit / "EFI/OC/config.plist").write_bytes(b"modified")
        with self.assertRaisesRegex(ValueError, "Checksum mismatch"):
            verify_recovery.verify_backup(self.kit)

    def test_existing_folder_not_overwritten(self):
        self.kit.mkdir()
        with self.assertRaises(FileExistsError):
            self.prepare()
        self.assertEqual(list(self.kit.iterdir()), [])

    def test_symlink_backup_rejected(self):
        (self.source / "outside").symlink_to(self.root)
        with self.assertRaisesRegex(ValueError, "symlink"):
            self.prepare()
        self.assertFalse(self.kit.exists())

    def test_manifest_cannot_escape_kit(self):
        self.prepare()
        path = self.kit / "manifest.json"
        manifest = json.loads(path.read_text())
        manifest["files"]["../outside"] = "0" * 64
        path.write_text(json.dumps(manifest))
        with self.assertRaisesRegex(ValueError, "Invalid manifest path"):
            verify_recovery.verify_backup(self.kit)

    def test_efi_filename_case_is_preserved(self):
        source = self.source / "BOOT/BOOTx64.efi"
        source.rename(source.with_name("bootx64.efi"))
        self.prepare()
        manifest = verify_recovery.verify_backup(self.kit)
        self.assertIn("EFI/BOOT/bootx64.efi", manifest["files"])
        self.assertIn("EFI/BOOT/bootx64.efi", verify_recovery.critical_names(manifest["files"]))

    def test_ambiguous_fat_filenames_rejected(self):
        names = list(verify_recovery.CRITICAL_FILES) + ["EFI/BOOT/bootx64.efi"]
        with self.assertRaisesRegex(ValueError, "Ambiguous"):
            verify_recovery.critical_names(names)

    def test_partition_identity_and_type_required(self):
        entry = {"path": "/dev/nvme0n1p1", "partuuid": self.uuid.upper(),
                 "parttype": verify_recovery.EFI_TYPE, "fstype": "vfat"}
        self.assertEqual(verify_recovery.find_efi([{"children": [entry]}], self.uuid), entry["path"])
        with self.assertRaises(ValueError):
            verify_recovery.find_efi([entry, entry], self.uuid)
        entry["fstype"] = "ext4"
        with self.assertRaises(ValueError):
            verify_recovery.find_efi([entry], self.uuid)


if __name__ == "__main__":
    unittest.main()
