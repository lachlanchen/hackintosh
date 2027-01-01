"""Regression samples for the KBL display watchdog without a display or log store."""
from contextlib import redirect_stdout
from io import StringIO
import json
from pathlib import Path
import subprocess
import tempfile
from threading import Event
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

    def test_exact_fault_survives_a_lost_or_short_stream(self):
        fault = json.dumps(row(1, "GPU Hang", health.ACCEL)).encode()
        for evidence in (fault, b"broken\n" + fault,
                         fault + b"\n{\"count\":1", fault + b"\n{}\n"):
            self.assertRaises(health.RecoveryFault, health.validate, evidence, 0, 2*health.NS)
        self.assertRaisesRegex(ValueError, "Incomplete", health.validate, fault, 2*health.NS, 3*health.NS)
        for error in (subprocess.TimeoutExpired([], 15, output=fault),
                      subprocess.CalledProcessError(1, [], output=fault)):
            with (patch.object(health.time, "monotonic_ns", side_effect=[0, 2*health.NS]),
                  patch.object(health.subprocess, "run", side_effect=error),
                  redirect_stdout(StringIO())):
                self.assertRaises(health.RecoveryFault, health.check)

    def test_live_trace_requires_a_current_framebuffer_and_cannot_clear_fault(self):
        marker = unittest.mock.Mock()
        with patch.object(health.time, "monotonic_ns", return_value=0):
            watch = health.LiveWatch(20, marker)
        watch.ingest(json.dumps(row(1)).encode(), health.NS)
        with patch.object(health.time, "monotonic_ns", return_value=health.NS):
            watch.permit()
            watch.permit(fresh=True)
        watch.ingest(json.dumps(row(4)).encode(), 4*health.NS)
        self.assertRaisesRegex(ValueError, "Incomplete", watch.permit)
        marker.assert_not_called()
        fault = json.dumps(row(4, "GPU Reset", health.ACCEL)).encode()
        watch.ingest(fault, 4*health.NS)
        watch.ingest(fault, 4*health.NS)
        watch.ingest(json.dumps(row(5)).encode(), 5*health.NS)
        self.assertRaises(health.RecoveryFault, watch.permit)
        marker.assert_called_once_with()

    def test_interrupted_live_stream_latches_only_its_trial_boot(self):
        session = str(UUID(int=1))
        stop_reading = Event()
        recorded = Event()

        def worker(watch):
            def send(message):
                tick = health.time.monotonic_ns()
                data = row(0, message) | {"machTimestamp": tick}
                watch.ingest(json.dumps(data).encode(), tick)

            send("IG:: get_gstate")
            if stop_reading.wait(2):
                watch.ingest(b"truncated prior event", health.time.monotonic_ns())
                send("GPURestartSignaled stampIdx=22")
                recorded.set()

        with (tempfile.TemporaryDirectory() as tmp, patch.object(trial_fusion, "ROOT", Path(tmp).resolve()),
              patch.object(health.LiveWatch, "run", worker)):
            (trial_fusion.ROOT/"private").mkdir()
            with self.assertRaises(health.RecoveryFault):
                with health.live_watch(4, session=session):
                    stop_reading.set()
                    self.assertTrue(recorded.wait(2))
            self.assertTrue(trial_fusion.stopped({"boot_session": session}))
            self.assertFalse(trial_fusion.stopped({"boot_session": str(UUID(int=2))}))

    def test_gtx_settle_requires_continuous_post_release_events(self):
        for mode in ("steady", "stale", "recovery", "gap"):
            marker = unittest.mock.Mock()
            with (self.subTest(mode=mode), redirect_stdout(StringIO()),
                  patch.object(health.time, "monotonic_ns", return_value=0) as clock):
                watch = health.LiveWatch(85, marker)
                watch.ingest(json.dumps(row(0)).encode(), 0)

                def advance(timeout):
                    self.assertGreater(timeout, 0)
                    clock.return_value += health.NS
                    tick = clock.return_value // health.NS
                    if mode == "stale" and tick >= 28:
                        return
                    if mode == "gap" and tick == 28:
                        clock.return_value += 2*health.NS
                        tick += 2
                    item = row(tick, "GPU Reset", health.ACCEL) if mode == "recovery" and tick == 29 else row(tick)
                    watch.ingest(json.dumps(item).encode(), clock.return_value)

                with patch.object(watch.changed, "wait", side_effect=advance):
                    if mode == "steady":
                        watch.settle_gtx()
                        self.assertEqual(watch.last, 30*health.NS)
                    elif mode == "recovery":
                        self.assertRaises(health.RecoveryFault, watch.settle_gtx)
                        marker.assert_called_once_with()
                        continue
                    else:
                        self.assertRaisesRegex(ValueError, "Incomplete", watch.settle_gtx)
                    marker.assert_not_called()

    def test_cli_cannot_turn_missing_logs_into_success(self):
        with (redirect_stdout(StringIO()) as out, patch.object(health.time, "monotonic_ns") as clock,
              patch.object(health.subprocess, "run") as runner):
            clock.side_effect = [0, self.end, 0, self.end, 0, self.end]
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
            observe.reset_mock()
            self.assertRaisesRegex(ValueError, "already stopped", health.trial_check, session)
            observe.assert_not_called()
