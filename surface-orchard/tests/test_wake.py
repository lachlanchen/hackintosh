"""Wake's file-only path must never convert a failed station into live permission."""
from pathlib import Path
import unittest
from unittest.mock import patch

import stage_wake as wake
import wake_startup as boot

CLAIM = b"Orchard normal: claim, console=user, uptime=107s\n"
WAIT = b"Orchard normal: waiting before firmware: registryChanged, console=user, uptime=120s\n"
STOP = b"Orchard normal: stopped: deadline. No retry., console=user, uptime=153s\n"


class Wake(unittest.TestCase):
    def test_only_stopped_user_pre_firmware_interval(self):
        valid = CLAIM + WAIT + WAIT.replace(b"120", b"139") + STOP
        self.assertTrue(boot.deadline(valid))
        self.assertTrue(boot.deadline(b"older boot\n" + CLAIM + WAIT + STOP))
        for broken in (CLAIM + STOP, WAIT + STOP, valid[:-1], valid + b"newer\n", valid + STOP,
                       valid.replace(b"120", b"141"), valid.replace(b"120", b"106"),
                       valid.replace(b"139", b"154"), valid.replace(b"153", b"288"),
                       valid.replace(b"107", b"125"), valid.replace(b"139", b"119"),
                       valid.replace(b"user", b"system", 1), valid.replace(b"user", b"system"),
                       valid.replace(b"firmware", b"attachment"), valid.replace(b"deadline", b"power"),
                       valid.replace(b"registryChanged", b"configuration"), valid.replace(b"\n", b"\r\n"),
                       CLAIM + WAIT + b"Orchard normal: firmware request\n" + WAIT + STOP):
            with self.subTest(broken=broken):
                self.assertFalse(boot.deadline(broken))

    def test_two_binaries_only_and_both_pins(self):
        files = {str(i): str(i) for i in range(390)}
        radio, gpu = wake.review.WIFI_BIN, wake.review.GPU_BIN
        files.update({radio: wake.ORIGINAL, gpu: wake.review.POWER_FENCED[1]})
        expected = files | {radio: wake.RADIO, gpu: wake.POWER_SETTLE[1]}
        with patch.object(wake.mesh, "HOST_TREE", wake.fingerprint(files)), \
                patch.object(wake.mesh, "WAKE_TREE", wake.fingerprint(expected)):
            self.assertEqual(wake.project(files, wake.RADIO, wake.POWER_SETTLE[1]), expected)
            for a, b, c in ((files, wake.ORIGINAL, wake.POWER_SETTLE[1]),
                            (files, wake.RADIO, wake.review.POWER_FENCED[1]),
                            (files | {"1": "changed"}, wake.RADIO, wake.POWER_SETTLE[1])):
                self.assertRaises(ValueError, wake.project, a, b, c)
        self.assertEqual(files[radio], wake.ORIGINAL)
        self.assertRaises(ValueError, wake.helper, "../request-peer")

    def test_partial_update_and_failed_postcheck_restore(self):
        services = {j: Path(j.HELPER.name) for j, _, _ in boot.JOBS}
        for step in ("first", "second", "menu", "ready", "complete"):
            with self.subTest(step=step), patch.object(boot, "installed"), \
                    patch.object(boot.power, "verify"), patch.object(boot.station, "signed"), \
                    patch.object(boot.os.path, "lexists", return_value=True), \
                    patch.object(boot.station, "install"), patch.object(boot.power, "swap") as swap, \
                    patch.object(boot, "menu_state", return_value=(boot.mesh.defaults.START_MENU, None)), \
                    patch.object(boot.mesh.update_menu, "install") as menu, \
                    patch.object(boot, "ready") as ready, patch.object(boot, "restore") as rollback:
                if step == "first":
                    swap.side_effect = ValueError
                if step == "second":
                    swap.side_effect = [None, ValueError()]
                if step == "menu":
                    menu.side_effect = ValueError
                if step == "ready":
                    ready.side_effect = ValueError
                if step != "complete":
                    self.assertRaises(ValueError, boot.update, {}, services, "menu", lambda: None)
                    rollback.assert_called_once_with()
                else:
                    boot.update({}, services, "menu", lambda: None)
                    rollback.assert_not_called()
                    self.assertEqual(swap.call_count, 2)
                    menu.assert_called_once_with("menu", restart=False)
                    ready.assert_called_once_with()

    def test_failed_live_state_guard_never_installs(self):
        with patch.object(boot.station, "install") as install, patch.object(boot, "installed") as service:
            self.assertRaises(ValueError, boot.update, {}, {}, None, lambda: int("stale"))
            install.assert_not_called()
            service.assert_not_called()
