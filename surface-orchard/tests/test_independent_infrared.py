from contextlib import ExitStack
import unittest
from unittest.mock import Mock, patch

import fusion_state as state
import independent_devices as auto
import independent_infrared as ir
from test_independent_devices import endpoint


class Passive(unittest.TestCase):
    def setUp(self):
        self.cam = dict(IOObjectClass="OrchardFrontVideo", CFBundleIdentifier=state.CAMERA,
                        IORegistryEntryID=83, IOPCIUseDeviceMapper=True, FrontNativeField=True,
                        FrontPackedField=True, FrontField="full", FrontSceneABI=1, RearSceneABI=1,
                        FrontContinuousRate=24, RearContinuousRate=24, FrontSceneWarmup=3, FrontBurstCount=4,
                        FrontCaptureStatus="stream stopped", RearCaptureStatus="idle", InfraredPreviewABI=1,
                        OrchardBootPolicy="independent-video-v1", OrchardCameraMapState="rgb-ready",
                        OrchardInfraredPolicy="passive-once-v1")
        parent = endpoint("0:20:3", (0x8086, 0x9d32, 0x8086, 0x7270, 1, 0x048000),
                          state.CAMERA_KEYS + ("cio2-expired-seal", "independent-video", "independent-passive"),
                          self.cam)
        self.nodes = [parent]
        self.change(state.IDLE)

    def change(self, status):
        for key, value in zip(("Light", "ID", "Pattern", "Preview"), status):
            self.cam["Infrared"+key+"Status"] = value

    def test_independent_identity_no_manual_unlock(self):
        def report(uuid):
            return auto.observe(f"{state.CAMERA} (0.1.0) {uuid}", self.nodes, [], [])
        data = report(auto.PASSIVE_UUID)
        self.assertIs(data["auto_passive"], True)
        self.assertEqual(data["auto_video"], "rgb-ready")
        self.assertNotIn("fusion_next", data)
        self.assertNotIn("fusion_station", data)
        self.assertNotIn("auto_passive", report(auto.CAMERA_UUID))
        for obj, key in ((self.nodes[0], "orchard,independent-passive"), (self.cam, "OrchardInfraredPolicy")):
            value = obj.pop(key)
            self.assertNotIn("auto_passive", report(auto.PASSIVE_UUID))
            obj[key] = value

    def test_phase_is_single_driver_and_bounded(self):
        for row in (state.IDLE, ir.LIGHT, ir.STANDBY, ir.TESTED, ir.DONE):
            self.change(row)
            self.assertEqual(ir.phase(self.nodes, 100), (83, row))
        self.change(state.ARMED)
        for value in (None, True, 0, 99, 100, 30000101):
            self.cam["InfraredPreviewDeadlineUS"] = value
            with self.assertRaises(ValueError):
                ir.phase(self.nodes, 100)
        self.cam["InfraredPreviewDeadlineUS"] = 30000100
        self.assertEqual(ir.phase(self.nodes, 100), (83, state.ARMED))
        with self.assertRaises(ValueError):
            state.check_camera(self.cam, audit=True)
        for k, v in (("OrchardCameraMapState", "rgb-on-demand"), ("FrontCaptureStatus", "streaming"),
                     ("InfraredLightStatus", "idle"), ("RearContinuousRate", True), ("IORegistryEntryID", True)):
            original = self.cam[k]
            self.cam[k] = v
            with self.assertRaises(ValueError):
                ir.phase(self.nodes, 100)
            self.cam[k] = original

    def test_closed_until_both_approvals_and_all_readbacks(self):
        first = ("session", 83, state.IDLE)
        observations = [(first[0], first[1], row) for _, a, b in ir.STEPS for row in (a, b)]
        for bad in range(len(observations)+1):
            with ExitStack() as stack:
                for obj, name in ((ir, "attend"), (ir, "helpers"), (ir, "camera_wiring"),
                                  (ir.camera, "verify_stream_release")):
                    stack.enter_context(patch.object(obj, name, return_value=True))
                stack.enter_context(patch("builtins.input", return_value="READY"))
                calls = stack.enter_context(patch.object(ir.subprocess, "run", return_value=Mock(returncode=0)))
                rows = observations.copy()
                if bad < len(rows):
                    rows[bad] = ("other", *rows[bad][1:])
                stack.enter_context(patch.object(ir, "snapshot", side_effect=rows))
                if bad == len(rows):
                    self.assertEqual(ir.prepare_still(first), 0)
                else:
                    with self.assertRaises(ValueError):
                        ir.prepare_still(first)
                commands = [c.args[0][-1] for c in calls.call_args_list[1:]]
                self.assertEqual(commands, ["--pulse", "--standby", "--bars", "--allow-still"][:(bad+1)//2])

    def test_status_never_runs_helpers(self):
        with patch.object(ir, "snapshot", side_effect=ir.ExpiredStill("expired")), \
             patch.object(ir, "prepare_still") as run:
            self.assertEqual(ir.run(), 77)
            with self.assertRaises(ir.ExpiredStill):
                ir.run(prepare=True, viewer=True)
            run.assert_not_called()
        with patch.object(ir, "snapshot", return_value=("boot", 83, ir.DONE)), patch.object(ir, "prepare_still") as run:
            self.assertEqual(ir.run(), 0)
            run.assert_not_called()
        with patch.object(ir, "snapshot", return_value=None), patch.object(ir, "prepare_still") as run:
            self.assertEqual(ir.run(prepare=True), 77)
            run.assert_not_called()

    def test_passive_status_uses_driver_deadline_and_original_service(self):
        self.change(state.ARMED)
        self.cam["InfraredPreviewDeadlineUS"] = 3300000
        with (patch.object(ir.camera, "registry", return_value=self.nodes),
              patch.object(state, "uptime_us", side_effect=[1000000, 3300001, 1])):
            self.assertEqual(ir.preview_state(83), (state.ARMED, 2300000))
            self.assertEqual(ir.preview_state(83), (state.ARMED, 0))
            self.assertRaises(ValueError, ir.preview_state, 84)
            self.cam["InfraredPreviewDeadlineUS"] = 30000002
            self.assertRaises(ValueError, ir.preview_state, 83)

    def test_view_once_reports_release_not_pixels_or_a_second_capture(self):
        pending = (state.ARMED, 1000000)
        done = (ir.DONE, 0)
        consumed = ((*ir.TESTED[:3], "consumed"), 0)
        for readings, result in (([pending, consumed, done, done], 0),
                                 ([(state.ARMED, 0)], 77),
                                 ([pending, (state.ARMED, 0)], 77),
                                 ([pending, (ir.TESTED, 0)], 77)):
            with (self.subTest(result=result),
                  patch.object(ir, "preview_state", side_effect=readings),
                  patch.object(ir, "camera_clients_present", side_effect=[True, False]),
                  patch.object(ir.time, "sleep"),
                  patch.object(ir, "snapshot", return_value=("boot", 83, ir.DONE)) as checked,
                  patch.object(ir.subprocess, "run") as launched):
                self.assertEqual(ir.view_once("boot", 83), result)
                self.assertEqual(checked.call_count, int(result == 0))
                if len(readings) == 1:
                    launched.assert_not_called()
                else:
                    launched.assert_called_once_with(["/usr/bin/open", str(ir.camera.VIEWER)], check=True, timeout=5)
        with (patch.object(ir, "preview_state", side_effect=[pending, done]),
              patch.object(ir, "camera_clients_present", return_value=False),
              patch.object(ir, "snapshot", return_value=("different", 83, ir.DONE)),
              patch.object(ir.subprocess, "run")):
            self.assertRaises(ValueError, ir.view_once, "boot", 83)

    def test_guided_still_requires_a_published_device_and_fresh_viewer(self):
        first = ("stable", 83, state.IDLE)
        rows = [(first[0], first[1], row) for _, a, b in ir.STEPS for row in (a, b)]
        for fault in ("no format", "stale", "unattended", "app replaced", "cancel", "busy", None):
            with self.subTest(fault=fault), ExitStack() as stack:
                stack.enter_context(patch.object(ir, "helpers"))
                stack.enter_context(patch.object(ir, "camera_wiring", return_value=True))
                stack.enter_context(patch.object(ir, "attend", side_effect=[None]*5 + [
                    ValueError("away") if fault == "unattended" else None]))
                stack.enter_context(patch.object(ir.camera, "verify_stream_release",
                    side_effect=["same", "other" if fault == "app replaced" else "same"]))
                stack.enter_context(patch.object(type(ir.camera.VIEWER), "resolve", return_value=ir.camera.VIEWER))
                stack.enter_context(patch("builtins.input", return_value="" if fault == "cancel" else "READY"))
                fmt = stack.enter_context(patch("surface_orchard.formats", return_value=77 if fault == "no format" else 0))
                actions = stack.enter_context(patch.object(ir.subprocess, "run", return_value=Mock(returncode=0)))
                readings = rows.copy()
                if fault == "stale":
                    readings[-1] = ("other", 83, state.ARMED)
                if fault == "busy":
                    readings[0] = ValueError("camera client")
                stack.enter_context(patch.object(ir, "snapshot", side_effect=readings))
                stack.enter_context(patch.object(ir, "preview_state", side_effect=[(state.ARMED, 15000000),
                                                                                  (ir.DONE, 0)]))
                stack.enter_context(patch.object(ir, "camera_clients_present", return_value=False))
                readings.append((first[0], first[1], ir.DONE))
                if fault:
                    with self.assertRaises(ValueError):
                        ir.prepare_still(first, viewer=True)
                else:
                    self.assertEqual(ir.prepare_still(first, viewer=True), 0)
                fmt.assert_called_once_with("11", "sealed")
                commands = [call.args[0] for call in actions.call_args_list]
                if fault == "no format":
                    self.assertEqual(commands, [])
                launches = [cmd for cmd in commands if cmd[0] == "/usr/bin/open"]
                if fault != "no format":
                    self.assertEqual(commands[1], ["/usr/bin/open", str(ir.camera.VIEWER)])
                    self.assertEqual(launches, [commands[1]] * (1 if fault else 2))
                if fault in ("cancel", "busy"):
                    self.assertEqual(len(commands), 2)  # sudo and idle viewer, no light
                if not fault:
                    self.assertEqual(commands[-1], launches[0])
                    self.assertEqual(commands[-2][-1], "--allow-still")
