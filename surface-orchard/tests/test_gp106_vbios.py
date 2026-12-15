import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from check_gp106_vbios import read_saved


class SavedRomTests(unittest.TestCase):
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
