from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import update_front_scene as update
import normal_camera_warmup as normal


class SceneUpdateTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.usb = Path(tmp.name)
        self.kit = self.usb/"SB2"
        self.trial = self.kit/"front-scene"
        self.exe = self.trial/update.KEY
        self.exe.parent.mkdir(parents=True)
        self.old, self.new = self.usb/"old", self.usb/"new"
        self.exe.write_bytes(b"original")
        self.old.write_bytes(b"original")
        self.new.write_bytes(b"settled")
        self.a, self.b = map(update.digest, (self.old, self.new))
        sync = patch.object(update.subprocess, "run")
        sync.start()
        self.addCleanup(sync.stop)

    def swap(self, media):
        update.replace(self.trial, self.new, self.a, self.b, media)

    def test_switch_back(self):
        self.swap(Mock())
        self.assertEqual(update.digest(self.exe), self.b)
        update.replace(self.trial, self.old, self.b, self.a, Mock())
        self.assertEqual(update.digest(self.exe), self.a)
        self.assertEqual(list(self.kit.iterdir()), [self.trial])

    def test_normal_requires_positive_trial_evidence(self):
        camera = {"front_scene":normal.SCENE_ATTACHED, "scene_build":"warmup, fourth complete frame",
                  "driver_status":"complete scene"}
        report = {"front_camera_trial":camera, "macos_build":"24G720", "legacy_camera_kext_loaded":False}
        self.assertTrue(normal.confirmed(report))
        for key in report:
            self.assertFalse(normal.confirmed(report | {key:None}))
        for key in camera:
            self.assertFalse(normal.confirmed(report | {"front_camera_trial":camera | {key:None}}))
        for status in ("idle","empty raw payload","DMA halt unconfirmed; mappings retained"):
            self.assertFalse(normal.confirmed(report | {"front_camera_trial":camera | {"driver_status":status}}))

    def test_normal_refuses_rear_probe_and_unfamiliar_bundle(self):
        old = {update.EXE:update.ORIGINAL, "plist":"plist", "signature":"signature"}
        base = {update.PREFIX+k:v for k,v in old.items()}
        for pin in (update.ORIGINAL,update.SETTLED):
            with patch.object(normal,"inventory",return_value=old | {update.EXE:pin}):
                self.assertEqual(normal.normal_build(self.trial,base),pin)
        for changed in ({update.EXE:update.REAR}, {update.EXE:update.VIDEO}, {update.EXE:update.LIVE},
                        {update.EXE:update.NATIVE}, {"extra":"unexpected"}, {"plist":"different"}):
            with patch.object(normal,"inventory",return_value=old | changed), self.assertRaises(ValueError):
                normal.normal_build(self.trial,base)

    def test_refuse_changed_media_or_bytes(self):
        with self.assertRaises(OSError):
            self.swap(Mock(side_effect=[None, OSError("lost volume")]))
        self.assertEqual(update.digest(self.exe), self.a)
        self.new.write_bytes(b"bad")
        with self.assertRaises(ValueError):
            self.swap(Mock())
        self.assertEqual(update.digest(self.exe), self.a)
        self.new.write_bytes(b"settled")
        self.exe.write_bytes(b"unfamiliar")
        with self.assertRaises(ValueError):
            self.swap(Mock())
        self.assertEqual(self.exe.read_bytes(), b"unfamiliar")

    def test_only_known_builds_and_unchanged_rescue(self):
        (self.usb/"normal.cfg").write_bytes(update.RESCUE_ENTRY)
        (self.usb/"front-scene.cfg").write_bytes(update.SCENE.shortcut)
        (self.kit/"undo_front.py").write_bytes(update.HELPER.read_bytes())
        rescue = {"config.plist":update.NORMAL, **{str(i):"same" for i in range(381)}}
        base = {**rescue, "config.plist":"trial", update.KEY:update.ORIGINAL,
                update.PREFIX+"plist":"plist", update.PREFIX+"resources":"codesign"}
        def check(current, fallback=rescue):
            with patch.object(update, "inventory", side_effect=[fallback, current]):
                return update.checked_state(self.usb, base)
        self.assertEqual(check(base), update.ORIGINAL)
        self.assertEqual(check({**base, update.KEY:update.SETTLED}), update.SETTLED)
        self.assertEqual(check({**base, update.KEY:update.REAR}), update.REAR)
        self.assertEqual(check({**base, update.KEY:update.VIDEO}), update.VIDEO)
        self.assertEqual(check({**base, update.KEY:update.LIVE}), update.LIVE)
        self.assertEqual(check({**base, update.KEY:update.NATIVE}), update.NATIVE)
        with self.assertRaises(ValueError):
            check({**base, update.KEY:"unknown"})
        with self.assertRaises(ValueError):
            check({**base, "config.plist":"edited"})
        with self.assertRaises(ValueError):
            check(base, {**rescue, "config.plist":"edited"})
