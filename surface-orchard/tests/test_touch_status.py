from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import touch_status as touch


DEVICE = {"IOObjectClass":"SurfaceTouchScreenDevice", "Built-In":True, "Transport":"MEI",
          "VendorID":0x045e, "ProductID":0x20}
APP = {"IOObjectClass":touch.CLIENT, "IOUserClientCreator":"pid 42, OrchardTouch"}
OLD = {"IOObjectClass":touch.CLIENT, "IOUserClientCreator":"pid 12, IPTSDaemon"}


def tree(*nodes):
    return [{"IOObjectClass":touch.DRIVER, "IOUserClientClass":touch.CLIENT,
             "CFBundleIdentifier":"com.xavier.BigSurfaceHIDDriver", "IORegistryEntryChildren":list(nodes)}]


class TouchTests(unittest.TestCase):
    def test_only_one_client_bound_to_actual_login_process(self):
        self.assertIsNone(touch.panel_error(tree(DEVICE, APP), 42))
        for state in (None, [], [{}], tree(APP), tree(DEVICE), tree(DEVICE, DEVICE, APP),
                      tree(DEVICE, APP, OLD), tree(DEVICE, OLD), tree(DEVICE, APP, APP),
                      tree(DEVICE, APP, None), tree(DEVICE, APP)*2,
                      tree(DEVICE | {"Transport":"USB"}, APP),
                      tree(DEVICE | {"Built-In":1}, APP), tree(DEVICE | {"ProductID":33}, APP),
                      tree(DEVICE, APP | {"IOUserClientCreator":"pid 42, OrchardTouchTest"})):
            self.assertTrue(touch.panel_error(state, 42))
        for number in (None, True, 0, 41, "42"):
            self.assertTrue(touch.panel_error(tree(DEVICE, APP), number))

    def test_launch_policy_is_not_a_live_client_count(self):
        header = "disabled services = {\n"
        entry = f'\t"{touch.LEGACY}" => '
        self.assertEqual(touch.legacy_policy(header, False), "absent")
        self.assertEqual(touch.legacy_policy(header, True), "enabled")
        self.assertEqual(touch.legacy_policy(header+entry+"disabled", True), "disabled")
        self.assertEqual(touch.legacy_policy(header+entry+"enabled", True), "enabled")
        for bad in ("", header+entry+"disabled?", header+(entry+"disabled\n")*2):
            self.assertEqual(touch.legacy_policy(bad, True), "unknown")
        with patch.object(touch, "login_job", return_value=True) as job, patch.object(touch, "policy") as policy:
            for state in ("absent", "unknown", "disabled", "enabled"):
                policy.return_value = state
                self.assertEqual(touch.installed(), state in ("absent", "disabled"))
            job.return_value = False
            policy.return_value = "disabled"
            self.assertFalse(touch.installed())

    def test_launch_pid_ignores_nested_entries(self):
        with patch.object(touch, "launchctl") as read:
            read.return_value = "job {\n\tstate = running\n\t\tpid = 9000\n\tpid = 42\n}"
            self.assertEqual(touch.owner(), 42)
            read.return_value += "\n\tpid = 42"
            self.assertIsNone(touch.owner())

    def test_failures_do_not_expose_clients_or_prevent_other_audits(self):
        with (patch.object(touch, "policy",return_value="disabled"),
              patch.object(touch, "login_job",return_value=True),
              patch.object(touch, "owner",return_value=42) as pid,
              patch.object(touch, "registry",return_value=tree(DEVICE,APP)) as registry,
              redirect_stdout(StringIO()) as out):
            self.assertEqual(touch.check(), 0)
            registry.assert_called_once_with("-c", touch.DRIVER, 2)
            registry.return_value = tree(DEVICE, APP, OLD)
            self.assertEqual(touch.check(), 77)
            self.assertIn("multiple clients", out.getvalue())
            registry.return_value = tree(DEVICE, APP)
            pid.side_effect = [42, 43]
            self.assertEqual(touch.check(), 77)
            self.assertIn("login agent changed", out.getvalue())
            pid.side_effect = OSError("private details")
            self.assertEqual(touch.check(), 77)
            self.assertNotIn("private details", out.getvalue())
            self.assertNotIn("pid ", out.getvalue())
