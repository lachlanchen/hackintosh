from contextlib import ExitStack
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch

import fusion_state as state
import independent_devices as auto
import independent_infrared as ir
from test_independent_devices import endpoint


class Passive(unittest.TestCase):
    def setUp(self):
        release = patch.object(ir.camera, "release_build", return_value="11")
        self.build = release.start()
        self.addCleanup(release.stop)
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

    def test_cancelled_ticket_needs_color_release_and_never_rearms(self):
        self.change(ir.CANCELLED)
        self.assertEqual(ir.phase(self.nodes, 100), (83, ir.CANCELLED))
        for changes in (dict(FrontCaptureStatus="idle"), dict(FrontCaptureStatus="streaming"),
                        dict(RearCaptureStatus="stream idle timeout"), dict(InfraredPreviewDeadlineUS=99),
                        dict(OrchardCameraMapState="expired"), dict(InfraredPatternStatus="expired")):
            with self.subTest(changes=changes), patch.dict(self.cam, changes):
                self.assertRaises(ValueError, ir.phase, self.nodes, 100)
        self.cam.update(FrontCaptureStatus="idle", RearCaptureStatus="stream stopped")
        self.assertEqual(ir.phase(self.nodes, 100), (83, ir.CANCELLED))
        closed = ("session", 83, ir.CANCELLED)
        with patch.object(ir, "snapshot", return_value=closed), patch.object(ir, "attend") as attend:
            self.assertEqual(ir.run(), 77)
            self.assertRaises(ValueError, ir.prepare_still, closed, viewer=True, local=True)
            attend.assert_not_called()

    def test_closed_until_both_approvals_and_all_readbacks(self):
        first = ("session", 83, state.IDLE)
        observations = [(*first[:2], row) for row in (state.IDLE, ir.LIGHT, ir.STANDBY, ir.TESTED, state.ARMED)]
        faults = [(len(observations), None)]
        for n, (boot, ident, status) in enumerate(observations):
            faults.extend((n, value) for value in (("other", ident, status), (boot, ident+1, status),
                                                   observations[n-1], None))
        for bad, replacement in faults:
            with self.subTest(bad=bad, replacement=replacement), ExitStack() as stack:
                for obj, name in ((ir, "attend"), (ir, "helpers"), (ir, "camera_wiring"),
                                  (ir.camera, "verify_stream_release")):
                    stack.enter_context(patch.object(obj, name, return_value=True))
                stack.enter_context(patch("builtins.input", return_value="READY"))
                stack.enter_context(patch.object(ir.graphics_health, "trial_check"))
                calls = stack.enter_context(patch.object(ir.subprocess, "run", return_value=Mock(returncode=0)))
                rows = observations.copy()
                if bad < len(rows):
                    rows[bad] = replacement
                checked = stack.enter_context(patch.object(ir, "snapshot", side_effect=rows))
                if bad == len(rows):
                    self.assertEqual(ir.prepare_still(first), 0)
                else:
                    with self.assertRaises(ValueError):
                        ir.prepare_still(first)
                commands = [c.args[0][-1] for c in calls.call_args_list[1:]]
                self.assertEqual(commands, ["--pulse", "--standby", "--bars", "--allow-still"][:bad])
                self.assertEqual(checked.call_count, min(bad+1, len(rows)))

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

    def test_early_click_can_finish_without_reopening_or_rearming(self):
        done = (ir.DONE, 0)
        consumed = (ir.CONSUMED, 0)
        for rows, expected in (([done], 0), ([consumed, done], 0),
                               ([consumed, (state.ARMED, 1)], 77),
                               ([(ir.CANCELLED, 0)], 77)):
            with (patch.object(ir, "preview_state", side_effect=rows),
                  patch.object(ir, "camera_clients_present", return_value=False),
                  patch.object(ir, "snapshot", return_value=("boot", 83, ir.DONE)) as checked,
                  patch.object(ir.subprocess, "run") as launched, patch.object(ir.time, "sleep")):
                self.assertEqual(ir.view_once("boot", 83), expected)
                self.assertEqual(checked.call_count, int(expected == 0))
                launched.assert_not_called()

    def test_update_requires_same_idle_boot_camera_viewer_and_active_release(self):
        self.build.return_value = "13"
        with (patch("update_camera_app.idle") as idle, patch.object(ir, "snapshot") as snap,
              patch.object(ir.camera, "verify_stream_release", return_value="team"),
              patch.object(ir.camera, "require_active_release") as active,
              patch.object(ir, "viewer_seal", return_value="sealed") as seal):
            for status in (ir.LIGHT, ir.STANDBY, ir.TESTED, ir.CONSUMED, state.ARMED, None):
                snap.return_value = ("boot", 83, status) if status else None
                self.assertRaises(ValueError, ir.update_guard)
            for status in (ir.DONE, ir.CANCELLED, state.IDLE):
                snap.return_value = ("boot", 83, status)
                guard = ir.update_guard()
                guard()
                active.assert_called_with("team", "13")
                for changed in (("new", 83, status), ("boot", 84, status), ("boot", 83, ir.LIGHT)):
                    snap.return_value = changed
                    self.assertRaises(ValueError, guard)
            snap.return_value = ("boot", 83, state.IDLE)
            self.build.return_value = "12"
            self.assertRaises(ValueError, ir.update_guard)
            seal.return_value = "other"
            self.assertRaises(ValueError, guard)
            seal.return_value = "sealed"
            idle.side_effect = ValueError("busy")
            self.assertRaisesRegex(ValueError, "busy", guard)

    def test_dedicated_handoff_never_opens_an_rgb_window(self):
        for changed in (None, 882):
            with (patch.object(ir, "preview_state", return_value=(state.ARMED, 5_000_000)),
                  patch.object(ir, "infrared_viewer", side_effect=[881, changed]),
                  patch.object(ir.subprocess, "run") as launch):
                self.assertRaisesRegex(ValueError, "viewer changed", ir.view_once, "boot", 83, dedicated=881)
                self.assertEqual(launch.call_count, 1)
                self.assertEqual(launch.call_args.args[0][-2:], ["--args", "--infrared-standby"])

    def test_handoff_still_requires_active_release_identity_and_unmodified_bundle(self):
        for fault in ("changed", "inactive", "reboot", "stop", None):
            with (patch.object(ir, "viewer_seal", return_value="new" if fault == "changed" else "old"),
                  patch.object(ir, "stopped", return_value=fault == "stop"),
                  patch.object(ir, "attend"),
                  patch.object(ir.camera, "verify_stream_release") as verify,
                  patch.object(ir.camera, "require_active_release",
                               side_effect=ValueError() if fault == "inactive" else None),
                  patch.object(ir.camera, "run", return_value=b"other" if fault == "reboot" else b"boot"),
                  patch.object(ir, "view_once", return_value=0) as view):
                if fault:
                    self.assertRaises(ValueError, ir.handoff, "boot", 83, "old", "13", "team")
                    view.assert_not_called()
                else:
                    self.assertEqual(ir.handoff("boot", 83, "old", "13", "team"), 0)
                    view.assert_called_once_with("boot", 83)
                verify.assert_not_called()

    def test_local_pair_must_be_private_matched_and_not_linked(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(ir, "ROOT", Path(tmp).resolve()):
            folder = ir.ROOT / "build" / "ir-local.12345678"
            folder.mkdir(parents=True, mode=0o700)
            for name in ir.LOCAL:
                (folder / name).write_bytes(name.encode())
                (folder / name).chmod(0o700)
            self.assertRaises(ValueError, ir.local_tools)
            with patch.object(ir, "LOCAL", {name: ir.digest(folder / name) for name in ir.LOCAL}):
                tools = ir.local_tools()
                self.assertEqual(tools["ir-still"], (folder / "ir-still", "--allow-still"))
                self.assertEqual(tools["ir-standby"], (folder / "ir-guard", "--standby"))
                self.assertEqual(tools["ir-pattern"], ir.INFRARED["ir-pattern"])
                folder.chmod(0o755)
                self.assertRaises(ValueError, ir.local_tools)
                folder.chmod(0o700)
                guard = folder / "ir-guard"
                other = folder / "other"
                other.hardlink_to(guard)
                self.assertRaises(ValueError, ir.local_tools)
                guard.unlink()
                guard.symlink_to(other)
                self.assertRaises(ValueError, ir.local_tools)
                guard.unlink()
                other.rename(guard)
                guard.write_bytes(b"replacement")
                self.assertRaises(ValueError, ir.local_tools)

    def test_local_console_change_stops_before_privileged_check(self):
        pair = {"ir-pulse": (Path("/local/ir-guard"), "--pulse")}
        with patch.object(ir, "local_tools", side_effect=[pair, {}]), patch.object(ir.subprocess, "run") as call:
            call.return_value.returncode = 0
            self.assertRaisesRegex(ValueError, "helpers changed", ir.local_console, pair)
            call.assert_called_once_with([pair["ir-pulse"][0], "--check-console"],
                                         stdin=subprocess.DEVNULL, timeout=5)

    def test_local_still_never_types_or_advances_after_cancel(self):
        first = ("stable", 83, state.IDLE)
        rows = [(*first[:2], row) for row in (state.IDLE, ir.LIGHT, ir.STANDBY, ir.TESTED)]
        pair = {key: (Path("/local") / exe.name, flag) for key, (exe, flag) in ir.INFRARED.items()}
        stages = ["--check-console", "--check-console", "--pulse", "--standby", "--bars", "--allow-still"]
        for stop in range(len(stages) + 1):
            with self.subTest(stop=stop), ExitStack() as stack:
                for obj, name in ((ir, "attend"), (ir, "helpers"), (ir, "camera_wiring"),
                                  (ir.camera, "verify_stream_release")):
                    stack.enter_context(patch.object(obj, name, return_value=True))
                stack.enter_context(patch.object(ir, "local_tools", return_value=pair))
                stack.enter_context(patch.object(ir, "viewer_seal", return_value="seal"))
                stack.enter_context(patch.object(ir.graphics_health, "trial_check"))
                stack.enter_context(patch.object(type(ir.camera.VIEWER), "resolve", return_value=ir.camera.VIEWER))
                stack.enter_context(patch("surface_orchard.formats", return_value=0))
                stack.enter_context(patch("builtins.input", side_effect=AssertionError("Terminal input")))
                checked = stack.enter_context(patch.object(ir, "snapshot", side_effect=rows))
                view = stack.enter_context(patch.object(ir, "handoff", return_value=0))
                passed = []

                def run(args, **kwargs):
                    self.assertNotIn("-v", args)
                    if args[-1] in stages:
                        # --check-console returns before the device lookup;
                        # every actual action checks isatty(0) and isatty(1).
                        expected = subprocess.DEVNULL if args[-1] == "--check-console" else None
                        self.assertIsNone(kwargs.get("input"))
                        self.assertEqual(kwargs.get("stdin"), expected)
                        self.assertIsNone(kwargs.get("stdout"))
                        if passed:
                            self.assertEqual(args[:len(ir.ADMIN)], ir.ADMIN)
                        passed.append(args[-1])
                        if len(passed) == stop + 1:
                            return subprocess.CompletedProcess(args, 77)
                    return subprocess.CompletedProcess(args, 0)

                stack.enter_context(patch.object(ir.subprocess, "run", side_effect=run))
                if stop < 2:
                    self.assertRaisesRegex(ValueError, "unlocked", ir.prepare_still, first, viewer=True, local=True)
                else:
                    self.assertEqual(ir.prepare_still(first, viewer=True, local=True), 0 if stop == len(stages) else 77)
                self.assertEqual(passed, stages[:stop + 1])
                self.assertEqual(checked.call_count, max(0, len(passed) - 2))
                self.assertEqual(view.call_count, int(stop == len(stages)))

    def test_dedicated_view_needs_one_idle_launch_with_the_exact_mode(self):
        with (patch("update_camera_app.idle") as idle, patch.object(ir.time, "sleep"),
              patch.object(ir.subprocess, "run") as run):
            idle.side_effect = ValueError("existing viewer")
            self.assertRaisesRegex(ValueError, "existing", ir.open_infrared)
            run.assert_not_called()
            idle.side_effect = None
            run.side_effect = [None, subprocess.CompletedProcess([], 1, b""),
                               subprocess.CompletedProcess([], 0, b"881\n")]
            self.assertEqual(ir.open_infrared(), 881)
            self.assertEqual(run.call_args_list[0].args[0],
                             ["/usr/bin/open", "-a", str(ir.camera.VIEWER), "--args", "--infrared-standby"])
            run.side_effect = None
            for sample in (b"0\n", b"1\n", b"33\n88\n", b"88 --still\n"):
                run.return_value = subprocess.CompletedProcess([], 0, sample)
                self.assertRaises(ValueError, ir.infrared_viewer)
            run.return_value = subprocess.CompletedProcess([], 1, b"")
            self.assertRaisesRegex(ValueError, "No light", ir.open_infrared)

    def test_changed_standby_viewer_stops_before_indicator(self):
        self.build.return_value = "14"
        with ExitStack() as stack:
            for obj, name in ((ir, "attend"), (ir, "helpers"), (ir, "camera_wiring"),
                              (ir, "local_console"), (ir, "local_tools"), (ir, "viewer_seal"),
                              (ir.camera, "verify_stream_release"), (ir.graphics_health, "trial_check")):
                stack.enter_context(patch.object(obj, name, return_value=True))
            stack.enter_context(patch("surface_orchard.formats", return_value=0))
            stack.enter_context(patch.object(ir, "open_infrared", return_value=881))
            stack.enter_context(patch.object(ir, "infrared_viewer", return_value=882))
            command = stack.enter_context(patch.object(ir.subprocess, "run"))
            self.assertRaisesRegex(ValueError, "viewer changed", ir.prepare_still,
                                   ("stable", 83, state.IDLE), viewer=True, local=True)
            command.assert_not_called()

    def test_local_request_reaches_guarded_viewer_only(self):
        first = ("stable", 83, state.IDLE)
        with (patch.object(ir, "snapshot", return_value=first), patch.object(ir.fcntl, "flock"),
              patch.object(Path, "open"), patch.object(ir, "prepare_still", return_value=77) as check):
            self.assertRaises(ValueError, ir.run, prepare=True, local=True)
            check.assert_not_called()
            self.assertEqual(ir.run(prepare=True, viewer=True, local=True), 77)
            check.assert_called_once_with(first, viewer=True, local=True)

    def test_guided_still_requires_a_published_device_and_fresh_viewer(self):
        self.build.return_value = "12"
        first = ("stable", 83, state.IDLE)
        rows = [(*first[:2], row) for row in (state.IDLE, ir.LIGHT, ir.STANDBY, ir.TESTED)]
        for fault in ("no format", "graphics", "stale", "unattended", "app replaced", "cancel", "busy", None):
            with self.subTest(fault=fault), ExitStack() as stack:
                stack.enter_context(patch.object(ir.graphics_health, "trial_check",
                    side_effect=ValueError("graphics") if fault == "graphics" else None))
                stack.enter_context(patch.object(ir, "helpers"))
                stack.enter_context(patch.object(ir, "camera_wiring", return_value=True))
                stack.enter_context(patch.object(ir, "attend", side_effect=[None]*5 + [
                    ValueError("away") if fault == "unattended" else None]))
                stack.enter_context(patch.object(ir.camera, "verify_stream_release", return_value="same"))
                stack.enter_context(patch.object(ir, "viewer_seal",
                    side_effect=["old", "old", "old", "other" if fault == "app replaced" else "old"]))
                stack.enter_context(patch.object(ir.camera, "require_active_release"))
                stack.enter_context(patch.object(ir.camera, "run", return_value=b"other" if fault == "stale" else b"stable"))
                stack.enter_context(patch.object(ir, "stopped", return_value=False))
                stack.enter_context(patch.object(type(ir.camera.VIEWER), "resolve", return_value=ir.camera.VIEWER))
                stack.enter_context(patch("builtins.input", return_value="" if fault == "cancel" else "READY"))
                fmt = stack.enter_context(patch("surface_orchard.formats", return_value=77 if fault == "no format" else 0))
                actions = stack.enter_context(patch.object(ir.subprocess, "run", return_value=Mock(returncode=0)))
                readings = rows.copy()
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
                fmt.assert_called_once_with("12", "sealed")
                commands = [call.args[0] for call in actions.call_args_list]
                if fault == "no format":
                    self.assertEqual(commands, [])
                if fault == "graphics":
                    self.assertEqual(commands, [["/usr/bin/sudo", "-n", "-v"]])
                    continue
                launches = [cmd for cmd in commands if cmd[0] == "/usr/bin/open"]
                if fault != "no format":
                    self.assertEqual(commands[1], ["/usr/bin/open", str(ir.camera.VIEWER)])
                    self.assertEqual(launches, [commands[1]] * (1 if fault else 2))
                if fault in ("cancel", "busy"):
                    self.assertEqual(len(commands), 2)  # sudo and idle viewer, no light
                if not fault:
                    self.assertEqual(commands[-1], launches[0])
                    self.assertEqual(commands[-2][-1], "--allow-still")
