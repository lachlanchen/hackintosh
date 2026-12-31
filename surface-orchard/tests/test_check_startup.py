import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_startup as check
from orchard_postboot import marvell_interface


class StartupTests(unittest.TestCase):
    def test_count_only_is_not_a_native_power_failure(self):
        from check_airdrop import station_status
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertFalse(station_status({"marvell_build": "normal-count-only"}, []))
        self.assertIn("unplug the Kingston", output.getvalue())
        self.assertIn("not native Wi-Fi", output.getvalue())

    def setUp(self):
        self.path = Path("/Library/LaunchDaemons/example.plist")
        self.args = ["/bin/sh", "/Library/Test Job/start.sh"]
        self.cfg = {"Label": "example", "ProgramArguments": self.args, "RunAtLoad": True}
        self.disabled = '\tdisabled services = {\n\t\t"example-other" => disabled\n\t}'
        self.job = ("\tstate = not running\n\truns = 1\n\tlast exit code = 0\n"
                    "\tprogram = /bin/sh\n\targuments = {\n\t\t/bin/sh\n\t\t/Library/Test Job/start.sh\n\t}\n"
                    "\tpath = /Library/LaunchDaemons/example.plist\n\tproperties = runatload | system service\n"
                    "\t\tstate = running\n")
        self.data = dict(macos_build="24G720", intel_accelerator_attached=True, legacy_camera_kext_loaded=False,
                         marvell_build="normal-count-only", marvell_controller_attached=True,
                         marvell_interface_published=True,
                         marvell_bluetooth_usb=True, front_camera_trial={
                             "front_scene": check.SCENE_ATTACHED, "scene_build": "continuous video trial",
                             "driver_status": "idle", "front_field": "standard"})

    def match(self, *, loaded=None, overrides=None, oneshot=True, **cfg):
        return check.job_matches(self.cfg | cfg, self.path, self.args, self.job if loaded is None else loaded,
                                 self.disabled if overrides is None else overrides, oneshot=oneshot)

    def test_one_shot_is_not_a_long_running_agent(self):
        self.assertTrue(self.match())
        self.assertFalse(self.match(oneshot=False))
        self.assertTrue(self.match(oneshot=False, loaded=self.job.replace("not running", "running")))
        for k, v in (("runs = 1", "runs = 0"), ("exit code = 0", "exit code = 1"),
                     ("start.sh", "other.sh"), ("example.plist", "other.plist"), ("runatload", "keepalive")):
            with self.subTest(k=k):
                self.assertFalse(self.match(loaded=self.job.replace(k, v)))

    def test_disabled_override_and_config_drift(self):
        for cfg in (dict(RunAtLoad=False), dict(Label="other"), dict(Program="/other"),
                    dict(ProgramArguments=self.args + ["other"]), dict(Disabled=True)):
            self.assertFalse(self.match(**cfg))
        self.assertFalse(self.match(overrides=""))
        disabled = self.disabled.replace("example-other", "example")
        self.assertFalse(self.match(overrides=disabled))
        self.assertTrue(self.match(overrides=disabled.replace("=> disabled", "=> enabled")))

    def test_port_must_belong_to_one_initialized_marvell(self):
        port = {"IOObjectClass":"IOEthernetInterface", "IOInterfaceType":6, "BSD Name":"en12"}
        controller = {"IOObjectClass":"MarvellW8897Controller", "MarvellFirmwareBands":127,
                      "IORegistryEntryChildren":[port, {"IOObjectClass":"UnrelatedClient"}]}
        self.assertTrue(marvell_interface([controller]))
        for nodes in ([], [port], [controller, controller], [controller | {"IOObjectClass":"Other"}]):
            self.assertFalse(marvell_interface(nodes))
        for bands in (None, True, -1, 0, 65536, "127"):
            self.assertFalse(marvell_interface([controller | {"MarvellFirmwareBands":bands}]))
        for children in (None, [], [port, port], [port | {"IOInterfaceType":71}],
                         [port | {"BSD Name":"en"}], [port | {"BSD Name":"en1 extra"}]):
            self.assertFalse(marvell_interface([controller | {"IORegistryEntryChildren":children}]))

    def test_trial_hardware_or_fault_does_not_pass_for_daily_build(self):
        self.assertTrue(all(check.runtime(self.data, "4", "4").values()))
        self.assertTrue(all(check.runtime(self.data, "5", "5").values()))
        self.assertFalse(all(check.runtime(self.data, "5", "4").values()))
        self.assertFalse(all(check.runtime(self.data, "4", "3").values()))
        for patch_data in (dict(macos_build="other"), dict(legacy_camera_kext_loaded=True),
                           dict(marvell_build="scan-list-trial"), dict(marvell_controller_attached=False),
                           dict(marvell_interface_published=False), dict(marvell_interface_published=1),
                           dict(marvell_bluetooth_usb=False), dict(intel_accelerator_attached=False)):
            self.assertFalse(all(check.runtime(self.data | patch_data, "4", "4").values()))
        for patch_data in (dict(scene_build="unbinned video trial"), dict(front_field="wide"),
                           dict(driver_status="stream descriptor fault"), dict(driver_status="shutdown unconfirmed")):
            data = self.data | {"front_camera_trial": self.data["front_camera_trial"] | patch_data}
            self.assertFalse(all(check.runtime(data, "4", "4").values()))

    def test_job_failure_is_scoped_and_does_not_print_raw_diagnostics(self):
        with patch.object(check, "camera_job", side_effect=OSError("private path")), \
             patch.object(check, "radio_job", return_value=True), patch.object(check, "agent", return_value=True), \
             contextlib.redirect_stdout(io.StringIO()) as text:
            self.assertEqual(check.audit(self.data, "4", "4"), 1)
        self.assertIn("CHECK: Standard-field", text.getvalue())
        self.assertIn("OK: Touch", text.getvalue())
        self.assertNotIn("private path", text.getvalue())

    def test_viewer_versions_and_dual_driver_cannot_mask_another_boot(self):
        for release in ("4", "5", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15"):
            self.assertTrue(all(check.runtime(self.data, release, release).values()))
        for release in (None, "3", "16"):
            self.assertFalse(all(check.runtime(self.data, release, release).values()))
        camera = self.data["front_camera_trial"] | dict(scene_build=check.DUAL_VIDEO, front_field="full",
                                                        rear_capture="stream stopped")
        data = self.data | dict(front_camera_trial=camera)
        self.assertFalse(all(check.runtime(data, "8", "8").values()))
        self.assertTrue(all(check.runtime(data, "8", "8", dual=True).values()))
        self.assertTrue(all(check.runtime(data, "9", "9", dual=True).values()))
        self.assertTrue(all(check.runtime(data, "10", "10", dual=True).values()))
        self.assertTrue(all(check.runtime(data, "11", "11", dual=True).values()))
        self.assertTrue(all(check.runtime(data, "13", "13", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "13", "12", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "11", "10", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "10", "8", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "9", "10", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "9", "8", dual=True).values()))
        self.assertFalse(all(check.runtime(data, "4", "4", dual=True).values()))
        for change in (dict(infrared_id="idle"), dict(front_field="standard"),
                       dict(rear_capture="shutdown unconfirmed"), dict(scene_build="continuous video trial"),
                       dict(driver_status="streaming", rear_capture="streaming")):
            trial = data | dict(front_camera_trial=camera | change)
            self.assertFalse(all(check.runtime(trial, "8", "8", dual=True).values()))
