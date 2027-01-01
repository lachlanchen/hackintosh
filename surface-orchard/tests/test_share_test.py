import contextlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

import orchard_setup
import share_test as share
import trial_fusion


@unittest.skipUnless(sys.platform == "darwin", "requires AppKit")
class FixtureTests(unittest.TestCase):
    def test_panel_outcomes_without_opening_a_panel(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "PanelFixture"
            subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                            Path(__file__).with_name("share_panel.m"), "-framework", "AppKit", "-o", exe],
                           check=True, timeout=60)
            subprocess.run([exe], stdin=subprocess.DEVNULL, check=True, timeout=10)

    def test_clipboard_receipt_uses_only_an_isolated_board(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder) / "ClipboardFixture"
            src = Path(__file__).with_name("share_clipboard.m")
            subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                            src, "-framework", "AppKit", "-framework", "CoreGraphics", "-o", exe],
                           check=True, timeout=60)
            subprocess.run([exe], stdin=subprocess.DEVNULL, check=True, timeout=10)

    def test_no_file_or_panel_on_bad_input(self):
        with tempfile.TemporaryDirectory() as folder:
            fixture = Path(folder) / "Orchard-AirDrop-Test.txt"
            exe = Path(folder) / "OrchardShare"
            subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                            Path(share.__file__).with_name("share_test.m"), "-framework", "AppKit", "-o", exe],
                           check=True, timeout=60)
            for value in (b"", b"ABCD-EFG", b"ABCD EFGH", b"abcd-EFGH", b"ABCD-X\x00XX", b"ABCD-EFGHX"):
                result = subprocess.run([exe, "--available"], input=value, timeout=5)
                self.assertEqual(result.returncode, 77)
                self.assertFalse(fixture.exists())
            fixture.write_bytes(b"Existing file")
            result = subprocess.run([exe, "--available"], input=b"ABCD-EFGH", timeout=5)
            self.assertEqual(result.returncode, 77)
            self.assertEqual(fixture.read_bytes(), b"Existing file")
            for value in (b"", b"ABCD-EFGH", b"ABCD-EFGHIJKL/MNOP", b"ABCD-EFGHIJKL-MNOP!"):
                result = subprocess.run([exe, "--return-panel"], input=value, timeout=5)
                self.assertEqual(result.returncode, 77)
            paired = Path(folder) / "Orchard-AirDrop-IJKL-MNOP.txt"
            paired.write_bytes(b"Existing paired file")
            result = subprocess.run([exe, "--return-panel"], input=b"ABCD-EFGHIJKL-MNOP", timeout=5)
            self.assertEqual(result.returncode, 77)
            self.assertEqual(paired.read_bytes(), b"Existing paired file")


