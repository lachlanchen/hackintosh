import contextlib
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
