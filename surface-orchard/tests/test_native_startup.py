from hashlib import sha256
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch
from uuid import uuid4

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import native_startup as boot
import check_startup
import check_native_startup as audit
import orchard_setup


class NativeStartup(unittest.TestCase):
    def test_login_wait_requires_exact_terminal_sequence_on_selected_profile(self):
        start = b"Orchard normal: prior early attempt incomplete; waiting for login, console=system, uptime=18s\n"
        waiting = b"Orchard normal: waiting before claim: console, console=system, uptime=18s\n"
        stop = b"Orchard normal: stopped: deadline. No retry., console=system, uptime=198s\n"
        sample = start + waiting + stop
        self.assertEqual(audit.login_timeout(b"old\n" + sample, normal=True), (18, 198))
        self.assertEqual(audit.login_timeout(sample.replace(b"normal", b"USB"), normal=False), (18, 198))
        self.assertIsNone(audit.login_timeout(sample, normal=False))
        for bad in (sample[:-1], sample + b"extra\n", waiting + stop, start + stop,
                    sample.replace(b"198s", b"17s"), sample.replace(b"198s", b"300s"),
                    start + waiting + stop.replace(b"system", b"user"),
                    start + waiting + b"Orchard normal: claim, console=system, uptime=27s\n" + stop):
            self.assertIsNone(audit.login_timeout(bad, normal=True))

    def test_work_label_requires_a_live_guard_and_usb_marker(self):
        with patch.object(audit, "registry", return_value=[{"QuietTimeAfterTyping": 400}]) as rows, \
                patch("typing_status.status", return_value=(0, "matched")) as guard:
            self.assertIn("plain", audit.profile_label("normal"))
            self.assertEqual(audit.profile_label(None), "unconfirmed")
            rows.assert_not_called()
            self.assertIn("work.cfg", audit.profile_label("native"))
            self.assertTrue(audit.profile_label("native",plugin=False).startswith("clean.cfg"))
            self.assertNotIn("clean.cfg", audit.profile_label("native",plugin=True))
            self.assertIn(" or ", audit.profile_label("native",plugin=0))
            rows.return_value[0]["QuietTimeAfterTyping"] = 401
            self.assertNotIn("clean.cfg", audit.profile_label("native",plugin=False))
            self.assertNotIn("work.cfg", audit.profile_label("native"))
            rows.return_value[0]["QuietTimeAfterTyping"] = 400
            guard.return_value = (77, "unconfirmed")
            self.assertNotIn("work.cfg", audit.profile_label("native"))
            rows.side_effect = OSError
            self.assertNotIn("work.cfg", audit.profile_label("native"))

    def test_native_runtime_is_not_an_ordinary_lab_station(self):
        props = [{audit.START: b"\x0c"}]
        camera = dict(front_scene=audit.SCENE_ATTACHED, scene_build=audit.DUAL_VIDEO, front_field="full")
        current = dict(macos_build="24G720", native_revision="binding-12", lab_trial=None,
                       marvell_build="native-binding-trial", intel_accelerator_attached=True,
                       legacy_camera_kext_loaded=False, front_camera_trial=camera)
        self.assertTrue(audit.selected(current, props))
        normal = [{audit.NORMAL_START: b"\x0c"}]
        both = [normal[0] | props[0]]
        self.assertTrue(audit.selected(current, normal, normal=True))
        for value, expected in ((normal,"normal"), (props,"native"), (both,None),
                                (normal+props,None), ([],None), ([{audit.NORMAL_START:True}],None)):
            with patch.object(audit,"registry",return_value=value):
                self.assertEqual(audit.startup_profile(current),expected)
                self.assertIsNone(audit.startup_profile(current | {"lab_trial":"passive"}))
        self.assertFalse(audit.selected(current, props, normal=True))
        self.assertFalse(audit.selected(current, normal))
        for mode in (True, False):
            self.assertFalse(audit.selected(current, both, normal=mode))
        for key in current:
            self.assertFalse(audit.selected({k:v for k,v in current.items() if k != key}, props))
        for change in (dict(front_field="standard"), dict(infrared_id="idle")):
            self.assertFalse(audit.selected(current | dict(front_camera_trial=camera|change), props))
        for invalid in ([], props*2, [{}], [{audit.START: b"\x01"}]):
            self.assertFalse(audit.selected(current, invalid))
        self.assertFalse(audit.selected(current | dict(lab_trial="combined"), props))
        self.assertFalse(audit.selected(current | dict(native_revision="binding-11"), props))

    def test_boot_requires_completed_job_and_link(self):
        data = dict(boot_session="test", marvell_bluetooth_usb=True, orchard_menu_running=True,
                    touch_agent_running=True)
        with patch.object(audit, "report", return_value=data), patch.object(audit, "registry", return_value=[]), \
             patch.object(audit, "selected", return_value=True), patch.object(audit, "trusted", return_value=True), \
             patch.object(audit, "station_phase", return_value="station and port registered; traffic not tested"), \
             patch.object(audit, "bluetooth_ready", return_value=True) as power, \
             patch.object(audit, "hci_connected", return_value=True) as transport, \
             patch.object(audit, "camera_job", return_value=True), \
             patch.object(audit, "radio_job", return_value=True) as job, patch.object(audit, "token") as token, \
             patch.object(audit, "connection") as link, patch("builtins.print"):
            token.return_value = False
            self.assertEqual(audit.check(), 77)
            token.return_value = True
            job.return_value = False
            self.assertEqual(audit.check(), 77)
            link.assert_not_called()
            job.return_value = True
            power.reset_mock()
            transport.return_value = False
            self.assertEqual(audit.check(), 77)
            power.assert_not_called()
            transport.return_value = True
            power.return_value = False
            with patch.object(audit, "profiler_ready", return_value=False), patch("builtins.print") as show:
                self.assertEqual(audit.check(), 77)
                show.assert_any_call("  OK: Marvell Bluetooth USB enumeration")
                show.assert_any_call("  OK: Apple Bluetooth HCI transport connected")
                show.assert_any_call("  CHECK: Built-in Bluetooth power verified")
                show.assert_any_call("Bluetooth service health check failed. Power unknown, not necessarily off.")
            link.assert_not_called()
            power.return_value = True
            for result in (77, 0):
                link.return_value = result
                self.assertEqual(audit.check(), result)
            link.assert_called_with()

    def test_startup_diagnoses_the_selected_path_without_retry(self):
        data = dict(boot_session="boot", marvell_bluetooth_usb=False)
        with patch.object(audit, "report", return_value=data), patch.object(audit, "registry", return_value=[]), \
             patch.object(audit, "selected", return_value=True), patch.object(audit, "trusted", return_value=False), \
             patch.object(audit, "station_phase") as phase, patch.object(audit, "camera_job", return_value=True), \
             patch.object(audit, "token") as token, patch.object(audit, "linked_port") as link, \
             patch.object(audit, "connection") as connection, patch("builtins.print") as show:
            def failed(normal):
                show.reset_mock()
                self.assertEqual(audit.check(normal=normal), 77)
                show.assert_any_call("Do not repeat attach or firmware startup.")
                connection.assert_not_called()
                return " ".join(str(call.args[0]) for call in show.call_args_list)

            phase.return_value = "waiting; no controller"
            token.return_value = False
            self.assertIn("Ordinary startup does not require", failed(True))
            self.assertIn("Kingston and active en1", failed(False))
            with patch.object(audit, "trusted", return_value=True), \
                 patch.object(audit, "radio_job", side_effect=lambda **kw: kw.get("stopped", False)), \
                 patch.object(audit, "current_login_timeout", return_value=(18,198)):
                text = failed(True)
                self.assertIn("expired at 198s", text)
                self.assertNotIn("No startup claim observed yet", text)
            token.return_value = True
            self.assertIn("Completion is not confirmed", failed(True))
            phase.return_value = None
            token.return_value = False
            self.assertNotIn("No startup claim observed yet", failed(False))
            link.assert_not_called()
            phase.return_value = "station and port registered; traffic not tested"
            link.return_value = None
            self.assertIn("No active Wi-Fi link observed", failed(True))
            link.return_value = ("en7", (4, 5, 6), "OrchardPort")
            self.assertIn("Marvell reports an active Wi-Fi link", failed(False))

    @patch("check_native_startup.subprocess.run")
    def test_power_observation_belongs_to_this_boot(self, run):
        session = uuid4()
        run.return_value.returncode = 0
        run.return_value.stdout = (str(session).upper() + "\n").encode()
        self.assertTrue(audit.power_observed(str(session)))
        self.assertEqual(run.call_args.args[0][-1], "appleWiFiPowerBoot")
        self.assertFalse(audit.power_observed(str(uuid4())))
        run.return_value.returncode = 1
        self.assertFalse(audit.power_observed(str(session)))

    @patch("builtins.print")
    @patch("check_native_startup.agent", return_value=True)
    @patch("check_native_startup.power_observed", return_value=True)
    @patch("check_native_startup.registry", return_value=[])
    @patch("check_native_startup.route_present", return_value=True)
    @patch("check_native_startup.linked_port")
    @patch("check_native_startup.join_generation")
    @patch("check_native_startup.ipv4", return_value="test-ip")
    def test_first_join_inputs(self, ip, gen, link, route, clients, power, job, log):
        idle = dict(driver_status="idle", rear_capture="idle")
        data = dict(ac_power=True, boot_session="A", front_camera_trial=idle)
        port = ("en5", (52, 53, 54), "OrchardPort")
        first = (50, "binding-12", 1, 1, 1)
        gen.return_value, link.return_value = first, port
        self.assertEqual(audit.first_join(data, []), ("A", (port, first, "test-ip")))
        route.return_value = False
        with patch.object(audit, "default_port") as default:
            default.return_value = b"en5"
            self.assertEqual(audit.first_join(data, [], direct=True), ("A", (port, first, "test-ip")))
            for other in (None, b"en1", b"en2", b"utun4"):
                default.return_value = other
                self.assertIsNone(audit.first_join(data, [], direct=True))
        route.return_value = True
        for obj, values in ((job, [False]), (power, [False]), (route, [False]), (clients, [[{}]]),
                            (link, [None, ("en1", *port[1:])]), (ip, [None]),
                            (gen, [None, (50, "binding-11", 1, 1, 1), (*first[:3], 1, 0),
                                   (*first[:3], 2, 1), (*first[:3], 2, 2)])):
            prior = obj.return_value
            for invalid in values:
                obj.return_value = invalid
                self.assertIsNone(audit.first_join(data, []))
            obj.return_value = prior
        self.assertIsNone(audit.first_join(data | dict(ac_power=False), []))
        for key in idle:
            self.assertIsNone(audit.first_join(data | dict(front_camera_trial=idle | {key:"streaming"}), []))
        self.assertNotIn("test-ip", str(log.call_args_list))

    @patch("builtins.print")
    @patch("check_native_startup.connection")
    @patch("check_native_startup.first_join")
    @patch("check_native_startup.startup")
    def test_bound_first_join_stops_on_mismatch(self, startup, first, traffic, log):
        inputs = ({}, [])
        stamp = ("A", ("port", "join", "local-address"))
        def test():
            return orchard_setup.main(["check-native-boot", "--sustain"])
        startup.return_value = None
        self.assertEqual(test(), 77)
        first.assert_not_called()
        startup.return_value = inputs
        first.return_value = None
        self.assertEqual(test(), 77)
        traffic.assert_not_called()
        first.return_value = stamp
        traffic.return_value = 77
        self.assertEqual(test(), 77)
        traffic.assert_called_once_with(https=True, sustain=True, expected=stamp[1], direct=False)
        traffic.return_value = 0
        startup.side_effect = [inputs, None]
        self.assertEqual(test(), 77)
        startup.side_effect = None
        for change in (None, ("B", stamp[1]), ("A", ("port", "different", "local-address"))):
            first.side_effect = [stamp, change]
            self.assertEqual(test(), 77)
        first.side_effect = None
        self.assertEqual(test(), 0)
        self.assertEqual(orchard_setup.main(["check-normal-boot", "--sustain"]), 0)
        startup.assert_called_with(normal=True)
        args = ["check-normal-boot", "--sustain-direct"]
        self.assertEqual(orchard_setup.main(args), 0)
        startup.assert_called_with(normal=True)
        first.assert_called_with(*inputs, direct=True)
        traffic.assert_called_with(https=True, sustain=True, expected=stamp[1], direct=True)
        first.side_effect = [stamp, None]
        self.assertEqual(orchard_setup.main(args), 77)
        startup.reset_mock()
        self.assertEqual(audit.check(direct=True, sustain=True), 77)
        self.assertEqual(audit.check(direct=True, normal=True), 77)
        with patch("sys.stderr"):
            for bad in (["check-native-boot", "--sustain-direct"], args+["--sustain"],
                        ["check-normal-boot", "--sustain-d"], ["wifi-link", "--sustain-direct"]):
                with self.assertRaises(SystemExit) as err:
                    orchard_setup.main(bad)
                self.assertEqual(err.exception.code, 2)
        startup.assert_not_called()
        self.assertNotIn("local-address", str(log.call_args_list))

    def setUp(self):
        self.original = boot.ROOT/"radio"/boot.SCRIPT
        self.prefix = (boot.ROOT/"radio/start-native.sh").read_bytes()
        self.dispatch = boot.compose(self.original.read_bytes(), self.prefix)

    def test_only_the_approved_dispatch_and_original(self):
        self.assertTrue(self.dispatch.endswith(self.original.read_bytes()))
        for before, prefix in ((b"", self.prefix), (self.original.read_bytes(), b""),
                               (self.original.read_bytes(), self.prefix+b"\n")):
            with self.assertRaises(ValueError):
                boot.compose(before, prefix)

    def test_install_failure_restores_original_without_restarting(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            dispatch = root/"dispatch"
            dispatch.write_bytes(self.dispatch)
            target = root/boot.SCRIPT
            shutil.copyfile(self.original, target)
            for name in boot.NATIVE_PINS:
                (root/name).touch()
            start = ("unchanged",)
            def trusted(path, expected):
                if path.name in boot.NATIVE_PINS:
                    return True
                return sha256(path.read_bytes()).hexdigest() == expected
            def admin(program, *args):
                self.assertIn(program, ("/usr/bin/install", "/bin/mv"))
                self.assertEqual(args[-1].parent, root)
                if program == "/usr/bin/install":
                    shutil.copyfile(*args[-2:])
                else:
                    args[-2].replace(args[-1])
            with patch.object(boot, "RADIO", root), patch.object(boot, "trusted", trusted), \
                 patch.object(boot, "admin", side_effect=admin) as requests, \
                 patch.object(boot, "radio_job", return_value=True), patch.object(boot, "live") as live:
                live.side_effect = [("changed",)]
                with self.assertRaises(ValueError):
                    boot.activate(self.original, dispatch, start)
                requests.assert_not_called()
                live.side_effect = [start, ("changed",)]
                with self.assertRaises(ValueError):
                    boot.activate(self.original, dispatch, start)
                self.assertEqual(requests.call_count, 4)
                self.assertEqual(target.read_bytes(), self.original.read_bytes())
                live.side_effect = [start, start]
                boot.activate(self.original, dispatch, start)
                self.assertEqual(target.read_bytes(), self.dispatch)
                self.assertEqual(requests.call_count, 6)

    def test_rejoin_is_required(self):
        current = dict(macos_build="24G720", ac_power=True, intel_accelerator_attached=True,
                       boot_session="B", native_revision="binding-12")
        with patch.object(boot, "report", return_value=current), patch.object(boot, "station", return_value=("en9",)), \
             patch.object(boot, "route_present", return_value=True), patch.object(boot, "ipv4", return_value=True), \
             patch.object(boot, "join_generation") as join:
            for generation in (None, (8,"binding-11",3,2,2), (8,"binding-12",3,1,1), (8,"binding-12",3,3,2)):
                join.return_value = generation
                with self.assertRaises(ValueError):
                    boot.live()
            join.return_value = (8,"binding-12",3,2,2)
            self.assertEqual(boot.live()[2], join.return_value)
            current["ac_power"] = False
            with self.assertRaises(ValueError):
                boot.live()

    def test_original_radio_identity_is_independent_of_new_helpers(self):
        self.assertEqual(sha256(self.original.read_bytes()).hexdigest(), check_startup.LEGACY_SCRIPT)
        self.assertEqual(sha256(self.dispatch).hexdigest(), check_startup.NATIVE_SCRIPT)
        self.assertNotEqual(check_startup.LEGACY_SCRIPT, check_startup.NATIVE_SCRIPT)
