import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from verify_marvell_build import stack_frames


class StationStackTests(unittest.TestCase):
    def test_exact_files_and_frame_limits(self):
        with TemporaryDirectory() as work:
            report = Path(work)/"unit.su"
            record = "dir:a.cpp:123:symbol\t2048\tstatic\n"
            report.write_text(record)
            self.assertEqual(stack_frames([report], {"unit"}), [("symbol", 2048)])
            for files in ([], [report, report], [Path(work)/"other.su"]):
                with self.assertRaises(RuntimeError):
                    stack_frames(files, {"unit"})
            alias = Path(work)/"alias.su"
            alias.symlink_to(report)
            with self.assertRaises(RuntimeError):
                stack_frames([alias], {"alias"})
            for value in ("", "\n", record+"not a function", record.replace("symbol", ""),
                          record.replace("static", "dynamic"), record.replace("2048", "2049"),
                          record.replace("2048", "-1"), record.replace("2048", "?")):
                report.write_text(value)
                with self.subTest(value=value), self.assertRaises(RuntimeError):
                    stack_frames([report], {"unit"})
