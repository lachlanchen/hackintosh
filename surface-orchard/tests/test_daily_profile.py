from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import stage_daily as daily
import stage_front_id as profiles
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

    def publish_fixture(self, mode, *, final_error=None):
        trial = SimpleNamespace(profile=self.video, slug="fixture", shortcut=b"boot")
        part = {"DeviceNode": str(self.root/"fake-node")}
        device = SimpleNamespace(st_rdev=self.usb.stat().st_dev)
        real_stat = os.stat
        expected = daily.inventory(self.video)

        def stat(path, *args, **kwargs):
            return device if path == part["DeviceNode"] else real_stat(path, *args, **kwargs)

        def publish(source, target, *, exclusive):
            self.assertTrue(exclusive)
            self.assertEqual(source.parent, self.kit)
            self.assertEqual(target, self.kit/"fixture")
            self.assertFalse((self.usb/"fixture.cfg").exists())
            if mode == "race":
                target.mkdir()
                raise FileExistsError
            source.rename(target)
            if mode == "corrupt":
                (target/"config.plist").write_bytes(b"changed")

        reads=[]
        def disk(path):
            self.assertEqual(path,self.usb)
            reads.append((self.usb/"fixture.cfg").exists())
            if reads[-1] and final_error:
                if reads.count(True)==1 or final_error=="repeat":
                    raise subprocess.TimeoutExpired("diskutil info",12)
                if final_error=="changed":
                    return part | {"VolumeUUID": "different"}
                if final_error=="payload":
                    (self.kit/"fixture/config.plist").write_bytes(b"different")
            return part

        with patch.object(profiles, "disk", side_effect=disk), patch.object(os, "stat", stat), \
             patch.object(profiles.subprocess, "run"), patch.object(profiles, "exchange", publish):
            profiles.publish_verified(self.usb, part, {}, trial, expected)
        return reads

    def test_final_identity_timeout_retries_read_only(self):
        self.assertEqual(self.publish_fixture("ok", final_error="timeout"), [False]*3+[True]*2)
        self.assertEqual(daily.inventory(self.kit/"fixture"), daily.inventory(self.video))
        self.assertEqual((self.usb/"fixture.cfg").read_bytes(), b"boot")

    def test_final_identity_timeout_never_accepts_a_changed_volume(self):
        with self.assertRaisesRegex(ValueError, "Recovery medium changed"):
            self.publish_fixture("ok", final_error="changed")

    def test_final_identity_retry_still_reads_the_entire_profile(self):
        with self.assertRaisesRegex(ValueError, "Final readback failed"):
            self.publish_fixture("ok", final_error="payload")

    def test_second_final_identity_timeout_stops_verification(self):
        with self.assertRaises(subprocess.TimeoutExpired):
            self.publish_fixture("ok", final_error="repeat")

    def test_publish_keeps_fat_parent_and_verifies_before_shortcut(self):
        self.publish_fixture("ok")
        self.assertEqual(daily.inventory(self.kit/"fixture"), daily.inventory(self.video))
        self.assertEqual((self.usb/"fixture.cfg").read_bytes(), b"boot")

    def test_publish_keeps_competing_folder_and_cleans_only_its_staging_tree(self):
        with self.assertRaises(FileExistsError):
            self.publish_fixture("race")
        self.assertEqual(set(self.kit.iterdir()), {self.kit/"recovery", self.kit/"fixture"})
        self.assertEqual(list((self.kit/"fixture").iterdir()), [])
        self.assertFalse((self.usb/"fixture.cfg").exists())

    def test_changed_tree_has_no_boot_shortcut(self):
        with self.assertRaisesRegex(ValueError, "Published directory changed"):
            self.publish_fixture("corrupt")
        self.assertFalse((self.usb/"fixture.cfg").exists())

    @unittest.skipUnless(sys.platform == "darwin" and os.environ.get("ORCHARD_FAT_FIXTURE") == "1",
                         "opt-in disposable macOS FAT32 image")
    def test_fat32_parent_on_disk(self):
        image = self.root/"fixture.dmg"
        mount = self.root/"scratch"
        mount.mkdir()
        subprocess.run(["/usr/bin/hdiutil", "create", "-size", "128m", "-layout", "NONE",
                        "-fs", "MS-DOS FAT32", "-volname", "ORCHARDTEST", image], check=True)
        subprocess.run(["/usr/bin/hdiutil", "attach", "-quiet", "-nobrowse", "-mountpoint", mount, image],
                       check=True)
        try:
            part = profiles.disk(mount)
            self.assertEqual(part["MountPoint"], str(mount))
            self.assertEqual(part["FilesystemType"], "msdos")
            self.assertEqual(part["VolumeName"], "ORCHARDTEST")
            (mount/"SB2").mkdir()
            trial = SimpleNamespace(profile=self.video, slug="fixture", shortcut=b"boot")
            profiles.publish_verified(mount, part, {}, trial, daily.inventory(self.video))
            self.assertEqual((mount/"fixture.cfg").read_bytes(), b"boot")
        finally:
            subprocess.run(["/usr/bin/hdiutil", "detach", "-quiet", mount], check=True)
        subprocess.run(["/sbin/fsck_msdos", "-n", image], check=True)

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
