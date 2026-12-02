from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import run_surface_batch as runner
import stage_front_id as camera
from stage_front_id import batch_config


class BatchTests(unittest.TestCase):
    def test_scene_uses_only_cio2_and_preserves_hidden_gpu(self):
        cfg={"DeviceProperties":{"Add":{"existing":{"keep": b"w"}}},
             "ACPI":{"Add":[{"Path":"SSDT-RMDGPU.aml","Enabled":True}]}}
        camera.enable_scene(cfg)
        self.assertEqual(cfg["DeviceProperties"]["Add"],
                         {"existing":{"keep": b"w"},camera.CIO2:{"orchard,front-scene-trial": b"\1"}})
        with self.assertRaises(ValueError): camera.enable_scene(cfg)
        cfg["DeviceProperties"]["Add"]={}
        cfg["ACPI"]["Add"][0]["Enabled"]=False
        with self.assertRaises(ValueError): camera.enable_scene(cfg)
        self.assertEqual(cfg["DeviceProperties"]["Add"],{})

    def test_no_scene_build_or_media_access_without_signed_extension(self):
        with patch.object(camera,"verify_extension",side_effect=ValueError("not provisioned")), \
             patch.object(camera,"stage") as stage, patch.object(camera,"publish") as publish, \
             patch.object(camera.subprocess,"run") as build:
            with self.assertRaises(ValueError): camera.stage_scene(Path(__file__),[Path("invalid")]*2)
            stage.assert_not_called()
            publish.assert_not_called()
            build.assert_not_called()

    def test_development_archive_cannot_publish_scene_trial(self):
        with patch.object(camera,"verify_extension",return_value="TEST000001"), \
             patch.object(camera,"verify_release",side_effect=ValueError("not a release")), \
             patch.object(camera,"publish") as publish, patch.object(camera.subprocess,"run") as build:
            with self.assertRaisesRegex(ValueError,"not a release"):
                camera.stage_scene(Path(__file__),[Path("not-mounted")]*2)
            publish.assert_not_called()
            build.assert_not_called()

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

    def test_camera_retry_is_limited_to_a_clean_miss(self):
        passed={"exit":0,"message":"complete nonuniform test-mode frame"}
        for initial, retry in [(passed,False), ({"exit":124,"message":"timeout"},False),
                               ({"exit":1,"message":"PCI restore failed"},False),
                               ({"exit":1,"message":"no full frame in burst"},True),
                               ({"exit":1,"message":"complete frame, uniform colour profile"},True)]:
            record={}
            with self.subTest(initial=initial), patch.object(runner,"call",side_effect=[initial,passed]) as probe:
                self.assertEqual(runner.camera_modes(["front"],record),passed if retry else initial)
                options=[args[0][-1] for args,kwargs in probe.call_args_list]
                self.assertEqual(options,["--crop","--probe"] if retry else ["--crop"])
                self.assertEqual("binned" in record,retry)


if __name__=="__main__":
    unittest.main()
