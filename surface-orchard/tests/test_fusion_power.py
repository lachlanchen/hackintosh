import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_power as power
import orchard_setup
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

    def test_proof_video_not_tied_to_first_join(self):
        row = dict(self.row, proof=True)

        def sample(joins=1, change=None):
            values = [2, 11, 1, 1, 1, 0, joins, joins, joins, 15, 0]
            if change:
                index, value = change
                values[index] = value
            return dict(card(), IOLinkStatus=3, OrchardJoinTotals=struct.pack("<11I", *values))

        first = power.video_link(row, [sample()])
        again = power.video_link(row, [sample(2)])
        self.assertNotEqual(first, again)
        self.assertEqual(first[:2], again[:2])
        self.assertRaises(ValueError, power.video_link, self.row, [sample()])
        for diff in ((0, 1), (2, 0), (4, 0), (5, 1), (6, 0), (7, 0), (8, 0), (9, 14), (10, 1)):
            self.assertRaises(ValueError, power.video_link, row, [sample(change=diff)])
        for item in (sample(0), sample(0xffffffff), dict(sample(), IOLinkStatus=1),
                     dict(sample(), OrchardStationStopped=False), dict(sample(), OrchardJoinTotals=b""),
                     dict(sample(), OrchardStationRoleResult=2), dict(sample(), IORegistryEntryID=999)):
            self.assertRaises(ValueError, power.video_link, row, [item])

    def test_handoff_rejects_rejoin_during_check_and_keeps_legacy_clock_rule(self):
        before = dict(self.row, proof=True), self.steps
        joined = dict(card(), IOLinkStatus=3,
                      OrchardJoinTotals=struct.pack("<11I", 2, 11, 1, 1, 1, 0, 2, 2, 2, 15, 0))
        changed = dict(joined, OrchardJoinTotals=struct.pack("<11I", 2, 11, 1, 1, 1, 0, 3, 3, 3, 15, 0))
        with (patch.object(trial, "registry", return_value=[joined]) as registry,
              patch.object(trial, "observe", return_value=before) as observe,
              patch.object(trial, "login_snapshot", return_value={}),
              patch.object(trial, "clock_path", return_value="pinned-clock"),
              patch.object(trial.subprocess, "run") as run):
            trial.verify_video_link({}, before)
            registry.side_effect = [[joined], [changed]]
            self.assertRaises(ValueError, trial.verify_video_link, {}, before)
            run.assert_not_called()
            observe.return_value = self.row, self.steps
            trial.verify_video_link({}, observe.return_value)
            run.assert_called_once_with(["pinned-clock"], check=True, timeout=10)

    def test_handoff_only_admits_two_explicit_choices(self):
        with patch.object(trial, "attended", return_value=0) as invoke, \
                patch.object(sys.stdin, "isatty", return_value=True), \
                patch.object(os, "getuid", return_value=501), patch.object(os, "geteuid", return_value=501):
            for device, action in (("wifi", "power-on"), ("cameras", "resume-color")):
                self.assertEqual(orchard_setup.main(["handoff", device]), 0)
                invoke.assert_called_once_with(action, proof_only=True)
                invoke.reset_mock()
            self.assertRaises(ValueError, trial.handoff, "start")
            with patch.object(sys.stdin, "isatty", return_value=False):
                self.assertRaises(ValueError, trial.handoff, "wifi")
            with patch.object(os, "geteuid", return_value=0):
                self.assertRaises(ValueError, trial.handoff, "cameras")
            invoke.assert_not_called()

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    def test_proof_waits_before_claim_and_rechecks_identity(self):
        before = dict(self.row, proof=True), self.steps
        for outcome in ("ready", "missing", "moved", "veto"):
            with tempfile.TemporaryDirectory() as tmp:
                marker = Path(tmp)/"used"
                calls = []

                def invoke(args, **opts):
                    calls.append(args)
                    if len(calls) == 2:
                        self.assertEqual(args[1:], ["--ready", "en4", "101", "102", "103"])
                        self.assertFalse(marker.exists())
                        return subprocess.CompletedProcess(args, 77 if outcome == "missing" else 0)
                    if len(calls) == 3:
                        self.assertTrue(marker.is_dir())
                        self.assertEqual(args[1:], ["en4", "101", "102", "103"])
                    return subprocess.CompletedProcess(args, 0)

                def refresh():
                    return None if outcome == "veto" and len(calls) == 2 else before

                def controller():
                    return [card(entry=104 if outcome == "moved" and len(calls) == 2 else 102)]

                with patch.object(power.subprocess, "run", side_effect=invoke):
                    if outcome == "ready":
                        self.assertEqual(power.enable(before, marker, refresh, controller), 0)
                        self.assertRaises(ValueError, power.enable, before, marker, refresh, controller)
                    else:
                        self.assertRaises(ValueError, power.enable, before, marker, refresh, controller)
                self.assertEqual(marker.exists(), outcome == "ready")
                self.assertEqual(len(calls), 3 if outcome == "ready" else 2)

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
