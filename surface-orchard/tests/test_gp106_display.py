from contextlib import nullcontext, redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gp106_display as display
from check_gp106_vbios import BOARD_BYTES, read_saved


def primary():
    data = bytearray(512)
    data[:2] = b"\x55\xaa"
    data[24] = 32
    data[32:40] = b"PCIR\xde\x10\x20\x1c"
    data[48] = 1
    data[-1] = -sum(data) & 255
    return bytes(data)


class Display:
    KEY_QUERY_VALUE, KEY_ENUMERATE_SUB_KEYS, KEY_WOW64_64KEY = 1, 8, 256
    HKEY_LOCAL_MACHINE = object()
    REG_SZ, REG_BINARY = 1, 3

    def __init__(self):
        self.names = ["Properties", "0000", "0001"]
        self.data = primary()
        self.desc = display.DESCRIPTION
        self.kind = self.REG_BINARY
        self.session = self.cached = True
        self.session_reads = self.observations = 0
        self.change = False

    def OpenKey(self, parent, key, reserved, access):
        if parent is self.HKEY_LOCAL_MACHINE:
            if (key, reserved, access) != (display.DISPLAY, 0, 265):
                raise AssertionError("Unexpected root access")
            self.observations += 1
            return nullcontext("class")
        if reserved or access != 257:
            raise AssertionError("Unexpected child access")
        if parent == "class" and key in self.names and key.isdigit():
            return nullcontext(key)
        if parent == "0001" and key == "Session":
            if not self.session:
                raise FileNotFoundError
            return nullcontext("Session")
        raise AssertionError("Not the exact slot")

    def QueryInfoKey(self, key):
        return len(self.names) if key == "class" else 1, 3, 15

    def EnumKey(self, key, i):
        return self.names[i]

    def QueryValueEx(self, key, name):
        if key == "class" and name == "Class":
            return "Display", self.REG_SZ
        if key == "0000" and name == "MatchingDeviceId":
            return display.MATCH + "0", self.REG_SZ
        if key.startswith("000"):
            return {"MatchingDeviceId": display.MATCH.lower(), "DriverDesc": self.desc,
                    "HardwareInformation.BiosString": "Version86.6.62.0.1"}[name], self.REG_SZ
        if key == "Session" and name == "vbios":
            self.session_reads += 1
            if not self.cached:
                raise FileNotFoundError
            data = self.data + bytes(512) if self.change and self.observations == 2 else self.data
            return data, self.kind
        raise AssertionError("Unrelated value")


class DisplayTests(unittest.TestCase):
    def test_no_default_write_and_two_matching_reads(self):
        self.assertEqual(display.BOARD_BYTES, BOARD_BYTES)
        api = Display()
        api.data += bytes(BOARD_BYTES - len(api.data))
        with patch.object(display, "save_private") as save, redirect_stdout(StringIO()) as log:
            self.assertEqual(display.check(api), 0)
            save.assert_not_called()
        self.assertEqual(api.session_reads, 2)
        self.assertIn("86.6.62.0.1", log.getvalue())
        self.assertIn("full window length: True", log.getvalue())

    def test_absent_session_or_cache(self):
        for name in ("session", "cached"):
            api = Display()
            setattr(api, name, False)
            with patch.object(display, "save_private") as save, redirect_stdout(StringIO()):
                self.assertEqual(display.check(api, True), 77)
                save.assert_not_called()

    def test_not_one_exact_owner(self):
        for names, desc in ((["0000"], display.DESCRIPTION),
                            (["0001", "0002"], display.DESCRIPTION), (["0001"], "Other")):
            api = Display()
            api.names, api.desc = names, desc
            with self.assertRaises(ValueError):
                display.observe(api)
            self.assertEqual(api.session_reads, 0)

    def test_no_mutation_or_wrong_type(self):
        for key, value in (("change", True), ("kind", Display.REG_SZ), ("data", b"no")):
            api = Display()
            setattr(api, key, value)
            with patch.object(display, "save_private") as save, redirect_stdout(StringIO()):
                with self.assertRaises(ValueError):
                    display.check(api, True)
                save.assert_not_called()

    def test_no_ambiguous_foreign_or_partial_primary(self):
        rom = primary()
        for i in (0, 24, 32, 36, 39, 48, 52):
            data = bytearray(rom)
            data[i] ^= 1
            data[-1] = -sum(data[:-1]) & 255
            with self.assertRaises(ValueError, msg=str(i)):
                display.candidate(data)
        for data in (rom[:-1], rom + rom, rom + b"x", rom[:-1] + bytes(1), rom + bytes(2*1024*1024)):
            with self.assertRaises(ValueError):
                display.candidate(data)

    def test_explicit_copy_is_unmodified_and_never_overwritten(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            parent = root / "AppData" / "Local"
            parent.mkdir(parents=True)
            with patch.object(Path, "home", return_value=root), redirect_stdout(StringIO()):
                for _ in range(2):
                    self.assertEqual(display.check(Display(), True), 0)
            files = list(parent.glob("Orchard-GP106-*/display.rom"))
            self.assertEqual([read_saved(p) for p in files], [primary()]*2)
            link = root / "redirect"
            link.symlink_to(parent)
            with self.assertRaises(ValueError):
                display.save_private(link, primary())
            with patch.object(tempfile, "mkdtemp", return_value=str(files[0].parent)):
                with self.assertRaises(FileExistsError):
                    display.save_private(parent, bytes(512))
            self.assertEqual(read_saved(files[0]), primary())


if __name__ == "__main__":
    unittest.main()
