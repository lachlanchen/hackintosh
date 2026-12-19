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


class EarlyStationCases:
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        self.new = root/"candidate"
        self.policy = early.Policy(self.profile.name, sha256(b"old").hexdigest(),
                                   sha256(b"new").hexdigest(), self.profile.pending)
        self.target = root/self.policy.name
        self.backup = root/self.policy.backup
        other = early.NORMAL if self.profile == early.USB else early.USB
        self.other = root/other.name
        self.other.write_bytes(b"unchanged")
        self.target.write_bytes(b"old")
        self.new.write_bytes(b"new")
        (root/startup.SCRIPT).write_bytes(b"dispatch")
        pins = startup.EARLY_USB_PINS if self.profile == early.USB else startup.EARLY_PINS

        def trusted(path, pin):
            return not path.is_symlink() and path.is_file() and sha256(path.read_bytes()).hexdigest() == pin

        def admin(program, *args):
            self.assertIn(program, ("/usr/bin/install", "/bin/mv"))
            self.assertEqual(args[-1].parent, root)
            if program == "/usr/bin/install":
                shutil.copyfile(*args[-2:])
            else:
                args[-2].replace(args[-1])

        for p in (patch.multiple(early, RADIO=root, trusted=trusted, signed=Mock(),
                                 NORMAL_SCRIPT=sha256(b"dispatch").hexdigest()),
                  patch.multiple(startup, RADIO=root, trusted=trusted, admin=admin),
                  patch.dict(pins, {self.policy.backup: self.policy.previous, self.policy.name: self.policy.early})):
            p.start()
            self.addCleanup(p.stop)

    def tearDown(self):
        self.assertEqual(self.other.read_bytes(), b"unchanged")
        self.assertFalse(self.other.with_name(self.other.name + "-login").exists())

    def test_install_and_restore(self):
        early.install(self.new, lambda: None, self.policy)
        self.assertEqual(self.target.read_bytes(), b"new")
        self.assertEqual(self.backup.read_bytes(), b"old")
        self.assertRaises(ValueError, early.install, self.new, lambda: None, self.policy)
        early.restore(self.policy)
        early.restore(self.policy)
        self.assertEqual(self.target.read_bytes(), b"old")
        self.assertEqual(self.backup.read_bytes(), b"old")

    def test_failed_validation_restores_boot(self):
        for steps in ([ValueError()], [None, ValueError()]):
            self.assertRaises(ValueError, early.install, self.new, Mock(side_effect=steps), self.policy)
            self.assertEqual(self.target.read_bytes(), b"old")
            self.assertEqual(self.backup.read_bytes(), b"old")

    def test_early_upgrade_restores_exact_predecessor_and_keeps_login_backup(self):
        first = sha256(b"first").hexdigest()
        policy = early.Policy(self.policy.name, self.policy.previous, self.policy.early, self.policy.pending, first)
        self.target.write_bytes(b"first")
        self.backup.write_bytes(b"old")
        saved = self.target.with_name(policy.name + "-v1")
        with patch.dict(startup.FIRST_EARLY, {policy.name: first}):
            self.assertRaises(ValueError, early.install, self.new, Mock(side_effect=[None,ValueError()]), policy)
            self.assertEqual(self.target.read_bytes(), b"first")
            self.assertEqual(saved.read_bytes(), b"first")
            saved.write_bytes(b"wrong")
            self.assertRaises(ValueError, early.install, self.new, lambda: None, policy)
            self.assertEqual(self.target.read_bytes(), b"first")
            saved.write_bytes(b"first")
            early.install(self.new, lambda: None, policy)
            self.assertEqual(self.target.read_bytes(), b"new")
            self.assertEqual(self.backup.read_bytes(), b"old")
            early.restore(policy)
            self.assertEqual(self.target.read_bytes(), b"old")

    def test_backup_and_unknown_binary_are_not_overwritten(self):
        self.backup.write_bytes(b"other")
        self.assertRaises(ValueError, early.install, self.new, lambda: None, self.policy)
        self.assertEqual(self.backup.read_bytes(), b"other")
        self.assertEqual(self.target.read_bytes(), b"old")
        self.backup.write_bytes(b"old")
        self.target.write_bytes(b"unknown")
        self.assertRaises(ValueError, early.restore, self.policy)
        self.assertEqual(self.target.read_bytes(), b"unknown")

    def test_pending_attempt_and_unknown_profile_block_enable(self):
        with patch.object(early, "radio_job", return_value=True), patch.object(early, "route_present") as route:
            marker = early.RADIO/self.policy.pending
            marker.mkdir()
            self.assertRaises(ValueError, early.guard, self.policy)
            marker.rmdir()
            os.symlink(early.RADIO/"missing", marker)
            self.assertRaises(ValueError, early.guard, self.policy)
            marker.unlink()
            (early.RADIO/startup.SCRIPT).write_bytes(b"other")
            self.assertRaises(ValueError, early.guard, self.policy)
            route.assert_not_called()


class EarlyStationTests(EarlyStationCases, unittest.TestCase):
    profile = early.NORMAL


class EarlyUSBTests(EarlyStationCases, unittest.TestCase):
    profile = early.USB

    def test_usb_and_normal_do_not_share_pending_state(self):
        self.assertNotEqual(early.NORMAL.pending, early.USB.pending)
        (early.RADIO/early.NORMAL.pending).mkdir()
        with patch.object(early, "radio_job", return_value=True), \
             patch.object(early, "route_present", return_value=True), \
             patch.object(early.subprocess, "check_output", side_effect=[b"24G720", b"AC Power"]):
            early.guard(self.policy)

    def test_mixed_builds_fail_before_recovery_or_install(self):
        with patch.object(early, "detected_paths") as detect, patch.object(early, "install") as install:
            inputs = [early.ROOT/"build"/"candidate"/early.NORMAL.name] * 2
            self.assertRaises(ValueError, early.run, "enable", inputs, usb=True)
            detect.assert_not_called()
            install.assert_not_called()