class ReturnTests(unittest.TestCase):
    def setUp(self):
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        self.path = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        (self.path / "request-trial").touch()
        stack.enter_context(patch.object(trial_fusion, "HELPERS", self.path))
        downloads = self.path / "Downloads"
        downloads.mkdir()
        self.expected = b"Orchard AirDrop check: ABCD-EFGH\n"
        self.file = downloads / "Orchard-AirDrop-IJKL-MNOP.txt"
        stack.enter_context(patch.object(share.Path, "home", return_value=self.path))
        self.observe = stack.enter_context(patch("check_airdrop.observe", return_value=0))
        self.live = stack.enter_context(patch("check_airdrop.report",
                                             return_value={"macos_build": "24G720", "boot_session": "same"}))
        self.node = {"OrchardPeerCreateHistory": 259}
        stack.enter_context(patch("check_airdrop.registry", return_value=[self.node]))
        self.station = stack.enter_context(patch("check_airdrop.linked_port", return_value=("en5", (1, 2, 3), "OrchardPort")))
        self.peer = stack.enter_context(patch("check_airdrop.peer_identity", return_value=("awdl0", "OrchardPeerPort", 4, 5)))
        self.bt = stack.enter_context(patch("check_airdrop.bluetooth_identity", return_value=6))
        self.binding = stack.enter_context(patch("check_airdrop.binding_complete", return_value=True))
        stack.enter_context(patch("check_airdrop.peer_boot", return_value=("same", 1)))
        self.watch = unittest.mock.Mock()
        self.monitor = stack.enter_context(patch.object(share.graphics_health, "live_watch",
                                                        return_value=contextlib.nullcontext(self.watch)))
        self.panel = stack.enter_context(patch.object(share, "panel", return_value=0))
        stack.enter_context(patch.object(share, "ticket", side_effect=["ABCD-EFGH", "IJKL-MNOP"]))
        self.sample = unittest.mock.Mock(return_value=None)
        self.meter = stack.enter_context(patch.object(share.peer_traffic, "meter",
                                                     return_value=contextlib.nullcontext(self.sample)))
        stack.enter_context(patch("builtins.input", side_effect=AssertionError("unexpected prompt")))
        self.output = stack.enter_context(contextlib.redirect_stdout(io.StringIO()))

    def test_no_link_no_open(self):
        self.observe.return_value = 77
        with patch.object(share.os, "open", side_effect=AssertionError("no folder access")):
            self.assertEqual(share.round_trip(), 77)
        self.panel.assert_not_called()

    def test_no_chooser_during_another_attended_check(self):
        with trial_fusion.device_lock():
            self.assertRaisesRegex(ValueError, "still running", share.round_trip)
        self.observe.assert_not_called()
        self.panel.assert_not_called()
        self.observe.return_value = 77
        self.assertEqual(share.round_trip(), 77)
        self.observe.assert_called_once_with()

    def test_preexisting_match(self):
        self.file.write_bytes(self.expected)
        self.assertEqual(share.round_trip(), 77)
        self.panel.assert_not_called()

    def test_chooser_alone_not_delivery(self):
        self.sample.side_effect = [(1, 0, 0), (1, 900, 256), (1, 1100, 800)]
        with patch.object(share.time, "monotonic", side_effect=[0, 1, 121]), patch.object(share.time, "sleep"):
            self.assertEqual(share.round_trip(), 77)
        self.panel.assert_called_once_with("ABCD-EFGH", returned="IJKL-MNOP", before_open=unittest.mock.ANY)
        self.monitor.assert_called_once_with(400, session="same")
        self.assertIn("Outbound chooser: macOS counted 900 bytes out, 256 bytes in", self.output.getvalue())
        self.assertIn("Return wait: macOS counted 200 bytes out, 544 bytes in", self.output.getvalue())

    def test_revalidate_after_compilation_before_native_panel(self):
        def prepared(*args, before_open, **kw):
            before_open()
            return 81
        self.panel.side_effect = prepared
        for source, changed in ((self.station, ("en5", (1, 9, 3), "OrchardPort")),
                                (self.peer, ("awdl0", "OrchardPeerPort", 4, 9)),
                                (self.bt, 7), (self.binding, False)):
            with self.subTest(changed=changed):
                source.side_effect = [source.return_value, changed]
                with patch.object(share, "ticket", return_value="ABCD-EFGH"):
                    self.assertRaisesRegex(ValueError, "No chooser opened", share.round_trip)
                source.side_effect = None
        self.assertEqual(share.round_trip(), 77)
        self.assertIn("Apple reported cancellation", self.output.getvalue())

    def test_missing_claim_before_compilation(self):
        self.node.clear()
        self.assertEqual(share.round_trip(), 77)
        self.panel.assert_not_called()

    def test_rejoin_on_same_ports_does_not_inherit_the_first_check(self):
        self.node["OrchardJoinTotals"] = b"fixture"
        self.panel.side_effect = lambda *a, **kw: kw["before_open"]()
        with patch.object(share.peer_traffic, "join_identity", side_effect=[(1, 1, 1), (1, 2, 2)]):
            self.assertRaisesRegex(ValueError, "No chooser opened", share.round_trip)

    def test_cancelled_outbound_skips_return_wait(self):
        self.panel.return_value = 81
        with patch.object(share, "_receive", side_effect=AssertionError("no confirmed send")):
            self.assertEqual(share.round_trip(), 77)
        self.assertIn("did not identify which device", self.output.getvalue())
        self.assertEqual(self.sample.call_count, 2)

    def test_failed_display_observation_never_counts_panel_as_delivery(self):
        self.watch.permit.side_effect = share.graphics_health.RecoveryFault("restart")
        with patch.object(share, "_receive") as receive:
            self.assertRaisesRegex(share.graphics_health.RecoveryFault, "restart", share.round_trip)
            receive.assert_not_called()
        self.assertNotIn("Exact test file", self.output.getvalue())

    def test_unknown_board_skips_panel(self):
        self.live.return_value = {"macos_build": "new", "boot_session": "same"}
        self.assertEqual(share.round_trip(), 77)
        self.monitor.assert_not_called()
        self.panel.assert_not_called()

    def test_exact_return(self):
        def send(*args, **kw):
            self.file.write_bytes(self.expected)
            return 0
        self.panel.side_effect = send
        real = os.stat
        with patch.object(share.sys, "stdin") as stdin, patch.object(share.sys, "stdout") as stdout, \
                patch.object(share.os, "stat") as stat:
            stdin.isatty.return_value = stdout.isatty.return_value = True
            stat.side_effect = lambda path, *a, **kw: (
                real(self.path) if path == "/dev/console" else real(path, *a, **kw))
            self.assertEqual(orchard_setup.main(["share-test", "airdrop", "--round-trip"]), 0)
            self.assertNotIn("ABCD-EFGH", str(stdout.write.mock_calls))
        self.assertEqual(self.file.read_bytes(), self.expected)

    def test_reject_replacements(self):
        fd = os.open(self.file.parent, os.O_RDONLY | os.O_DIRECTORY)
        self.addCleanup(os.close, fd)
        def receive():
            return share._receive(fd, self.file.name, self.expected)
        self.assertIsNone(receive())
        self.file.write_bytes(b"partial")
        self.assertIsNone(receive())
        self.file.write_bytes(b"x" * len(self.expected))
        self.assertIs(receive(), False)
        self.file.write_bytes(self.expected)
        other = self.file.with_suffix(".other")
        os.link(self.file, other)
        self.assertIs(receive(), False)
        self.file.unlink()
        self.file.symlink_to(other)
        self.assertIs(receive(), False)
        self.file.unlink()
        os.mkfifo(self.file)
        self.assertIs(receive(), False)

    def test_replaced_before_open_does_not_read(self):
        fd = os.open(self.file.parent, os.O_RDONLY | os.O_DIRECTORY)
        self.addCleanup(os.close, fd)
        self.file.write_bytes(self.expected)
        other = self.file.with_suffix(".other")
        other.write_bytes(self.expected)
        real_open = os.open
        def swap(*a, **kw):
            os.replace(other, self.file)
            return real_open(*a, **kw)
        with (patch.object(os, "open", side_effect=swap),
              patch.object(os, "read", side_effect=AssertionError("read changed file"))):
            self.assertFalse(share._receive(fd, self.file.name, self.expected))

    def test_paired_never_copies(self):
        self.assertRaises(ValueError, share.run, "clipboard", paired=True)
        self.panel.assert_not_called()


