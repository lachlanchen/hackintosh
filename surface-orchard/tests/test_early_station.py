from hashlib import sha256
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import early_station as early
import native_startup as startup
import check_startup as audit


class EarlyStationTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.new = root/"candidate"
        self.target = root/early.NAME
        self.backup = root/early.BACKUP
        self.target.write_bytes(b"old")
        self.new.write_bytes(b"new")
        (root/startup.SCRIPT).write_bytes(b"dispatch")
        pins = {name: sha256(data).hexdigest() for name, data in (
            ("EARLY", b"new"), ("PREVIOUS", b"old"), ("NORMAL_SCRIPT", b"dispatch"))}

        def trusted(path, pin):
            return not path.is_symlink() and path.is_file() and sha256(path.read_bytes()).hexdigest() == pin

        def admin(program, *args):
            self.assertIn(program, ("/usr/bin/install", "/bin/mv"))
            self.assertEqual(args[-1].parent, root)
            if program == "/usr/bin/install":
                shutil.copyfile(*args[-2:])
            else:
                args[-2].replace(args[-1])

        for p in (patch.multiple(early, RADIO=root, trusted=trusted, signed=Mock(), **pins),
                  patch.multiple(startup, RADIO=root, trusted=trusted, admin=admin),
                  patch.dict(startup.EARLY_PINS, {early.BACKUP: pins["PREVIOUS"], early.NAME: pins["EARLY"]})):
            p.start()
            self.addCleanup(p.stop)

    def test_install_and_restore(self):
        early.install(self.new, lambda: None)
        self.assertEqual(self.target.read_bytes(), b"new")
        self.assertEqual(self.backup.read_bytes(), b"old")
        self.assertRaises(ValueError, early.install, self.new, lambda: None)
        early.restore()
        early.restore()
        self.assertEqual(self.target.read_bytes(), b"old")
        self.assertEqual(self.backup.read_bytes(), b"old")

    def test_failed_validation_restores_boot(self):
        for steps in ([ValueError()], [None, ValueError()]):
            self.assertRaises(ValueError, early.install, self.new, Mock(side_effect=steps))
            self.assertEqual(self.target.read_bytes(), b"old")
            self.assertEqual(self.backup.read_bytes(), b"old")

    def test_backup_and_unknown_binary_are_not_overwritten(self):
        self.backup.write_bytes(b"other")
        self.assertRaises(ValueError, early.install, self.new, lambda: None)
        self.assertEqual(self.backup.read_bytes(), b"other")
        self.assertEqual(self.target.read_bytes(), b"old")
        self.backup.write_bytes(b"old")
        self.target.write_bytes(b"unknown")
        self.assertRaises(ValueError, early.restore)
        self.assertEqual(self.target.read_bytes(), b"unknown")

    def test_pending_attempt_and_unknown_profile_block_enable(self):
        with patch.object(early, "radio_job", return_value=True), patch.object(early, "route_present") as route:
            marker = early.RADIO/audit.EARLY_PENDING
            marker.mkdir()
            self.assertRaises(ValueError, early.guard)
            marker.rmdir()
            os.symlink(early.RADIO/"missing", marker)
            self.assertRaises(ValueError, early.guard)
            marker.unlink()
            (early.RADIO/startup.SCRIPT).write_bytes(b"other")
            self.assertRaises(ValueError, early.guard)
            route.assert_not_called()
