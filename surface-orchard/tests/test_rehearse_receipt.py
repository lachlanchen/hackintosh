import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import rehearse_receipt as trial


class Receipt(unittest.TestCase):
    def test_only_reviewed_radio_changes(self):
        radio, gpu = trial.review.WIFI_BIN, trial.review.GPU_BIN
        original = {str(i): "1"*64 for i in range(390)}
        original.update({radio: trial.PULSE_RADIO, gpu: trial.flow.POWER_LINES[1]})
        expected = original | {radio: trial.clients.RADIO}
        with patch.object(trial.mesh, "PULSE_TREE", trial.fingerprint(original)), \
                patch.object(trial, "TREE", trial.fingerprint(expected)), \
                patch.object(trial, "check_daily_devices") as daily:
            self.assertEqual(trial.project(original, trial.clients.RADIO), expected)
            daily.assert_called_once_with("receipt", expected)
            for key in [radio, gpu, "1"]:
                self.assertRaises(ValueError, trial.project, original | {key: "2"*64}, trial.clients.RADIO)
            self.assertRaises(ValueError, trial.project, original, trial.PULSE_RADIO)
            self.assertEqual(original[radio], trial.PULSE_RADIO)

    def test_incomplete_profile_refused_before_file_access(self):
        with patch.object(trial.lease.base, "validation") as validate:
            self.assertRaisesRegex(ValueError, "Incomplete", trial.wake.verify, None, None,
                                   receipt_turns=True, embedded=True)
            validate.assert_not_called()

    def test_no_ambiguous_startup_build(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            folder = root / "build/receipt-clients.test"
            folder.mkdir(parents=True, mode=0o700)
            path = folder / "build/boot-power.a/second/boot-power"
            path.parent.mkdir(parents=True)
            path.write_bytes(b"test")
            path.chmod(0o700)
            pins = {"build/boot-power.*/second/boot-power": trial.digest(path)}
            with patch.object(trial.review, "ROOT", root), patch.object(trial, "HELPERS", pins):
                first = path.parent.parent / "first/boot-power"
                first.parent.mkdir()
                first.write_bytes(b"wrong")
                first.chmod(0o700)
                self.assertRaisesRegex(ValueError, "differ", trial.check_clients, folder)
                first.write_bytes(b"test")
                trial.check_clients(folder)
                extra = folder / "build/boot-power.b/second/boot-power"
                extra.parent.mkdir(parents=True)
                extra.write_bytes(b"test")
                self.assertRaisesRegex(ValueError, "ambiguous", trial.check_clients, folder)
                path.unlink()
                extra.unlink()
                self.assertRaisesRegex(ValueError, "Missing", trial.check_clients, folder)
