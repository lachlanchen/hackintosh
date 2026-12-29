"""Exercise the real macOS swap in a temporary tree, without running the radio."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import update_hotspot as app


@unittest.skipUnless(sys.platform == "darwin", "requires renamex_np")
class HotspotSwap(unittest.TestCase):
    def setUp(self):
        root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.target = root / "Hotspot.app"
        self.rollback = root / "hotspot-10-rollback"
        self.pair = [root / "first.app", root / "second.app"]
        for path, data in zip([self.target, *self.pair], (b"10", b"11", b"11")):
            (path / app.BINARY).parent.mkdir(parents=True)
            (path / app.BINARY).write_bytes(data)
        self.enterContext(patch.multiple(app, TARGET=self.target, TEN=app.inventory(self.target),
                                         ELEVEN=app.inventory(self.pair[0]), private_folder=lambda: root))
        self.idle = self.enterContext(patch.object(app, "idle"))
        self.verify = self.enterContext(patch.object(app.subprocess, "run"))

    def test_burst_keeps_prior_rollback(self):
        app.update(self.pair, apply=True)
        for path in self.pair:
            (path / app.BINARY).write_bytes(b"12")
        with patch.object(app, "TWELVE", app.inventory(self.pair[0])):
            with self.assertRaises(ValueError):
                app.update(self.pair, previous=True, burst=True)
            app.update(self.pair, burst=True, apply=True)
            self.assertEqual(app.inventory(self.target), app.TWELVE)
            self.assertEqual(app.inventory(self.rollback), app.TEN)
            for path in self.pair:
                (path / app.BINARY).write_bytes(b"13")
            with patch.object(app, "THIRTEEN", app.inventory(self.pair[0])):
                with self.assertRaises(ValueError):
                    app.update(self.pair, burst=True, send=True)
                app.update(self.pair, send=True, apply=True)
                self.assertEqual(app.inventory(self.target), app.THIRTEEN)
                self.assertEqual(app.inventory(self.rollback), app.TEN)
                app.update([], send=True, apply=True, restore=True)
                self.assertEqual(app.inventory(self.target), app.TWELVE)
            app.update([], burst=True, apply=True, restore=True)
            self.assertEqual(app.inventory(self.target), app.ELEVEN)
            app.update([], restore=True, apply=True)
            self.assertEqual(app.inventory(self.target), app.TEN)

    def test_restore_and_then_reapply(self):
        app.update(self.pair)
        self.assertFalse(self.rollback.exists())
        app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.ELEVEN)
        app.update([], restore=True, apply=True)
        self.assertEqual(app.inventory(self.target), app.TEN)
        self.assertEqual(app.inventory(self.rollback), app.ELEVEN)
        app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.ELEVEN)
        self.assertEqual(app.inventory(self.rollback), app.TEN)

    def test_last_second_launch_does_not_swap(self):
        self.idle.side_effect = [None, ValueError("running")]
        with self.assertRaisesRegex(ValueError, "running"):
            app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.TEN)
        self.idle.side_effect = None
        app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.ELEVEN)

    def test_readback_failure_undoes_swap(self):
        def verify(*args, **kwargs):
            if app.inventory(self.target) == app.ELEVEN:
                raise ValueError("signature rejected")
        self.verify.side_effect = verify
        with self.assertRaisesRegex(ValueError, "signature rejected"):
            app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.TEN)
        self.assertEqual(app.inventory(self.rollback), app.ELEVEN)

    def test_wrong_backup_and_repeated_build_refused(self):
        with self.assertRaisesRegex(ValueError, "independent"):
            app.update(self.pair[:1] * 2, apply=True)
        self.rollback.mkdir()
        with self.assertRaisesRegex(ValueError, "Unexpected"):
            app.update(self.pair, apply=True)
        self.assertEqual(app.inventory(self.target), app.TEN)
