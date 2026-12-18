from hashlib import sha256
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_gp106_vbios import BOARD_BYTES, check, compare_saved, read_saved


class SavedRomTests(unittest.TestCase):
    def test_full_board_comparison(self):
        self.assertEqual(BOARD_BYTES, 576 * 1024)
        with tempfile.TemporaryDirectory() as tmp:
            board, ref = Path(tmp)/"local", Path(tmp)/"known"
            data = bytes(range(256)) * (BOARD_BYTES // 256)
            pin = sha256(data).hexdigest()
            board.write_bytes(data)
            ref.write_bytes(data)
            self.assertEqual(compare_saved(board, ref, pin.upper()), data)
            for wrong in (None, "", pin[:-1], pin+"\n", "x"*64, "0"*64):
                with self.assertRaises(ValueError):
                    compare_saved(board, ref, wrong)
            for alias in (board, ref):
                with self.assertRaisesRegex(ValueError, "Separate"):
                    compare_saved(alias, alias, pin)
            link = Path(tmp)/"ref"
            link.symlink_to(ref)
            with self.assertRaises(ValueError):
                compare_saved(board, link, pin)
            os.link(ref, Path(tmp)/"hard")
            with self.assertRaisesRegex(ValueError, "Separate"):
                compare_saved(board, ref, pin)

    def test_whole_image_not_an_audit_prefix(self):
        with tempfile.TemporaryDirectory() as tmp:
            board, ref = Path(tmp)/"local", Path(tmp)/"known"
            data = bytes(BOARD_BYTES)
            pin = sha256(data).hexdigest()
            ref.write_bytes(data)
            for n in (16384, 512*1024, BOARD_BYTES-1, BOARD_BYTES+1):
                board.write_bytes(bytes(n))
                with self.assertRaisesRegex(ValueError, "576 KiB"):
                    compare_saved(board, ref, pin)
            for off in (0, 16384+9, BOARD_BYTES-1):
                board.write_bytes(data[:off]+b"X"+data[off+1:])
                with self.assertRaisesRegex(ValueError, "differ"):
                    compare_saved(board, ref, pin)

    def test_reference_must_stay_in_place(self):
        with tempfile.TemporaryDirectory() as tmp:
            board, ref, other = (Path(tmp)/n for n in ("local", "known", "same"))
            data = bytes(BOARD_BYTES)
            for path in (board, ref, other):
                path.write_bytes(data)

            def replace_reference(path):
                if path == board:
                    other.replace(ref)
                return read_saved(path)

            with patch("check_gp106_vbios.read_saved", side_effect=replace_reference):
                with self.assertRaisesRegex(ValueError, "changed"):
                    compare_saved(board, ref, sha256(data).hexdigest())

    def test_incomplete_comparison_cannot_run_a_fixture(self):
        with patch("check_gp106_vbios.subprocess.run") as run:
            for image, ref, pin in ((None, Path("ref"), "0"*64), (Path("b"), None, ""),
                                    (None, None, ""), (Path("b"), Path("ref"), None)):
                with self.assertRaises(ValueError):
                    check(None, image, reference_rom=ref, reference_sha256=pin)
            for test in ({"port": True}, {"sequence": True}):
                with self.assertRaisesRegex(ValueError, "generated"):
                    check(None, Path("b"), reference_rom=Path("ref"), reference_sha256="0"*64, **test)
            run.assert_not_called()

    def test_replay_is_not_a_reference_or_power_test(self):
        with patch("check_gp106_vbios.subprocess.run") as run:
            for flags in ({"reference_rom":Path("ref")},{"reference_sha256":"0"*64},
                          {"port":True},{"sequence":True},{"nvgpu":Path("reference")}):
                with self.assertRaisesRegex(ValueError,"separate"):
                    check(None,Path("image"),proof=True,**flags)
            self.assertRaises(ValueError,check,Path("nouveau"),None,proof=True)
            run.assert_not_called()

    def test_size_and_file_type(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            path = root / "board.rom"
            for n in (512, 2 * 1024 * 1024):
                data = bytes(n)
                path.write_bytes(data)
                self.assertEqual(read_saved(path), data)
            link = root / "alias"
            link.symlink_to(path)
            pipe = root / "input"
            os.mkfifo(pipe)
            for invalid in (link, pipe, root):
                with self.assertRaises(ValueError):
                    read_saved(invalid)
            for n in (511, 2 * 1024 * 1024 + 1):
                path.write_bytes(bytes(n))
                with self.assertRaises(ValueError):
                    read_saved(path)

    def test_replace_and_modify(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "board.rom"
            other = Path(tmp) / "other.rom"
            path.write_bytes(bytes(512))
            other.write_bytes(bytes(512))
            saved_open = os.open

            def replace(name, flags):
                other.replace(path)
                return saved_open(name, flags)

            with patch("check_gp106_vbios.os.open", replace):
                with self.assertRaisesRegex(ValueError, "replaced"):
                    read_saved(path)

            def shorten(name, flags):
                with open(name, "r+b") as output:
                    output.truncate(511)
                return saved_open(name, flags)

            with patch("check_gp106_vbios.os.open", shorten):
                with self.assertRaisesRegex(ValueError, "changed"):
                    read_saved(path)
