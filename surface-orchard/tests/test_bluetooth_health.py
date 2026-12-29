"""Read-only service integrity and bounded profiler tests; no hardware calls."""
import contextlib
import io
import json
from pathlib import Path
import signal
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from uuid import UUID

import bluetooth_health as health


class ServiceHealth(unittest.TestCase):
    def test_system_pagein_stops_this_boot_even_with_signed_bluetooth(self):
        boot, older = UUID(int=1), UUID(int=2)
        record = dict(procPath="/private/example", incident=str(UUID(int=3)), bootSessionUUID=str(boot),
                      exception=dict(signal="SIGBUS"), ktriageinfo="APFS - Pagein of compressed inode failed")
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for i, change in enumerate(({}, {}, dict(exception=dict(signal="SIGSEGV")),
                                        dict(incident=str(UUID(int=4)), procPath=health.SERVICE),
                                        dict(incident=str(UUID(int=5)), ktriageinfo="VM - unrelated"),
                                        dict(incident=str(UUID(int=6)), bootSessionUUID=str(older)),
                                        dict(incident=str(UUID(int=7)), ktriageinfo=None))):
                (folder / f"other-{i}.ips").write_text("{}\n" + json.dumps(record | change))
            (folder / "loop.ips").symlink_to("loop.ips")
            health.os.mkfifo(folder / "pipe.ips")
            self.assertEqual(health.other_pageins(boot, folder), 1)
            self.assertEqual(health.other_pageins(older, folder), 1)
            self.assertEqual(health.other_pageins(UUID(int=9), folder), 0)
            self.assertEqual(health.crash_count(boot, folder), (0, 0, 0))
        with (patch.object(health, "signature", return_value="valid"),
              patch.object(health, "crash_count", return_value=(0, 0, 0)),
              patch.object(health, "other_pageins", return_value=1),
              patch.object(subprocess, "check_output", return_value=str(boot)),
              contextlib.redirect_stdout(io.StringIO()) as out):
            self.assertFalse(health.check(boot))
            self.assertFalse(health.profiler_ready())
            self.assertIn("Other recent APFS bus errors on this boot: 1", out.getvalue())
            self.assertNotIn("/private/example", out.getvalue())

    def test_incidents_are_unique_current_boot_and_exact_service(self):
        boot = UUID(int=1)
        sample = dict(procPath=health.SERVICE, incident=str(UUID(int=2)), bootSessionUUID=str(boot),
                      exception=dict(signal="SIGBUS"),
                      ktriageinfo="APFS - Pagein of compressed inode failed\nAPFS - compressed data hash mismatch")
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            for i, change in enumerate(({}, {}, dict(exception=None), dict(procPath="/other"),
                                        dict(bootSessionUUID=str(UUID(int=9))), dict(incident="invalid"),
                                        dict(incident=str(UUID(int=3)), ktriageinfo="VM - page error"),
                                        dict(incident=str(UUID(int=4)), exception=dict(signal="SIGTERM")))):
                (folder / f"bluetoothd-{i}.ips").write_text("{}\n" + json.dumps(sample | change))
            for i, bad in enumerate((b"", b"{}\n[]", b"{}\n{", b"{}\n\xff")):
                (folder / f"bluetoothd-malformed-{i}.ips").write_bytes(bad)
            self.assertEqual(health.crash_count(boot, folder), (2, 1, 1))
            self.assertEqual(health.crash_count(UUID(int=8), folder), (0, 0, 0))

    def test_no_raw_crash_or_signature_data_in_output(self):
        with (patch.object(health, "crash_count", return_value=(0, 0, 0)) as count,
              patch.object(subprocess, "run") as run, contextlib.redirect_stdout(io.StringIO()) as out):
            for rc, msg, expected in ((0, b"", True), (1, b"invalid signature: private", False),
                                      (2, b"other private", False)):
                run.return_value = subprocess.CompletedProcess([], rc, stderr=msg)
                self.assertIs(health.check(str(UUID(int=1))), expected)
                self.assertIn("--all-architectures",run.call_args.args[0])
                self.assertIn("-R=anchor apple",run.call_args.args[0])
            run.return_value = subprocess.CompletedProcess([], 0, stderr=b"")
            for counts in ((1, 1, 0), (1, 0, 1), (1, 0, 0)):
                count.return_value = counts
                self.assertFalse(health.check(str(UUID(int=1))))
            run.side_effect = subprocess.TimeoutExpired("private", 2)
            self.assertFalse(health.check(str(UUID(int=1))))
            self.assertNotIn("private", out.getvalue())

    def test_profiler_never_contacts_damaged_service(self):
        with (patch.object(health, "signature") as signature, patch.object(health, "crash_count") as crashes,
              patch.object(subprocess, "check_output", return_value=str(UUID(int=2))) as query,
              patch.object(subprocess, "Popen") as start):
            for value in ("invalid", "unverified", "unavailable"):
                signature.return_value = value
                self.assertRaisesRegex(ValueError, "verification failed", health.system_profile,
                                       "SPBluetoothDataType", timeout=2)
            query.assert_not_called()
            signature.return_value = "valid"
            for counts in ((1, 0, 0), (1, 1, 1)):
                crashes.return_value = counts
                self.assertRaisesRegex(ValueError, "verification failed", health.system_profile,
                                       "SPBluetoothDataType", timeout=2)
            crashes.return_value = (0, 0, 0)
            self.assertTrue(health.profiler_ready())
            for invalid in ("", "invalid", str(UUID(int=0))):
                query.return_value = invalid
                self.assertFalse(health.profiler_ready())
            start.assert_not_called()

    def test_profiler_requires_live_service_and_same_process_afterwards(self):
        live = b"system/com.apple.bluetoothd = {\n\tstate = running\n\truns = 1\n\tpid = 42\n}"
        with (patch.object(health, "profiler_ready", return_value=True),
              patch.object(subprocess, "check_output") as service, patch.object(subprocess, "Popen") as start,
              patch.object(health.os, "killpg") as stop):
            service.return_value = live.replace(b"running", b"spawn scheduled")
            self.assertRaises(ValueError, health.system_profile, "SPBluetoothDataType", timeout=2)
            start.assert_not_called()
            reader = start.return_value.__enter__.return_value
            reader.returncode = 0
            reader.communicate.return_value = (b"ok", None)
            service.return_value = live
            self.assertEqual(health.system_profile("SPBluetoothDataType", timeout=2), b"ok")
            self.assertTrue(start.call_args.kwargs["start_new_session"])
            service.side_effect = [live, live.replace(b"42", b"43")]
            self.assertRaises(ValueError, health.system_profile, "SPBluetoothDataType", timeout=2)
            stop.assert_not_called()
            service.side_effect = None
            reader.pid = 321
            reader.communicate.side_effect = subprocess.TimeoutExpired("profiler", 2)
            self.assertRaises(subprocess.TimeoutExpired, health.system_profile, "SPBluetoothDataType", timeout=2)
            stop.assert_called_once_with(321,signal.SIGKILL)
            reader.wait.assert_called_once()
