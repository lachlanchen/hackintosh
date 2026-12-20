from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import stage_daily as daily
import stage_station as station


class DailyTests(unittest.TestCase):
    def test_only_reviewed_radio_replaces_count_build(self):
        video = {f"x{i}": "stub" for i in range(381)} | daily.BASE_PINS
        names = {f"y{i}": "stub" for i in range(380)} | {
            daily.WIFI_BIN: daily.SCAN, daily.WIFI_INFO: video[daily.WIFI_INFO]}
        with patch.object(daily, "VIDEO_TREE", daily.fingerprint(video)), \
             patch.object(daily, "NAMES_TREE", daily.fingerprint(names)):
            self.assertEqual(daily.expected(video, names), video | {daily.WIFI_BIN: daily.SCAN})
            for key in video:
                with self.assertRaises(ValueError):
                    daily.expected(video | {key: "other"}, names)
            for key in names:
                with self.assertRaises(ValueError):
                    daily.expected(video, names | {key: "other"})

    def setUp(self):
        td = tempfile.TemporaryDirectory()
        self.addCleanup(td.cleanup)
        self.root = root = Path(td.name).resolve()
        self.usb, self.installed = root/"usb", root/"installed"
        self.usb.mkdir()
        self.installed.mkdir()
        self.kit = self.usb/"SB2"
        self.kit.mkdir()
        self.video, self.names = root/"video", root/"names"
        for base, payload in ((self.video, b"daily radio"), (self.names, b"names")):
            p = base/daily.WIFI_BIN
            p.parent.mkdir(parents=True)
            p.write_bytes(payload)
        (self.video/"config.plist").write_bytes(b"same configuration")
        (self.kit/"recovery").write_bytes(b"rescue")
        self.files = daily.inventory(self.video) | daily.inventory(self.names)

    def test_prepare_never_overwrites_or_repairs_unknown_target(self):
        dest = self.root/"daily"
        original = daily.inventory(self.video)
        with patch.object(daily, "BASE_PINS", original), patch.object(daily, "validate") as validate:
            def verify(p, files):
                if daily.inventory(p) != files:
                    raise ValueError("bad inventory")
            validate.side_effect = verify
            for _ in range(2):
                daily.prepare(self.video, self.names, dest, self.files)
            self.assertEqual(daily.inventory(dest), self.files)
            self.assertEqual(daily.inventory(self.video), original)
            (dest/"unrelated").write_bytes(b"retain")
            with self.assertRaises(ValueError):
                daily.prepare(self.video, self.names, dest, self.files)
            self.assertTrue((dest/"unrelated").is_file())

    def test_default_is_private_only(self):
        import types
        if not daily.os.getuid():
            self.skipTest("private profile build refuses root")
        with patch.object(daily, "DAILY", types.SimpleNamespace(profile=self.root/"daily")), \
             patch.object(daily, "DUAL", types.SimpleNamespace(profile=self.video)), \
             patch.object(daily, "NAMES", self.names), \
             patch.object(daily.subprocess, "check_output", return_value="24G720"), \
             patch.object(daily, "verify_media") as verify, patch.object(daily, "radio_job", return_value=True), \
             patch.object(daily, "inventory", return_value={}), patch.object(daily, "expected", return_value=self.files), \
             patch.object(daily, "prepare") as prepare, patch.object(daily, "publish_verified") as publish, \
             redirect_stdout(StringIO()):
            daily.run(self.usb, self.installed)
            prepare.assert_called_once()
            verify.side_effect = ValueError("changed recovery")
            with self.assertRaises(ValueError):
                daily.run(self.usb, self.installed, publish=True)
            publish.assert_not_called()

    def test_plus_requires_its_own_review_and_unused_destination(self):
        from dataclasses import replace
        import stage_plus as plus
        self.assertEqual(plus.PLUS.shortcut, b"if chainloader /SB2/plus/OpenCore.efi; then\n  boot\nfi\n")
        self.assertNotEqual(plus.PLUS.profile, plus.AUTO.profile)
        with patch.object(daily, "verify_inputs", return_value=(None, {}, None, None)), \
             patch.object(daily, "publish_verified") as publish, patch.object(plus, "check") as check:
            def attempt(trial):
                daily.add_profile(self.usb, self.installed, trial, self.files, lambda *_: None)
            with self.assertRaises(ValueError):
                attempt(plus.PLUS)
            with patch.object(plus, "TREE", daily.fingerprint(self.files)):
                with self.assertRaises(ValueError):
                    attempt(replace(plus.PLUS, revision="-0"))
                check.side_effect = ValueError("changed private file")
                with self.assertRaisesRegex(ValueError, "changed private file"):
                    attempt(plus.PLUS)
                check.assert_called_once_with(plus.PLUS.profile, self.files)
                (self.usb / "plus.cfg").touch()
                with self.assertRaises(FileExistsError):
                    attempt(plus.PLUS)
                publish.assert_not_called()

    def test_station_is_additive_and_versioned(self):
        trial = station.STATION
        self.assertEqual(trial.profile.name, "camera-station-5")
        self.assertEqual(trial.shortcut, b"if chainloader /SB2/station/OpenCore.efi; then\n  boot\nfi\n")
        old = self.usb/"normal.cfg"
        old.write_bytes(b"unchanged")
        entry = self.usb/"station.cfg"
        def publish(usb, part, protected, target, files):
            self.assertIs(target, trial)
            entry.write_bytes(target.shortcut)
        with patch.object(daily, "verify_inputs", return_value=({}, {}, None, None)), \
             patch.object(daily, "report", return_value={"ac_power": True}), \
             patch.object(daily, "route_present", return_value=True), \
             patch.object(daily, "publish_verified", side_effect=publish) as write, \
             patch.object(station, "validate") as validate:
            def add(target):
                daily.add_profile(self.usb, self.installed, target, {}, validate)
            with self.assertRaises(ValueError):
                add(station.DUAL)
            validate.side_effect = ValueError("unrecognized")
            with self.assertRaises(ValueError):
                add(trial)
            validate.side_effect = None
            entry.symlink_to(self.root/"missing")
            with self.assertRaises(FileExistsError):
                add(trial)
            entry.unlink()
            write.assert_not_called()
            add(trial)
            self.assertEqual(old.read_bytes(), b"unchanged")
            with self.assertRaises(FileExistsError):
                add(trial)
            write.assert_called_once()

    def test_explicit_add_is_bounded(self):
        with patch.object(daily, "validate"), patch.object(daily, "route_present", return_value=True) as route, \
             patch.object(daily, "verify_inputs", return_value=({}, {}, None, None)), \
             patch.object(daily, "report", return_value={"ac_power": True}), \
             patch.object(daily, "publish_verified") as publish:
            entry = self.usb/"daily.cfg"
            entry.write_bytes(b"prior")
            with self.assertRaises(FileExistsError):
                daily.add_reviewed(self.usb, self.installed, self.files)
            self.assertEqual(entry.read_bytes(), b"prior")
            entry.unlink()
            route.return_value = False
            with self.assertRaises(ValueError):
                daily.add_reviewed(self.usb, self.installed, self.files)
            publish.assert_not_called()
            route.return_value = True
            def changed(*args):
                entry.write_bytes(daily.DAILY.shortcut)
                (self.kit/"recovery").write_bytes(b"wrong")
            publish.side_effect = changed
            with self.assertRaisesRegex(ValueError, "inventory change"):
                daily.add_reviewed(self.usb, self.installed, {})
