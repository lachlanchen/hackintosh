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

    def test_switch_recheck_preserves_near_rollback(self):
        self.check_pair(15, "FIFTEEN", "SIXTEEN")

    def test_late_phone_search_preserves_switch_rollback(self):
        self.check_pair(16, "SIXTEEN", "SEVENTEEN")

    def test_retry_catalog_preserves_signal_rollback(self):
        self.check_pair(19, "NINETEEN", "TWENTY")

    def test_signal_catalog_preserves_carry_rollback(self):
        self.check_pair(18, "EIGHTEEN", "NINETEEN")

    def test_carry_catalog_preserves_wave_rollback(self):
        self.check_pair(17, "SEVENTEEN", "EIGHTEEN")

    def test_transition_only_preserves_retry_rollback(self):
        self.check_pair(20, "TWENTY", "TWENTY_ONE")

    def test_receipt_catalog_preserves_pulse_rollback(self):
        self.check_pair(22, "TWENTY_TWO", "TWENTY_THREE")

    def test_pulse_catalog_preserves_transition_rollback(self):
        self.check_pair(21, "TWENTY_ONE", "TWENTY_TWO")

    def check_pair(self, version, old, new):
        prior = self.target.parent / f"hotspot-{version-1}-rollback"
        prior.mkdir()
        pending = self.target.parent / f"hotspot-{version}-rollback"
        with patch.multiple(app, **{old: app.TEN, new: app.ELEVEN}):
            app.update(self.pair, from_version=version)
            self.assertFalse(pending.exists())
            app.update(self.pair, from_version=version, apply=True)
            self.assertEqual(app.inventory(self.target), app.ELEVEN)
            app.update([], from_version=version, restore=True)
            self.assertEqual(app.inventory(pending), app.TEN)
            app.update([], from_version=version, restore=True, apply=True)
            self.assertEqual(app.inventory(self.target), app.TEN)
            self.assertEqual(app.inventory(pending), app.ELEVEN)
        self.assertEqual(list(prior.iterdir()), [])

    def test_near_uses_its_own_numbered_rollback(self):
        prior = self.target.parent / "hotspot-13-rollback"
        prior.mkdir()
        with patch.multiple(app, FOURTEEN=app.TEN, FIFTEEN=app.ELEVEN):
            for _ in range(2):
                app.update(self.pair, from_version=14, apply=True)
                self.assertEqual(app.inventory(self.target), app.FIFTEEN)
                app.update([], from_version=14, restore=True, apply=True)
                self.assertEqual(app.inventory(self.target), app.FOURTEEN)
                self.assertEqual(app.inventory(self.target.parent / "hotspot-14-rollback"), app.FIFTEEN)
        self.assertEqual(list(prior.iterdir()), [])

    def test_numbered_release_keeps_older_backups(self):
        pending = self.target.parent / "hotspot-13-rollback"
        retained = self.target.parent / "hotspot-12-rollback"
        retained.mkdir()
        with patch.multiple(app, THIRTEEN=app.TEN, FOURTEEN=app.ELEVEN):
            for version in (8, 20, 21, 13.0, "13"):
                with self.assertRaises(ValueError):
                    app.update(self.pair, from_version=version)
            with self.assertRaises(ValueError):
                app.update(self.pair, from_version=13, send=True)
            app.update(self.pair, from_version=13)
            self.assertFalse(pending.exists())
            for _ in range(2):
                app.update(self.pair, from_version=13, apply=True)
                self.assertEqual(app.inventory(self.target), app.FOURTEEN)
                self.assertEqual(app.inventory(pending), app.THIRTEEN)
                app.update([], from_version=13, restore=True, apply=True)
                self.assertEqual(app.inventory(self.target), app.THIRTEEN)
                self.assertEqual(app.inventory(pending), app.FOURTEEN)
            self.assertTrue(retained.is_dir())
            self.assertFalse(list(retained.iterdir()))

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