class ReceiptTests(unittest.TestCase):
    def setUp(self):
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        self.os = stack.enter_context(patch.object(share, "os"))
        self.os.getuid.return_value = self.os.geteuid.return_value = self.os.stat.return_value.st_uid = 501
        self.sys = stack.enter_context(patch.object(share, "sys"))
        self.sys.stdin.isatty.return_value = self.sys.stdout.isatty.return_value = True
        self.panel = stack.enter_context(patch.object(share, "panel", return_value=0))
        self.send = stack.enter_context(patch.object(share.subprocess, "run"))
        self.input = stack.enter_context(patch("builtins.input"))
        self.code = "KDMG-TTNA"
        self.real_ticket = share.ticket
        stack.enter_context(patch.object(share, "ticket", return_value=self.code))
        self.output = stack.enter_context(contextlib.redirect_stdout(io.StringIO()))

    def test_requires_console_and_interactive_user(self):
        for check in (self.os.geteuid, self.os.getuid, self.sys.stdin.isatty, self.sys.stdout.isatty):
            with patch.object(check, "return_value", 0):
                self.assertRaises(ValueError, share.run, "airdrop")
        self.os.stat.return_value.st_uid = 502
        self.assertRaises(ValueError, share.run, "clipboard")
        self.input.assert_not_called()
        self.send.assert_not_called()
        self.panel.assert_not_called()

    def test_panel_completion_is_not_delivery(self):
        for answer in ("", "ABCD-EFGH", EOFError, KeyboardInterrupt):
            self.input.side_effect = [answer]
            self.assertEqual(share.run("airdrop"), 77)
        self.input.side_effect = [self.code.lower()]
        self.assertEqual(orchard_setup.main(["share-test", "airdrop"]), 0)
        self.panel.assert_called_with(self.code)
        self.assertNotIn(self.code, self.output.getvalue())
        self.send.assert_not_called()

    def test_failed_panel_skips_question(self):
        for status, text in ((80, "unavailable"), (81, "cancellation"), (82, "transport timeout"),
                             (83, "connection failure"), (84, "recognized cause"), (85, "No completion"),
                             (-9, "without a classified result"), (77, "without a classified result")):
            self.panel.return_value = status
            self.assertEqual(share.run("airdrop"), 77)
            self.assertIn(text, self.output.getvalue())
        self.input.assert_not_called()
        self.send.assert_not_called()

    def test_clipboard_only_after_explicit_response(self):
        self.input.side_effect = ["", "copy", "COPY", "missing", "COPY", self.code]
        for _ in range(2):
            self.assertEqual(share.run("clipboard"), 77)
        self.send.assert_not_called()
        self.assertEqual(share.run("clipboard"), 77)
        self.assertEqual(orchard_setup.main(["share-test", "clipboard"]), 0)
        self.assertEqual(self.send.call_count, 2)
        self.send.assert_called_with(["/usr/bin/pbcopy"], input=b"Orchard Clipboard check: KDMG-TTNA",
                                     check=True, timeout=10)
        self.panel.assert_not_called()
        self.assertNotIn(self.code, self.output.getvalue())

    def test_return_word_is_opt_in_and_never_uses_terminal_input(self):
        args = ["share-test", "clipboard", "--return-word"]
        with (patch("check_continuity.observe", return_value=77) as observe,
              patch.object(share, "_native", return_value=77) as helper):
            self.assertRaises(ValueError, share.run, "airdrop", return_word=True)
            self.assertEqual(orchard_setup.main(args), 77)
            observe.assert_called_once_with(handoff_only=True)
            helper.assert_not_called()
            observe.return_value = 0
            self.assertEqual(orchard_setup.main(args), 77)
            helper.assert_called_once_with("share_clipboard.m", "--return-word", "KDMGTTNA")
            for status,description in ((71, "write failed"), (72, "No test text"), (73, "No return"),
                                       (74, "did not match"), (-9, "status unknown")):
                helper.return_value = status
                self.assertEqual(orchard_setup.main(args), 77)
                self.assertIn(description, self.output.getvalue())
            helper.return_value = 0
            self.assertEqual(orchard_setup.main(args), 0)
        self.input.assert_not_called()
        self.send.assert_not_called()
        self.panel.assert_not_called()
        self.assertNotIn("KDMGTTNA", self.output.getvalue())

    def test_word_not_in_argv(self):
        self.send.return_value.returncode = 0
        self.assertEqual(share._native("share_clipboard.m", "--return-word", "KDMGTTNA"), 0)
        self.assertEqual(self.send.call_count, 2)
        for call in self.send.call_args_list:
            self.assertNotIn("KDMGTTNA", str(call.args))
        self.assertEqual(self.send.call_args.kwargs["input"], b"KDMGTTNA")

    def test_label_format(self):
        for _ in range(32):
            self.assertRegex(self.real_ticket(), r"^[A-HJ-NP-Z]{4}-[A-HJ-NP-Z]{4}$")
