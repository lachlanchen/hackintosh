from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import run_surface_batch as runner
from stage_front_id import batch_config


class BatchTests(unittest.TestCase):
    def test_only_reviewed_idle_driver(self):
        uuid="11111111-2222-3333-4444-555555555555"
        line="art.lazying.driver.OrchardFrontFrame (0.1.0) "+uuid+" <74>"
        state=dict(macos_build="24G720",intel_accelerator_attached=True,ac_power=True,
                   front_camera_trial={"test_frame":"idle"})
        self.assertTrue(runner.ready(line,state,uuid))
        for other in ("",line+"\n"+line,line.replace("4444","4445")):
            self.assertFalse(runner.ready(other,state,uuid))
        for update in (dict(ac_power=False),dict(front_camera_trial={"test_frame":"frame incomplete"}),
                       dict(intel_accelerator_attached=False),dict(macos_build="unknown")):
            self.assertFalse(runner.ready(line,state|update,uuid))

    def test_config_composition(self):
        k=lambda name: {"BundlePath":name+".kext"}
        c={"Kernel":{"Add":[k("base"),k("MarvellW8897Kext"),k("OrchardFrontFrame")]}}
        g={"Kernel":{"Add":[k("base"),k("OrchardGP106Aperture")]},"Misc":{"Boot":{"Timeout":5}}}
        merged=batch_config(c,g)
        self.assertEqual(merged["Kernel"]["Add"],c["Kernel"]["Add"]+[g["Kernel"]["Add"][-1]])
        self.assertEqual(merged["Misc"],g["Misc"])
        g["Kernel"]["Add"][0]["Enabled"]=False
        with self.assertRaises(ValueError): batch_config(c,g)

    def test_timeout(self):
        with patch.object(runner.subprocess,"run",side_effect=runner.subprocess.TimeoutExpired("test",45)):
            self.assertEqual(runner.call(["test"])["exit"],124)


if __name__=="__main__":
    unittest.main()
