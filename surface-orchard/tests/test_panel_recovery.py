"""Never change the display in the test process."""
from contextlib import redirect_stderr, redirect_stdout
import io
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_setup as setup


class PanelRecovery(unittest.TestCase):
    def invoke(self, args, results, expected):
        with patch.object(setup.os, "geteuid", return_value=501), \
             patch.object(setup.graphics_health, "report", return_value=0) as graphics, \
             patch.object(setup.subprocess, "run") as run, redirect_stdout(io.StringIO()):
            run.side_effect = [subprocess.CompletedProcess([], rc) for rc in results]
            self.assertEqual(setup.main(["panel", *args]), expected)
            self.assertEqual(graphics.call_count, int("--restore" in args))
            self.assertEqual(run.call_count, len(results))
            build = run.call_args_list[0].args[0]
            self.assertEqual(build[:2], ["/usr/bin/xcrun", "clang"])
            self.assertEqual(build[-1].name, "panel-mode")
            self.assertIn(Path(setup.__file__).resolve().with_name("panel_mode.c"), build)
            self.assertEqual(run.call_args_list[1].args[0], [build[-1]])
            if len(results) == 3:
                self.assertEqual(run.call_args_list[2].args[0],
                                 ["/usr/bin/caffeinate", "-di", build[-1], "--cycle"])
                self.assertNotIn("timeout", run.call_args_list[2].kwargs)
            self.assertFalse(build[-1].parent.exists())

    def test_read_only_default_and_failed_preflight(self):
        self.invoke([], [0, 0], 0)
        self.invoke([], [0, 1], 77)
        self.invoke(["--restore"], [0, 1], 77)

    def test_cycle_runs_at_most_once(self):
        self.invoke(["--restore"], [0, 0, 0], 0)
        self.invoke(["--restore"], [0, 0, 1], 1)

    def test_graphics_warning_stops_before_query_or_mode_change(self):
        with (patch.object(setup.os, "geteuid", return_value=501),
              patch.object(setup.graphics_health, "report", return_value=77),
              patch.object(setup.subprocess, "run") as run, redirect_stdout(io.StringIO())):
            self.assertEqual(setup.main(["panel", "--restore"]), 77)
            run.assert_not_called()

    def test_requires_explicit_request_and_non_root_user(self):
        with patch.object(setup.subprocess, "run") as run, redirect_stderr(io.StringIO()):
            with self.assertRaises(SystemExit):
                setup.main(["panel", "--rest"])
            with patch.object(setup.os, "geteuid", return_value=0), self.assertRaises(ValueError):
                setup.main(["panel", "--restore"])
            run.assert_not_called()
