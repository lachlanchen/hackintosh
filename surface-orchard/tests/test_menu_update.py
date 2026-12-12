from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_setup as setup
import update_menu as menu


class MenuCommandTests(unittest.TestCase):
    def test_cli_separates_audio_and_install(self):
        with patch.object(setup.audio_status, "observe") as audio, patch.object(menu, "build_and_stage") as stage:
            self.assertEqual(setup.main(["audio"]), 0)
            audio.assert_called_once_with()
            stage.assert_not_called()
            self.assertEqual(setup.main(["install-menu"]), 0)
            stage.assert_called_once_with()
            audio.assert_called_once_with()


@unittest.skipUnless(sys.platform == "darwin", "uses macOS atomic exchange")
class MenuUpdateTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.home = Path(folder.name).resolve()
        self.exe = self.home/"Library/Application Support/SurfaceOrchard/Menu/OrchardWiFi"
        self.agent = self.home/"Library/LaunchAgents"/(menu.LABEL + ".plist")
        self.source = self.home/"new"
        self.exe.parent.mkdir(parents=True)
        self.agent.parent.mkdir(parents=True)
        self.agent.write_bytes(plistlib.dumps(dict(Label=menu.LABEL, ProgramArguments=[str(self.exe)])))
        for path, value in ((self.exe, b"previous"), (self.source, b"candidate")):
            path.write_bytes(value)
            path.chmod(0o700)
        self.kicks = 0
        for mocked in (patch.object(Path, "home", return_value=self.home),
                       patch.object(menu.subprocess, "run", side_effect=self.run_command),
                       redirect_stdout(StringIO())):
            mocked.__enter__()
            self.addCleanup(mocked.__exit__, None, None, None)

    def run_command(self, args, **kwargs):
        if args[0] == "/bin/launchctl":
            self.kicks += 1
            if kwargs["check"]:
                raise subprocess.CalledProcessError(1, args)
        else:
            self.assertEqual(args[:4], ["/usr/bin/codesign", "--verify", "--strict",
                                        '-R=identifier "' + menu.LABEL + '"'])
            if args[-1].read_bytes() == b"invalid":
                raise subprocess.CalledProcessError(1, args)

    def test_default_no_restart_repeat_and_rollback(self):
        menu.install(self.source)
        menu.install(self.source)
        self.assertEqual(self.exe.read_bytes(), b"candidate")
        backup, = self.exe.parent.glob("OrchardWiFi.previous-*")
        self.assertEqual(backup.read_bytes(), b"previous")
        menu.install(backup)
        self.assertEqual(self.exe.read_bytes(), b"previous")
        self.assertEqual(self.kicks, 0)

    def test_bad_input_never_installed(self):
        self.source.write_bytes(b"invalid")
        with self.assertRaises(subprocess.CalledProcessError):
            menu.install(self.source)
        self.source.unlink()
        self.source.symlink_to(self.exe)
        with self.assertRaises(ValueError):
            menu.install(self.source)
        self.agent.chmod(0o666)
        with self.assertRaises(ValueError):
            menu.existing()
        self.assertEqual(self.exe.read_bytes(), b"previous")
        self.assertEqual(self.kicks, 0)

    def test_explicit_failed_restart_puts_original_back(self):
        with self.assertRaises(subprocess.CalledProcessError):
            menu.install(self.source, restart=True)
        self.assertEqual(self.exe.read_bytes(), b"previous")
        self.assertEqual(self.kicks, 2)

    def test_concurrent_replacement_never_deleted(self):
        original = menu.exchange
        def swapped(stage, exe):
            original(stage, exe)
            other = self.home/"concurrent"
            other.write_bytes(b"concurrent")
            other.chmod(0o700)
            other.replace(exe)
        with patch.object(menu, "exchange", side_effect=swapped), self.assertRaises(ValueError):
            menu.install(self.source)
        self.assertEqual(self.exe.read_bytes(), b"concurrent")
        self.assertEqual(self.kicks, 0)
