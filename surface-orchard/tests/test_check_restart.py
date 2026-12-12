import contextlib
import io
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_restart as check


class RestartTests(unittest.TestCase):
    def setUp(self):
        self.camera = {"front_scene": check.SCENE_ATTACHED, "scene_build": "continuous video trial",
                       "front_field": "standard", "driver_status": "stream stopped", "rear_id": "idle"}
        self.data = {"macos_build": "24G720", "legacy_camera_kext_loaded": False, "ac_power": True,
                     "front_camera_trial": self.camera}

    def test_no_nested_launchctl_pass_or_wrong_agent(self):
        args = [check.UU_DIR+"UURemoteService", "-agent"]
        config = {"Label":"com.netease.uuremote.agent", "ProgramArguments":args, "RunAtLoad":True,
                  "LimitLoadToSessionType":["Aqua", "LoginWindow"]}
        self.assertTrue(check.remote_agent(config))
        for replacement in (dict(Disabled=True), dict(RunAtLoad=False), dict(Program="/other"),
                            dict(LimitLoadToSessionType=["Aqua"]), dict(ProgramArguments=["/other"])):
            self.assertFalse(check.remote_agent(config | replacement))
        text = "\tprogram = /test\n\tstate = running\n"
        self.assertTrue(check.running(text, "/test"))
        self.assertFalse(check.running(text, "/other"))
        self.assertFalse(check.running(text + "\tstate = waiting\n", "/test"))
        self.assertFalse(check.running(text.replace("\tstate", "\t\tstate"), "/test"))

    def test_route_and_counter_are_observations(self):
        with patch.object(check, "query", side_effect=["  interface: en1\n", "\tstatus: active\n"]):
            self.assertTrue(check.route_present())
        with patch.object(check, "query", return_value="  interface: en10\n"):
            self.assertFalse(check.route_present())
        with patch.object(check, "query", return_value="0\n"):
            self.assertEqual(check.application_count(), 0)
        with patch.object(check, "query", return_value="") as call:
            with self.assertRaises(ValueError):
                check.application_count()
            self.assertNotIn("terminate", call.call_args.args[-1])

    def test_distinguish_already_running_from_verified_usb(self):
        for loaded in (False, True):
            if loaded:
                self.camera.update(scene_build=check.PACKED, front_field="wide", rear_pattern="idle")
            with patch.object(check.os, "getuid", return_value=501), patch.object(check, "verify_media") as verify, \
                 patch.object(check, "uu_present", side_effect=OSError("private")), \
                 patch.object(check, "route_present", side_effect=subprocess.TimeoutExpired("private", 1)), \
                 patch.object(check, "application_count", return_value=0), \
                 contextlib.redirect_stdout(io.StringIO()) as out:
                code = check.audit(self.data, "4", "4", Path.cwd(), Path.cwd())
            self.assertNotIn("private", out.getvalue())
            self.assertIn("Not confirmed: UU", out.getvalue())
            self.assertEqual(verify.call_count, 0 if loaded else 1)
            self.assertEqual(code, 0 if loaded else 77)
            self.assertEqual("configfile /camera.cfg" in out.getvalue(), not loaded)

    def test_fault_busy_or_ambiguous_driver_stops(self):
        for fields in (dict(driver_status="streaming"), dict(driver_status="stream shutdown unconfirmed"),
                       dict(scene_build="unknown"), dict(rear_id="busy"), dict(front_field="unknown"),
                       dict(scene_build=check.PACKED), dict(scene_build=check.PACKED, rear_pattern="fault")):
            with self.assertRaises(ValueError):
                check.camera_state(self.data | {"front_camera_trial":self.camera | fields}, "4", "4")
        with self.assertRaises(ValueError):
            check.camera_state(self.data, "4", "3")

    def test_picker_must_match_verified_policy(self):
        boot = {"ShowPicker":True, "Timeout":5}
        quirks = {"RequestBootVarRouting":True}
        config = {"Misc":{"Boot":boot}, "UEFI":{"Quirks":quirks}}
        check.check_picker(config)
        for mismatch in ({"ShowPicker":False}, {"Timeout":0}, {"Timeout":"5"}, {"Timeout":5.0}):
            with self.assertRaises(ValueError):
                check.check_picker(config | {"Misc":{"Boot":boot | mismatch}})
        with self.assertRaises(ValueError):
            check.check_picker(config | {"UEFI":{}})

    def test_verified_fallback_is_not_evidence_of_running_drivers(self):
        import stage_devices as devices
        import check_startup
        root = Path.cwd().resolve()
        files = {root/"SB2"/check.DUAL.slug/name: pin for name, pin in devices.BASE_PINS.items()}
        with patch.object(check.os, "getuid", return_value=501), patch.object(check, "verify_media") as media, \
             patch.object(check, "digest", side_effect=files.__getitem__), \
             patch.object(check_startup, "audit", return_value=1) as startup, \
             contextlib.redirect_stdout(io.StringIO()) as out:
            data = self.data | dict(marvell_build="native-attach-blocked")
            args = (data, "8", "8", root, root.parent)
            self.assertEqual(check.video_profile(*args), 77)
            self.assertIn("Do not attach", out.getvalue())
            self.assertIn("configfile /video.cfg", out.getvalue())
            media.assert_called_once_with(root, root.parent, check.DUAL)
            startup.assert_called_once_with(data, "8", "8", dual=True)
            startup.return_value = 0
            self.assertEqual(check.video_profile(*args), 0)
            for key in files:
                pin, files[key] = files[key], "changed"
                with self.assertRaises(ValueError):
                    check.video_profile(*args)
                files[key] = pin
            media.side_effect = ValueError("changed rescue")
            with self.assertRaises(ValueError):
                check.video_profile(*args)
            self.assertEqual(startup.call_count, 2)
