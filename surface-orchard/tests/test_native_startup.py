from hashlib import sha256
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import native_startup as boot
import check_startup
import check_native_startup as audit


class NativeStartup(unittest.TestCase):
    def test_native_runtime_is_not_an_ordinary_lab_station(self):
        props = [{audit.START: b"\x0c"}]
        camera = dict(front_scene=audit.SCENE_ATTACHED, scene_build=audit.DUAL_VIDEO, front_field="full")
        current = dict(macos_build="24G720", native_revision="binding-12", lab_trial=None,
                       marvell_build="native-binding-trial", intel_accelerator_attached=True,
                       legacy_camera_kext_loaded=False, front_camera_trial=camera)
        self.assertTrue(audit.selected(current, props))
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
             patch.object(audit, "bluetooth_ready", return_value=True), patch.object(audit, "camera_job", return_value=True), \
             patch.object(audit, "radio_job", return_value=True) as job, patch.object(audit, "token") as token, \
             patch.object(audit, "connection") as link, patch("builtins.print"):
            token.return_value = False
            self.assertEqual(audit.check(), 77)
            token.return_value = True
            job.return_value = False
            self.assertEqual(audit.check(), 77)
            link.assert_not_called()
            job.return_value = True
            for result in (77, 0):
                link.return_value = result
                self.assertEqual(audit.check(), result)
            link.assert_called_with()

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
