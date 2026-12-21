"""Only a released, matching pair can become a private board.rom."""
from hashlib import sha256
from pathlib import Path
import stat
import subprocess
import tempfile
import unittest
from unittest.mock import patch

import gp106_board_copy as board
import gp106_imports as imports

BODY = b"\x55\xaa".ljust(board.LENGTH, b"\x13")
NODE = dict(OrchardLayoutPolicy="capture-v10", OrchardBoardBudget="two-passes-v1",
            OrchardBoardState="surface-image-and-released", OrchardDecodeRestored=True,
            OrchardBoardFingerprint=sha256(BODY).digest())


class Copy(unittest.TestCase):
    def test_exact_release_and_bytes(self):
        board.validate_copy(BODY, NODE)
        for key in NODE:
            with self.subTest(key=key):
                self.assertRaises(ValueError, board.validate_copy, BODY, NODE | {key: 1})
        for key in ("OrchardGP106BoardCopy", "OrchardBoardFault", "OrchardBoardTransaction",
                    "OrchardBoardStep", "OrchardBoardCleanup"):
            self.assertRaises(ValueError, board.validate_copy, BODY, NODE | {key: False})
        for body in (BODY[:-1], BODY + b"x", b"aa" + BODY[2:], BODY[:-1] + b"x"):
            self.assertRaises(ValueError, board.validate_copy, body, NODE)

    def test_new_user_file_only_after_readback(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            for data, rc in ((BODY[:-1], 0), (BODY, 77), (bytes(len(BODY)), 0), (BODY, 0)):
                def helper(cmd, *, stdout, timeout):
                    self.assertEqual(cmd, [*board.ADMIN, "helper", "--capture"])
                    self.assertEqual(stdout.tell(), 0)
                    stdout.write(data)
                    return subprocess.CompletedProcess(cmd, rc)

                with (patch.object(board.subprocess, "run", side_effect=helper),
                      patch.object(board.ir.camera, "registry", return_value=[NODE])):
                    if rc or data != BODY:
                        self.assertRaises(ValueError, board.collect, root, "helper")
                        self.assertFalse(list(root.glob("*/board.rom")))
                    else:
                        result = board.collect(root, "helper")
                        self.assertEqual(result.read_bytes(), BODY)
                        self.assertEqual(stat.S_IMODE(result.stat().st_mode), 0o600)
                        self.assertEqual(stat.S_IMODE(result.parent.stat().st_mode), 0o700)

    def test_helper_pin_excludes_symlinks_and_changed_builds(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(board, "HELPER", sha256(b"test").hexdigest()):
            root = Path(tmp).resolve()
            exe = root / "build/gp106.abcdef/request-capture"
            exe.parent.mkdir(parents=True)
            exe.write_bytes(b"other")
            exe.chmod(0o700)
            self.assertRaises(ValueError, board.reader, root)
            exe.write_bytes(b"test")
            self.assertEqual(board.reader(root), exe)
            source = exe.rename(root / "actual")
            exe.symlink_to(source)
            self.assertRaises(ValueError, board.reader, root)

    def test_profile_requires_exact_import_delta(self):
        extra = {"__ZN6OSData9withBytesEPKvj":"com.apple.kpi.libkern","_proc_selfpid":"com.apple.kpi.bsd"}
        with patch.object(imports, "verify_one_imports") as previous:
            imports.verify_capture_imports(extra | {"unchanged": "provider"})
            self.assertEqual(set(previous.call_args.args[0]), {"__ZNK15IORegistryEntry12copyPropertyEPKc",
                             "__ZN9IOService4freeEv", "_kOSBooleanFalse", "unchanged"})
            for name in (*extra, "_kOSBooleanFalse"):
                self.assertRaises(ValueError, imports.verify_capture_imports, extra | {name: "wrong"})
