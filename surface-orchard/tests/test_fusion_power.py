import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_power as power
import trial_fusion as trial


def card(name="en4", entry=102):
    return dict(IOObjectClass="MarvellW8897Controller", CFBundleIdentifier="brainworks.driver.MarvellW8897",
                IORegistryEntryID=101, IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True,
                OrchardNativePort=True, IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1",
                OrchardStationRoleResult=1, IORegistryEntryChildren=[
                    {"IOObjectClass": "OrchardPort", "BSD Name": name, "IORegistryEntryID": entry,
                     "OrchardStationReady": True},
                    dict(IOObjectClass="OrchardInfra", IOInterfaceName=name, IORegistryEntryID=103)])


class FusionPowerTests(unittest.TestCase):
    def setUp(self):
        self.row = dict(audit=True, roles=True, gpu="retired", camera="sealed", radio=power.RELEASED,
                        attached=True, station_video=True, controller=101, role_result=1)
        self.steps = ("measure-clock", "clock-status", "resume-color")

    def test_only_after_audit_publication(self):
        self.assertTrue(power.eligible(self.row, self.steps))
        self.assertTrue(power.eligible(dict(self.row, gpu="released", role_result=2), self.steps))
        for k in self.row:
            self.assertFalse(power.eligible(dict(self.row, **{k: None}), self.steps))
        for diff in (dict(audit=1), dict(role_result=True), dict(gpu="inspect-board"),
                     dict(camera="rgb-ready"), dict(controller=False), dict(roles=False)):
            self.assertFalse(power.eligible(dict(self.row, **diff), self.steps))
        for steps in (self.steps[:2], ("start",), ("identify", "station-only")):
            self.assertFalse(power.eligible(self.row, steps))
        self.assertIn("power-on", trial.ACTIONS)
        self.assertRaises(ValueError, trial.arguments, "power-on", board=True, receipt=True, paths=True,
                          drain=True, lease=True, pmu=True, audit=True)

    def test_never_guess_a_port(self):
        for name in ("en0", "en2", "en12"):
            self.assertEqual(power.target(self.row, [card(name)]), (name, (101, 102, 103)))
        for name in ("en1", "en01", "en-1", "enx", "awdl0", "en10000"):
            self.assertRaises(ValueError, power.target, self.row, [card(name)])
        for nodes in ([], [card(), card()], [card(entry=101)], [card(entry=103)], [card(entry=True)]):
            self.assertRaises(ValueError, power.target, self.row, nodes)
        for diff in (dict(IORegistryEntryID=99), dict(OrchardStationRoleResult=2),
                     dict(OrchardStationMapper=""), dict(IOPCIUseDeviceMapper=1),
                     dict(OrchardStationStopped=True), dict(OrchardNoticeError=0)):
            self.assertRaises(ValueError, power.target, self.row, [dict(card(), **diff)])

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    def test_spent_before_launch_even_on_timeout(self):
        before = self.row, self.steps
        for failure in (None, 77, "crash"):
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp)/"used"
                calls = []

                def invoke(args, **opts):
                    calls.append(args)
                    self.assertNotIn("sudo", " ".join(map(str, args)))
                    if len(calls) == 1:
                        self.assertFalse(path.exists())
                        self.assertEqual(args[0], "/usr/bin/xcrun")
                        return subprocess.CompletedProcess(args, 0)
                    self.assertTrue(path.is_dir())
                    self.assertEqual(args[1:], ["en4", "101", "102", "103"])
                    if failure == "crash":
                        raise subprocess.TimeoutExpired(args, 15)
                    return subprocess.CompletedProcess(args, failure or 0)

                with patch.object(power.subprocess, "run", side_effect=invoke):
                    def run():
                        return power.enable(before, path, lambda: before, lambda: [card()])
                    if failure:
                        self.assertRaises((ValueError, subprocess.TimeoutExpired), run)
                    else:
                        with patch("builtins.print"):
                            self.assertEqual(run(), 0)
                    self.assertRaises(ValueError, run)
                    self.assertEqual(len(calls), 2)

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    def test_changed_trial_before_or_after(self):
        before = self.row, self.steps
        for check in ("trial", "port"):
            for after in (False, True):
                with tempfile.TemporaryDirectory() as tmp, patch.object(power.subprocess, "run") as call:
                    path = Path(tmp)/"spent"
                    call.return_value.returncode = 0
                    i = int(after)
                    trial_rows = iter([before]*i + [None if check == "trial" else before])
                    ports = iter([[card()]]*(1+i) + [[card(entry=107)]])
                    self.assertRaises(ValueError, power.enable, before, path, lambda: next(trial_rows),
                                      lambda: next(ports))
                    self.assertEqual(path.is_dir(), after)
                    self.assertEqual(call.call_count, 1+i)


if __name__ == "__main__":
    unittest.main()
