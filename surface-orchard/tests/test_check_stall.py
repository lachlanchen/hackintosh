import contextlib
import errno
import io
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_stall as stall

SAMPLE = """*** Sampled system activity (fixture) ***
Intel energy model derived package power (CPUs+GT+SA): 4.50W
System Average frequency as fraction of nominal: 19.05% (401.90 Mhz)
CPU LIMIT PROCHOT
CPU Average frequency as fraction of nominal: 19.05% (401.90 Mhz)
CPU die temperature: 64.00 C (power)
"""


class StallTests(unittest.TestCase):
    def test_pressure_is_read_only_and_does_not_confuse_system_and_process_caps(self):
        import orchard_setup
        with patch.object(stall.subprocess, "run") as run, contextlib.redirect_stdout(io.StringIO()) as text:
            for used, maximum, expected in [(10233,10240,2), (7607,30720,0), (14000,30720,0),
                                             (10241,10240,2), (9000,10000,2), (8999,10000,0),
                                             (745,1000,2), (744,1000,0)]:
                values = f"{used}\n{maximum}\n10240\n".encode()
                run.return_value = subprocess.CompletedProcess([], 0, values)
                self.assertEqual(orchard_setup.main(["pressure"]), expected)
                run.assert_called_with(["/usr/sbin/sysctl", "-n", "kern.num_files", "kern.maxfiles",
                                        "kern.maxfilesperproc"], capture_output=True, timeout=5)
        self.assertIn("7 slots available", text.getvalue())
        self.assertIn("0 slots available", text.getvalue())

    def test_unavailable_or_corrupt_counters_are_never_a_pass(self):
        with patch.object(stall.subprocess, "run") as run, contextlib.redirect_stdout(io.StringIO()) as text:
            for code, raw in [(1,b"1\n2\n3"), (0,b"1\n2"), (0,b"1\n0\n3"),
                              (0,b"-1\n2\n3"), (0,b"1\n2\n3\nprivate"), (0,b"1\n2\n4294967296")]:
                run.return_value = subprocess.CompletedProcess([], code, raw)
                with self.assertRaises(ValueError):
                    stall.file_pressure()
            run.side_effect = OSError(errno.ENFILE, "private")
            self.assertEqual(stall.file_pressure(), 2)
            run.side_effect = OSError(errno.EMFILE, "private")
            with self.assertRaises(OSError):
                stall.file_pressure()
        self.assertNotIn("private", text.getvalue())

    def test_distinguish_missing_sensor_from_zero_and_keep_samples_separate(self):
        second = SAMPLE.split("CPU LIMIT")[0].replace("401.90", "2530.10")
        self.assertEqual(stall.summarize(SAMPLE + second),
                         [(401.9, 64.0, 4.5, {"PROCHOT"}), (2530.1, None, 4.5, set())])
        self.assertEqual(stall.summarize(SAMPLE.replace("System Average", "CPU Average")), [])

    def test_no_raw_fields_or_unbounded_command(self):
        response = (SAMPLE + "CPU LIMIT THERMAL\nCPU LIMIT PRIVATE\nprivate document name\n").encode()
        with patch.object(stall.subprocess, "run", return_value=subprocess.CompletedProcess([], 0, response)) as run:
            for n in (0, True, -1, 16):
                with self.assertRaises(ValueError):
                    stall.observe(n)
            run.assert_not_called()
            with contextlib.redirect_stdout(io.StringIO()) as text:
                self.assertEqual(stall.observe(1), 2)
            self.assertIn("PROCHOT, THERMAL", text.getvalue())
            self.assertNotIn("private", text.getvalue().lower())
            self.assertEqual(run.call_args.args[0][:3], ["/usr/bin/sudo", "-n", "/usr/bin/powermetrics"])
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                stall.observe(2)
