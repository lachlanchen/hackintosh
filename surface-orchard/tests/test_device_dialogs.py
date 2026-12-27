import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import device_dialogs as dialogs
import gp106_board_copy as board
import peer_start as peer


class Buttons(unittest.TestCase):
    def test_no_dialog_from_cached_status_or_read_only_peer(self):
        with patch.object(dialogs, "selected") as select, patch("subprocess.run") as run:
            with self.assertRaises(ValueError):
                board.power_status(local=True)
            with self.assertRaises(ValueError):
                peer.run(local=True)
            select.assert_not_called()
            run.assert_not_called()

    def test_cancel_requires_no_gpu_command_and_no_text_fallback(self):
        ok = subprocess.CompletedProcess([], 0)
        stop = subprocess.CompletedProcess([], 77)
        with patch.object(dialogs, "selected", return_value="button") as pick, \
             patch("subprocess.run") as run, patch("builtins.input") as terminal:
            run.side_effect = [stop]
            self.assertRaises(ValueError, board.confirm_status, "reader", local=True)
            run.assert_called_once_with([*board.ADMIN, "reader"], stdin=subprocess.DEVNULL, timeout=10)
            run.side_effect = [ok, stop]
            self.assertRaises(ValueError, board.confirm_status, "reader", local=True)
            run.assert_called_with(["button", "--confirm-status"], timeout=45)
            run.side_effect = [ok, subprocess.TimeoutExpired("button", 45)]
            self.assertRaises(subprocess.TimeoutExpired, board.confirm_status, "reader", local=True)
            pick.side_effect = ["button", "replacement"]
            run.side_effect = [ok]
            self.assertRaises(ValueError, board.confirm_status, "reader", local=True)
            self.assertFalse(any("--observe-power" in c.args[0] for c in run.call_args_list))
            terminal.assert_not_called()

    def test_peer_probe_confirms_only_session(self):
        with patch.object(dialogs, "selected", return_value="button") as pick, \
             patch("subprocess.run", return_value=subprocess.CompletedProcess([], 0)) as run:
            self.assertEqual(peer.prompt_helper("terminal", local=True), "button")
            run.assert_called_once_with([*peer.ADMIN, "button", "--check-console"],
                                        stdin=subprocess.DEVNULL, timeout=5)
            pick.side_effect = ["button", "replacement"]
            self.assertRaises(ValueError, peer.prompt_helper, "terminal", local=True)
            pick.side_effect = None
            run.return_value = subprocess.CompletedProcess([], 77)
            self.assertRaises(ValueError, peer.prompt_helper, "terminal", local=True)
            self.assertFalse(any("--start-recorded" in c.args[0] for c in run.call_args_list))

    @unittest.skipUnless(os.getuid() == os.geteuid() != 0, "Desktop account required")
    def test_dialog_identity_and_private_folder(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(dialogs, "ROOT", Path(tmp).resolve()):
            folder = dialogs.ROOT / "build/consent.12345678"
            folder.mkdir(mode=0o700, parents=True)
            helper = folder / "trial"
            helper.write_bytes(b"test")
            helper.chmod(0o700)
            with patch.dict(dialogs.PINS, {"trial": dialogs.digest(helper)}):
                self.assertEqual(dialogs.selected("trial"), helper)
                folder.chmod(0o755)
                self.assertRaises(ValueError, dialogs.selected, "trial")
                folder.chmod(0o700)
                helper.write_bytes(b"changed")
                self.assertRaises(ValueError, dialogs.selected, "trial")
