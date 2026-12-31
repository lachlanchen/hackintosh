from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import camera_framing
import check_restart
import orchard_postboot as boot
import stage_calibration as stage
import stage_front_id as profiles
import surface_orchard


class DualVideoTests(unittest.TestCase):
    def setUp(self):
        self.driver = dict(IOObjectClass="OrchardFrontVideo", FrontPackedField=True, FrontNativeField=True,
                           FrontCaptureStatus="idle", FrontField="full", FrontBurstCount=4, FrontSceneWarmup=3,
                           RearSceneABI=1, RearContinuousRate=24, FrontContinuousRate=24, RearCaptureStatus="idle")
        self.data = dict(macos_build="24G720", legacy_camera_kext_loaded=False, ac_power=True,
                         boot_session="test", front_camera_trial=dict(front_scene=boot.SCENE_ATTACHED,
                         scene_build=check_restart.PACKED, front_field="full", driver_status="stream stopped",
                         rear_id="idle", rear_pattern="OV8865 bars verified"))
        self.base = {f"fixed-{i}":"ref" for i in range(383)}
        self.base.update({"config.plist":"original", stage.KEY:stage.ORIGINAL})
        self.dual = self.base | {stage.KEY:stage.DUAL_SHA}

    def classify(self, driver, uuid=boot.DUAL_UUID):
        result = boot.scene_build([{"IORegistryEntryChildren":[driver]}],
                                  f"art.lazying.driver.OrchardFrontVideo (0.1.0) {uuid}")
        return result

    def test_abi_and_kernel_must_agree(self):
        self.assertEqual(self.classify(self.driver)["scene_build"], boot.DUAL_VIDEO)
        for key in self.driver.keys() - {"IOObjectClass"}:
            bad = dict(self.driver)
            del bad[key]
            self.assertEqual(self.classify(bad)["scene_build"],"unknown or inconsistent")
        for changed in (dict(RearSceneABI=True), dict(RearContinuousRate=24.0), dict(FrontField="none"),
                        dict(RearPatternStatus="idle"), dict(RearIDStatus="idle"), dict(RearCaptureStatus=1)):
            self.assertEqual(self.classify(self.driver|changed)["scene_build"],"unknown or inconsistent")
        old = self.driver | dict(RearPatternStatus="idle", RearIDStatus="idle")
        self.assertEqual(self.classify(old, "2A54B276-7D3B-3659-9E05-35F0C3D373B1")["scene_build"],
                         "unknown or inconsistent")

    def test_only_devices_camera_has_an_ir_id(self):
        devices = self.driver | dict(InfraredIDStatus="idle")
        self.assertEqual(self.classify(devices, boot.DEVICES_CAMERA_UUID)["infrared_id"],"idle")
        for driver, uuid in ((devices,boot.DUAL_UUID),(self.driver,boot.DEVICES_CAMERA_UUID),
                             (devices|dict(InfraredIDStatus=False),boot.DEVICES_CAMERA_UUID)):
            self.assertEqual(self.classify(driver,uuid)["scene_build"],"unknown or inconsistent")

    def test_only_verified_closed_calibration_allows_publication(self):
        with patch.object(stage,"registry",return_value=[]) as clients:
            stage.require_calibration(self.data)
            for changed in (dict(front_field="wide"), dict(driver_status="idle"),
                            dict(rear_pattern="idle"), dict(rear_id="failed"), dict(scene_build=boot.DUAL_VIDEO)):
                with self.assertRaises(ValueError):
                    stage.require_calibration(self.data | {"front_camera_trial":self.data["front_camera_trial"]|changed})
            for state in (dict(ac_power=False),dict(legacy_camera_kext_loaded=True),dict(macos_build="future")):
                with self.assertRaises(ValueError):
                    stage.require_calibration(self.data|state)
            clients.return_value = [{}]
            with self.assertRaises(ValueError):
                stage.require_calibration(self.data)

    def test_distinct_entry_only(self):
        stage.compare(self.base,self.dual,stage.DUAL)
        for changed in ({"config.plist":"new"}, {stage.KEY:stage.CALIBRATION_SHA}, {"extra":"file"}):
            with self.assertRaises(ValueError):
                stage.compare(self.base,self.dual|changed,stage.DUAL)
        with patch.object(profiles,"digest",return_value=stage.CALIBRATION_SHA), self.assertRaises(ValueError):
            profiles.trial_bundle(stage.DUAL,Path("old"))
        with tempfile.TemporaryDirectory() as temp, patch.object(stage,"verify_inputs"), \
                patch.object(stage,"checked_state",return_value=stage.NATIVE), patch.object(stage,"signature"), \
                patch.object(stage,"inventory",return_value=self.base|{stage.KEY:stage.CALIBRATION_SHA}) as inv:
            root = Path(temp)
            entry = root/"camera.cfg"
            entry.write_bytes(stage.CAMERA.shortcut)
            def check():
                stage.inspect(root,Path("installed"),self.base,self.dual,ready=False,trial=stage.DUAL)
            check()
            inv.return_value = self.dual
            with self.assertRaises(ValueError):
                check()
            inv.return_value = self.base|{stage.KEY:stage.CALIBRATION_SHA}
            entry.write_bytes(b"other")
            with self.assertRaises(ValueError):
                check()
            entry.write_bytes(stage.CAMERA.shortcut)
            (root/"video.cfg").write_bytes(b"keep")
            with self.assertRaises(FileExistsError):
                check()
            self.assertEqual((root/"video.cfg").read_bytes(),b"keep")

    def test_live_preview_blocks_field_change_and_restart(self):
        cam = self.classify(self.driver) | {"front_scene":boot.SCENE_ATTACHED}
        data = self.data | {"front_camera_trial":cam}
        self.assertEqual(camera_framing.allowed(data,"standard"),"full")
        for build in ("5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15"):
            self.assertEqual(check_restart.camera_state(data,build,build),boot.DUAL_VIDEO)
        for pair in (("4","4"), ("6","7"), ("7","6"), ("7","8"), ("8","7"),
                     ("8","9"), ("9","8"), ("9","10"), ("10","9"), ("11","10"), ("10","11"),
                     ("12","11"), ("11","12"), ("12","13"), ("13","12"), ("14","13"), ("13","14"),
                     ("14","15"), ("15","14"), ("16","16")):
            with self.assertRaises(ValueError):
                check_restart.camera_state(data,*pair)
        for active in ("4","5"):
            with redirect_stdout(StringIO()) as out:
                surface_orchard.describe(data,"5",False,active)
            self.assertEqual("Rear transport: 800 x 600" in out.getvalue(), active=="5")
        for side in ("driver_status", "rear_capture"):
            for state in ("streaming", "stream shutdown unconfirmed", "stream idle timeout", "rear sync failed", None):
                active = data | {"front_camera_trial": cam | {side: state}}
                with self.subTest(side=side, state=state):
                    self.assertRaises(ValueError, camera_framing.allowed, active, "standard")
                    for build in ("5", "12", "13", "14", "15"):
                        self.assertRaises(ValueError, check_restart.camera_state, active, build, build)
