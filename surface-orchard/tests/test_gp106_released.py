import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_gp106_vbios import BOARD_BYTES, ROOT, review_window
from gp106_released import RELEASED, Sample, cached


class ReleasedTests(unittest.TestCase):
    def test_exact_release_and_integer_types(self):
        node = dict(RELEASED, IORegistryEntryID=1, OrchardPmuStatus=1614151936, OrchardPmuTrace=939822340)
        self.assertEqual(cached([node]), (1, (1614151936, 939822340)))
        for data in ([], {}, [node, node], [None]):
            self.assertRaises(ValueError, cached, data)
        for field in node:
            self.assertRaises(ValueError, cached, [{k: v for k, v in node.items() if k != field}])
            for bad in (False, True, -1, 0, 1 << 64, 1.0, None, ""):
                if type(node[field]) is type(bad) and node[field] == bad:
                    continue
                self.assertRaises(ValueError, cached, [node | {field: bad}])
        for key in ("OrchardPmuStatus", "OrchardPmuTrace"):
            self.assertRaises(ValueError, cached, [node | {key: 1 << 32}])

    def test_cannot_mix_release_tags(self):
        node = dict(RELEASED, IORegistryEntryID=1, OrchardPmuStatus=1614151936, OrchardPmuTrace=0x50048d04)
        latest = dict(node, OrchardLayoutPolicy="state-v14", OrchardBoardBudget="one-lines-v1")
        self.assertEqual(cached([latest], lines=True), (1, (1614151936, 0x50048d04)))
        self.assertRaises(ValueError, cached, [node], lines=True)
        self.assertRaises(ValueError, cached, [latest])
        for key in ("OrchardLayoutPolicy", "OrchardBoardBudget"):
            for mode in (False, True):
                self.assertRaises(ValueError, cached, [node | {key: latest[key]}], lines=mode)

    def test_only_print_a_stable_sample(self):
        initial = Sample("boot", 1, (5, 6), False)
        with (tempfile.TemporaryDirectory() as tmp, patch("check_gp106_vbios.window_reader", return_value="reader"),
              patch("check_gp106_vbios.subprocess.run") as run, patch("sys.stdout", new_callable=io.StringIO) as out):
            path = Path(tmp)/"window"
            data = bytes(BOARD_BYTES)
            path.write_bytes(data)
            path.chmod(0o600)
            run.return_value = subprocess.CompletedProcess([], 0, stdout=b"capacity\n")
            for changed in (initial._replace(boot="new"), initial._replace(entry=2),
                            initial._replace(words=(6, 5)), initial._replace(lines=True)):
                self.assertRaisesRegex(ValueError, "changed during", review_window, path,
                                       sample=Mock(side_effect=[initial, changed]))
                self.assertEqual(out.getvalue(), "")
            self.assertEqual(review_window(path, sample=lambda: initial), 77)
            run.assert_called_with(["reader", "--cached-power"], input=data+b"\5\0\0\0\6\0\0\0",
                                   stdout=subprocess.PIPE, timeout=20)
            self.assertEqual(out.getvalue(), "capacity\n")

    def test_both_memory_fields(self):
        for flags in ([], ["-DORCHARD_PMU_LINES"]):
            self.memory_fields(flags)

    def memory_fields(self, flags):
        with tempfile.TemporaryDirectory() as tmp:
            trial = Path(tmp)/"compare"
            subprocess.run(["/usr/bin/clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", *flags,
                            "-DORCHARD_EFI_CHAIN", "-DORCHARD_EFI_CACHE", "-DORCHARD_EFI_PACKING",
                            "-DORCHARD_HOST_PREOS", ROOT/"tests/gp106_cached.cpp", "-o", trial],
                           check=True, timeout=60)
            subprocess.run([trial], check=True, timeout=10)
