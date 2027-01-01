"""Only a released, matching pair can become a private board.rom."""
from hashlib import sha256
import os
from pathlib import Path
import stat
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch
from contextlib import nullcontext

import gp106_board_copy as board
import gp106_imports as imports
import trial_fusion as trial

BODY = b"\x55\xaa".ljust(board.LENGTH, b"\x13")
NODE = dict(OrchardLayoutPolicy="capture-v10", OrchardBoardBudget="two-passes-v1",
            OrchardBoardState="surface-image-and-released", OrchardDecodeRestored=True,
            OrchardBoardFingerprint=sha256(BODY).digest())


class Copy(unittest.TestCase):
    def setUp(self):
        self.watch = Mock()

    def test_power_report_alone_does_not_request_authorization_or_hardware(self):
        with (patch.object(board, "reader", return_value="helper") as find,
              patch.object(board, "check_live") as live,
              patch.object(board.subprocess, "run", return_value=subprocess.CompletedProcess([], 77)) as run):
            self.assertEqual(board.power_status(), 77)
            find.assert_called_once_with(board.lease.base.ROOT, power=True)
            run.assert_called_once_with(["helper", "--result"], timeout=10)
            live.assert_not_called()

    def test_power_status_checks_recovery_graphics_and_post_release(self):
        initial = ({"boot_session": "matching"}, "relay.cfg")
        with (tempfile.TemporaryDirectory() as tmp, patch.object(board, "HELPERS", Path(tmp)),
              patch.object(board, "check_live", return_value=initial),
              patch.object(board, "reader", return_value="helper"),
              patch("peer_start.verified_media", return_value=(("usb", "backup"), "pair")) as media,
              patch.object(board.lease.base, "mounted_identity", return_value="changed") as identity,
              patch.object(board.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)) as run,
              patch("builtins.input", return_value="STATUS") as answer,
              patch.object(board.graphics_health, "trial_check", side_effect=ValueError("graphics")) as graphics,
              patch.object(board.graphics_health, "live_watch", return_value=nullcontext(self.watch)),
              patch.object(board, "gpu_pending", return_value=nullcontext()) as pending):
            (Path(tmp)/"request-trial").touch()
            self.assertRaisesRegex(ValueError, "graphics", board.power_status, "usb")
            media.assert_called_once_with("usb", profile="relay.cfg", live=True)
            graphics.side_effect = None
            self.assertRaisesRegex(ValueError, "changed", board.power_status, "usb")
            identity.return_value = "pair"
            answer.return_value = "BOARD"
            self.assertRaisesRegex(ValueError, "Not confirmed", board.power_status, "usb")
            pending.assert_not_called()
            self.assertFalse(any("--observe-power" in c.args[0] for c in run.call_args_list))
            answer.return_value = "STATUS"
            self.assertEqual(board.power_status("usb"), 0)
            pending.assert_called_once_with(initial[0], label="GTX power status")
            self.assertEqual(run.call_args_list[-2].args[0], [*board.ADMIN, "helper", "--observe-power"])
            self.assertEqual(run.call_args.args[0], ["helper", "--result"])
            self.watch.permit.assert_called_with(fresh=True)
            self.watch.settle_gtx.assert_called_once_with()
            self.watch.settle_gtx.side_effect = board.graphics_health.RecoveryFault("late reset")
            self.assertRaisesRegex(board.graphics_health.RecoveryFault, "late reset", board.power_status, "usb")
            run.reset_mock()
            self.watch.permit.side_effect = ValueError("lost display observer")
            self.assertRaisesRegex(ValueError, "lost display observer", board.power_status, "usb")
            self.assertFalse(any("--observe-power" in c.args[0] for c in run.call_args_list))

    def test_graphics_warning_blocks_board_before_private_capture(self):
        login = ({"boot_session": "matching"}, "peer.cfg")
        with (tempfile.TemporaryDirectory() as tmp, patch.object(board, "HELPERS", Path(tmp)),
              patch.object(board, "check_live", return_value=login),
              patch.object(board, "reader", return_value="helper"),
              patch.object(board.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)),
              patch("builtins.input", return_value="BOARD"),
              patch.object(board.graphics_health, "trial_check", side_effect=ValueError("graphics")) as preflight,
              patch.object(board, "collect") as collect):
            (Path(tmp) / "request-trial").touch()
            self.assertRaisesRegex(ValueError, "graphics", board.attended, Path(tmp), (), (), login)
            preflight.assert_called_once_with("matching")
            collect.assert_not_called()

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
            private = root / "private"
            private.mkdir(mode=0o700)
            for boot, (data, rc) in enumerate(((BODY[:-1], 0), (BODY, 77), (bytes(len(BODY)), 0), (BODY, 0)), 1):
                login = dict(boot_session=f"{boot:032x}")
                def helper(cmd, *, stdout, timeout):
                    self.assertEqual(cmd, [*board.ADMIN, "helper", "--capture"])
                    self.assertEqual(stdout.tell(), 0)
                    self.assertTrue(trial.stopped(login))
                    stdout.write(data)
                    return subprocess.CompletedProcess(cmd, rc)

                with (patch.object(trial, "ROOT", root), patch.object(trial, "login_snapshot", return_value=login),
                      patch.object(board.subprocess, "run", side_effect=helper),
                      patch.object(board.ir.camera, "registry", return_value=[NODE])):
                    if rc or data != BODY:
                        self.assertRaises(ValueError, board.collect, private, "helper", login, self.watch)
                        self.assertTrue(trial.stopped(login))
                        self.assertFalse(list(private.glob("*/board.rom")))
                    else:
                        result = board.collect(private, "helper", login, self.watch)
                        self.assertFalse(trial.stopped(login))
                        self.assertEqual(result.read_bytes(), BODY)
                        self.assertEqual(stat.S_IMODE(result.stat().st_mode), 0o600)
                        self.assertEqual(stat.S_IMODE(result.parent.stat().st_mode), 0o700)

    def test_local_failure_never_records_a_request(self):
        with (tempfile.TemporaryDirectory() as tmp, patch.object(board, "gpu_pending") as request,
              patch.object(board.subprocess, "run") as run):
            root = Path(tmp).resolve()
            volume = os.statvfs(root)
            with patch.object(board.os, "fstatvfs") as full:
                full.return_value.f_frsize = volume.f_frsize
                full.return_value.f_bavail = (board.LENGTH - 1) // volume.f_frsize
                self.assertRaisesRegex(ValueError, "No request sent", board.collect, root, "helper", {}, self.watch)
            root.chmod(0o755)
            self.assertRaises(ValueError, board.collect, root, "helper", {}, self.watch)
            request.assert_not_called()
            run.assert_not_called()

    def test_changed_ownership_or_contents_prevents_publication(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            private = root / "private"
            private.mkdir(mode=0o700)
            def helper(cmd, *, stdout, timeout):
                stdout.write(BODY)
                return subprocess.CompletedProcess(cmd, 0)
            for boot, mutate in enumerate((lambda path: path.chmod(0o644),
                                           lambda path: path.write_bytes(BODY[:-1] + b"x"),
                                           lambda path: os.link(path, path.with_name("duplicate"))), 1):
                login = dict(boot_session=f"{boot:032x}")
                def registry(*_):
                    directory = next(private.glob("gp106-board.*/incomplete"))
                    mutate(directory)
                    return [NODE]
                with (patch.object(trial, "ROOT", root), patch.object(trial, "login_snapshot", return_value=login),
                      patch.object(board.subprocess, "run", side_effect=helper),
                      patch.object(board.ir.camera, "registry", side_effect=registry)):
                    self.assertRaisesRegex(ValueError, "Private result changed",
                                           board.collect, private, "helper", login, self.watch)
                    self.assertTrue(trial.stopped(login))
                    self.assertFalse(list(private.glob("*/board.rom")))
                    for item in private.glob("gp106-board.*/incomplete"):
                        item.rename(item.with_name("old"))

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

    def test_power_imports_allow_only_removing_the_board_boolean(self):
        unchanged = dict.fromkeys((f"symbol{i}" for i in range(325)), "provider")
        audited = unchanged | {"_kOSBooleanFalse": "provider"}
        expected = sha256("\n".join(sorted(audited)).encode("ascii")).hexdigest()
        with patch.object(imports, "AUDIT_IMPORTS", expected):
            imports.verify_power_imports(unchanged)
            incomplete = unchanged.copy()
            incomplete.pop("symbol101")
            for bad in (audited, incomplete, incomplete | {"_kOSBooleanFalse": "provider"},
                        incomplete | {"extra": "provider"}):
                self.assertRaises(ValueError, imports.verify_power_imports, bad)

    def test_profile_requires_exact_import_delta(self):
        extra = {"__ZN6OSData9withBytesEPKvj":"com.apple.kpi.libkern","_proc_selfpid":"com.apple.kpi.bsd"}
        with patch.object(imports, "verify_one_imports") as previous:
            imports.verify_capture_imports(extra | {"unchanged": "provider"})
            self.assertEqual(set(previous.call_args.args[0]), {"__ZNK15IORegistryEntry12copyPropertyEPKc",
                             "__ZN9IOService4freeEv", "_kOSBooleanFalse", "unchanged"})
            for name in (*extra, "_kOSBooleanFalse"):
                self.assertRaises(ValueError, imports.verify_capture_imports, extra | {name: "wrong"})
