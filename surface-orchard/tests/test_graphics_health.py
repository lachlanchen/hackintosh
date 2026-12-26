"""Regression samples for the KBL display watchdog without a display or log store."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from uuid import UUID

import graphics_health as health
import orchard_setup
import trial_fusion


def row(tick, message="IG:: get_gstate", image=health.PANEL):
    sender = next(key for key, name in health.IMAGES.items() if name == image)
    return dict(eventType="logEvent", processImagePath="/kernel", processID=0, senderImagePath=sender,
                machTimestamp=tick*health.NS, eventMessage=message)


def sample(rows):
    return ("Filtering the log data using ...\n" + "\n".join(json.dumps(r) for r in rows) +
            "\n" + json.dumps(dict(finished=1, count=len(rows))) + "\n").encode()


class Graphics(unittest.TestCase):
    def setUp(self):
        self.rows = [row(t) for t in range(1, 13)]
        self.end = 12*health.NS

    def test_recovery_errors_not_generic_fault_level(self):
        rows = self.rows.copy()
        rows[3] = row(4, "IOAccelDisplayPipe::display_change_handler completed", health.ACCEL)
        rows[3]["messageType"] = "Fault"
        health.validate(sample(rows), 0, self.end)
        for text in ("Signaling hardware error on channel 22..", "GPURestartSkipped stampIdx=22 type=2",
                     "GPURestartSignaled stampIdx=4 type=2", "no channel associated with stamp_idx 31",
                     "a graphics error occurred, fRestartType = <2>", "GPU Hang", "GPU Reset"):
            rows[3] = row(4, text, health.ACCEL)
            self.assertRaisesRegex(ValueError, "recovery error", health.validate, sample(rows), 0, self.end)

    def test_stale_or_incomplete_is_never_clear(self):
        rows = self.rows
        data = sample(rows)
        for bad in (b"", data[:-12], data.replace(b'"count": 12', b'"count": 13'),
                    sample(rows[3:]), sample(rows[:6]+rows[9:]), sample(rows[:-3]),
                    sample([row(n, "change", health.ACCEL) for n in range(12)])):
            self.assertRaises(ValueError, health.validate, bad, 0, self.end)
        for update in (dict(eventType="lossEvent"), dict(processID=2), dict(processID=False),
                       dict(machTimestamp=-1), dict(machTimestamp=self.end+1), dict(eventMessage=None),
                       dict(senderImagePath="/tmp/AppleIntelKBLGraphicsFramebuffer"),
                       dict(processImagePath="/other")):
            self.assertRaises(ValueError, health.validate, sample([rows[0] | update]+rows[1:]), 0, self.end)
        self.assertRaises(ValueError, health.validate, data, 0, health.NS)

    def test_cli_cannot_turn_missing_logs_into_success(self):
        with (redirect_stdout(StringIO()) as out, patch.object(health.time, "monotonic_ns") as clock,
              patch.object(health.subprocess, "run") as runner):
            clock.side_effect = [0, self.end, 0, 0, self.end]
            runner.return_value.stdout = sample(self.rows)
            self.assertEqual(orchard_setup.main(["graphics"]), 0)
            command = runner.call_args.args[0]
            self.assertEqual(command[:2], ["/usr/bin/log", "stream"])
            self.assertIn(health.PREDICATE, command)
            self.assertLessEqual(runner.call_args.kwargs["timeout"], 15)
            runner.side_effect = subprocess.TimeoutExpired(command, 15)
            self.assertEqual(health.report(), 77)
            runner.side_effect = None
            runner.return_value.stdout = b"private-invalid-line\n"
            self.assertEqual(health.report(), 77)
            self.assertNotIn("private-invalid-line", out.getvalue())

    def test_compute_launcher_checks_only_qualified_host(self):
        with (patch.object(health.subprocess, "check_output") as read,
              patch.object(health, "report", return_value=77) as scan):
            read.side_effect = [b"24G720\n", b"Apple CPU", b"other", b"24G720", b"Intel i7-8650U "]
            self.assertEqual(health.before_compute(), 0)
            self.assertEqual(health.before_compute(), 0)
            scan.assert_not_called()
            self.assertEqual(health.before_compute(), 77)
            scan.assert_called_once()

    def test_only_positive_evidence_in_a_trial_sets_per_boot_stop(self):
        session = str(UUID(int=1))
        with (tempfile.TemporaryDirectory() as tmp, patch.object(trial_fusion, "ROOT", Path(tmp).resolve()),
              patch("check_stall.observe", return_value=0) as thermal,
              patch.object(health, "check") as observe, patch("bluetooth_health.check",return_value=False) as integrity,
              redirect_stdout(StringIO())):
            records = trial_fusion.ROOT / "private"
            records.mkdir()
            self.assertRaisesRegex(ValueError, "integrity", health.trial_check, session)
            observe.assert_not_called()
            thermal.assert_not_called()
            integrity.return_value = True
            health.trial_check(session)
            thermal.assert_called_once_with(2)
            for status in (1, 2):
                thermal.return_value = status
                self.assertRaisesRegex(ValueError, "Thermal", health.trial_check, session)
            thermal.reset_mock()
            observe.side_effect = ValueError(health.UNAVAILABLE)
            self.assertRaises(ValueError, health.trial_check, session)
            observe.side_effect = health.RecoveryFault(health.UNSTABLE)
            self.assertEqual(health.report(), 77)
            self.assertFalse(list(records.iterdir()))
            self.assertRaises(health.RecoveryFault, health.trial_check, session)
            thermal.assert_not_called()
            self.assertTrue(trial_fusion.stopped({"boot_session": session}))
            self.assertFalse(trial_fusion.stopped({"boot_session": str(UUID(int=2))}))
