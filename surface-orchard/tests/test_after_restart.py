"""Daily boot comparisons with no device or service access."""
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
from uuid import UUID

import after_restart as audit


class ReturnFromMaintenance(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.folder = Path(tmp.name)
        self.data = dict(boot_session=str(UUID(int=11)), macos_build="24G720",
                         marvell_bluetooth_usb=True, orchard_menu_running=True, marvell_interface_published=True)

        def stub(module, name, value):
            p = patch.object(module, name, return_value=value)
            self.addCleanup(p.stop)
            return p.start()

        stub(audit, "private_folder", self.folder)
        stub(audit, "report", self.data)
        self.profile = stub(audit.native, "startup_profile", "normal")
        self.signature = stub(audit.bluetooth_health, "signature", "valid")
        self.counts = stub(audit.bluetooth_health, "crash_count", (0, 0, 0))
        self.controller = stub(audit, "controller", 0)
        self.transport = stub(audit, "hci_connected", True)
        self.touch = stub(audit.touch_status, "check", 0)
        self.guard = stub(audit.typing_status, "check", 0)
        self.files = stub(audit, "station_files", True)
        for name in ("dispatch", "menu", "camera_job"):
            stub(audit.defaults, name, True)
        for name in ("token", "power_observed"):
            stub(audit.native, name, True)
        self.station = stub(audit.check_station, "station", ("en5", (), "OrchardPort"))
        self.address = stub(audit.check_station, "ipv4", "local")
        self.join = stub(audit.check_station, "join_generation", (1, 2))
        self.extension = stub(audit.camera, "verify_stream_release", "matched")
        stub(audit.camera, "release_build", "13")
        self.video = stub(audit.camera, "camera_state", audit.camera.DUAL_VIDEO)

    def run_check(self, prepare=False, checkpoint=None):
        with redirect_stdout(io.StringIO()) as stream:
            result = audit.check(prepare=prepare, checkpoint=checkpoint)
        self.assertNotIn(self.data["boot_session"], stream.getvalue())
        return result

    def restart(self):
        self.assertEqual(self.run_check(True), 0)
        self.controller.assert_not_called()
        self.data["boot_session"] = str(UUID(int=22))

    def test_no_marker_same_boot_new_boot_and_no_replacement(self):
        self.assertEqual(self.run_check(), 77)
        self.assertEqual(self.run_check(True), 0)
        path, = self.folder.iterdir()
        self.assertEqual(path.stat().st_mode & 0o777, 0o600)
        old = path.read_bytes()
        self.assertEqual(self.run_check(True), 0)
        self.assertEqual(self.run_check(), 77)
        self.controller.assert_not_called()
        self.data["boot_session"] = str(UUID(int=22))
        self.assertEqual(self.run_check(True), 77)
        self.assertEqual(path.read_bytes(), old)
        self.assertEqual(self.run_check(), 0)
        self.controller.assert_called_once_with()
        self.counts.assert_called_with(UUID(int=22))
        self.video.assert_called_with(self.data, "13", "13")

    def test_bad_marker_does_not_trigger_or_overwrite(self):
        self.restart()
        path, = self.folder.iterdir()
        path.chmod(0o644)
        self.assertEqual(self.run_check(), 77)
        path.chmod(0o600)
        other = self.folder / "not-the-marker"
        os.link(path, other)
        self.assertEqual(self.run_check(), 77)
        path.unlink()
        path.symlink_to(other)
        self.assertEqual(self.run_check(True), 77)
        self.assertEqual(self.run_check(), 77)
        path.unlink()
        path.write_bytes(b"Z" * 64 + b"\n")
        path.chmod(0o600)
        self.assertEqual(self.run_check(), 77)
        self.controller.assert_not_called()

    def test_new_cycle_never_inherits_old_restart(self):
        self.restart()
        original, = self.folder.iterdir()
        old = original.read_bytes()
        self.assertEqual(self.run_check(checkpoint="daily-1"), 77)
        self.signature.return_value = "invalid"
        self.assertEqual(self.run_check(True, "daily-1"), 77)
        self.signature.return_value = "valid"
        self.assertEqual(self.run_check(checkpoint="daily-1"), 77)
        self.assertEqual(self.run_check(True, "daily-1"), 0)
        self.data["boot_session"] = str(UUID(int=33))
        self.assertEqual(self.run_check(True, "daily-1"), 77)
        self.assertEqual(self.run_check(checkpoint="daily-2"), 77)
        self.controller.assert_not_called()
        self.assertEqual(self.run_check(checkpoint="daily-1"), 0)
        self.assertEqual(original.read_bytes(), old)

    def test_checkpoint_must_be_a_short_local_name(self):
        for invalid in ("", "../escape", "/tmp/x", "one/two", "Name", "a\n", "a"*32):
            self.assertEqual(self.run_check(True, invalid), 77)
        self.assertFalse(list(self.folder.iterdir()))
        self.controller.assert_not_called()

    def test_changed_build_trial_and_missing_identity(self):
        self.data["macos_build"] = "other"
        self.assertEqual(self.run_check(True), 77)
        self.data["macos_build"] = "24G720"
        self.profile.return_value = "native"
        self.assertEqual(self.run_check(True), 77)
        self.profile.return_value = "normal"
        self.data["fusion_trial"] = "manual"
        self.assertEqual(self.run_check(True), 77)
        self.data.pop("fusion_trial")
        self.data["boot_session"] = str(UUID(int=0))
        self.assertEqual(self.run_check(True), 77)
        self.assertFalse(list(self.folder.iterdir()))
        self.controller.assert_not_called()

    def test_faults_hold_profiler_without_suppressing_independent_checks(self):
        self.restart()
        for signature, counts in (("invalid", (0, 0, 0)), ("unverified", (0, 0, 0)),
                                  ("valid", (1, 0, 0)), ("valid", (15, 14, 13))):
            self.signature.return_value = signature
            self.counts.return_value = counts
            self.touch.reset_mock()
            self.assertEqual(self.run_check(), 77)
            self.touch.assert_called_once_with()
        self.counts.side_effect = OSError
        self.assertEqual(self.run_check(), 77)
        self.controller.assert_not_called()

    def test_power_check_requires_usb_and_second_clean_sample(self):
        self.restart()
        self.data["marvell_bluetooth_usb"] = False
        self.assertEqual(self.run_check(), 77)
        self.controller.assert_not_called()
        self.data["marvell_bluetooth_usb"] = True
        self.counts.side_effect = [(0, 0, 0), (1, 1, 1)]
        self.assertEqual(self.run_check(), 77)
        self.controller.assert_called_once_with()

    def test_device_errors_are_independent(self):
        self.restart()
        self.join.side_effect = [(1, 2), (1, 3)]
        self.assertEqual(self.run_check(), 77)
        self.join.side_effect = None
        self.address.side_effect = ["local", "changed"]
        self.assertEqual(self.run_check(), 77)
        self.address.side_effect = None
        self.extension.side_effect = ValueError
        self.assertEqual(self.run_check(), 77)
        self.extension.side_effect = None
        self.guard.return_value = 77
        self.assertEqual(self.run_check(), 77)
        self.assertEqual(self.controller.call_count, 4)

    def test_transport_not_power_and_timing_not_a_join(self):
        self.restart()
        self.signature.return_value = "invalid"
        tail = (b"Orchard normal: claim, console=system, uptime=27s\n"
                b"Orchard normal: firmware request, console=system, uptime=48s\n"
                b"Orchard normal: native port published, console=system, uptime=51s\n")
        with patch("station_update.claim_tail", return_value=(tail, None)), redirect_stdout(io.StringIO()) as out:
            self.assertEqual(audit.check(), 77)
        self.assertIn("OK: Apple Bluetooth HCI transport connected", out.getvalue())
        self.assertIn("claim 27s, firmware request 48s, Wi-Fi published 51s", out.getvalue())
        self.controller.assert_not_called()
        self.signature.return_value = "valid"
        self.transport.return_value = False
        self.assertEqual(self.run_check(), 77)

    def test_installed_files_do_not_certify_a_stopped_boot(self):
        self.restart()
        self.data.update(marvell_controller_attached=True, marvell_interface_published=False,
                         marvell_bluetooth_usb=False)
        audit.defaults.dispatch.return_value = False
        audit.native.power_observed.return_value = False
        self.station.return_value = None
        with redirect_stdout(io.StringIO()) as output:
            self.assertEqual(audit.check(), 77)
        text = output.getvalue()
        self.assertIn("OK: Installed Wi-Fi and Bluetooth startup files", text)
        self.assertIn("CHECK: Radio job completed", text)
        self.assertIn("OK: One station startup claimed", text)
        self.assertIn("CHECK: Native station published", text)
        self.assertIn("CHECK: Apple Wi-Fi menu power", text)
        self.assertIn("Do not repeat firmware startup", text)
        audit.native.power_observed.assert_called_with(self.data["boot_session"])
        self.controller.assert_not_called()
