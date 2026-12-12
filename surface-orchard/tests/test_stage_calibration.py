from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import stage_calibration as trial
import stage_front_id as stage


class CalibrationTests(unittest.TestCase):
    def test_one_executable_only(self):
        base={f"ref-{i}":"sha" for i in range(383)}
        base.update({"config.plist":"original",trial.KEY:trial.ORIGINAL})
        candidate=base | {trial.KEY:trial.CALIBRATION_SHA}
        trial.compare(base,candidate)
        for change in ({"extra":"file"},{"config.plist":"changed"},{trial.KEY:trial.NATIVE}):
            with self.assertRaises(ValueError):
                trial.compare(base,candidate | change)
        with self.assertRaises(ValueError):
            trial.compare(base | {"unexpected":"file"},candidate)

    def test_no_unverified_trial_or_reuse_of_shortcut(self):
        self.assertNotEqual(stage.CAMERA.slug,stage.SCENE.slug)
        self.assertNotEqual(stage.CAMERA.shortcut,stage.SCENE.shortcut)
        with self.assertRaises(ValueError):
            stage.trial_bundle(stage.CAMERA,None)
        with patch.object(stage,"digest",return_value="unknown"), self.assertRaises(ValueError):
            stage.trial_bundle(stage.CAMERA,Path("unverified"))
        with patch.object(stage,"digest",return_value=stage.CALIBRATION_SHA):
            self.assertEqual(stage.trial_bundle(stage.CAMERA,Path("verified")),Path("verified"))

    def test_existing_or_changed_stick_refused_even_with_valid_private_build(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(trial,"verify_inputs"), \
             patch.object(trial,"checked_state",return_value=trial.NATIVE) as state:
            usb=Path(tmp)
            trial.inspect(usb,Path("installed"),{}, {},ready=False)
            (usb/"camera.cfg").write_bytes(b"keep")
            with self.assertRaises(FileExistsError):
                trial.inspect(usb,Path("installed"),{}, {},ready=False)
            with self.assertRaises(ValueError):
                trial.inspect(usb,Path("installed"),{}, {},ready=True)
            state.return_value=trial.ORIGINAL
            with self.assertRaises(ValueError):
                trial.inspect(usb,Path("installed"),{}, {},ready=False)
            self.assertEqual((usb/"camera.cfg").read_bytes(),b"keep")
