from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
from struct import pack_into
import sys
import tempfile
import unittest
from unittest.mock import patch
from zlib import crc32

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gp106_capture as slot


def record(*, state=7, body=b"\x55\xaa" + bytes(510)):
    result = bytearray(slot.SIZE)
    result[:16] = slot.MARKER
    pack_into("<II", result, 16, state, len(body))
    result[slot.HEADER:slot.HEADER+len(body)] = body
    return checked(result)


def checked(result):
    pack_into("<I", result, 24, 0)
    pack_into("<I", result, 24, crc32(result))
    return bytes(result)


class CaptureTests(unittest.TestCase):
    def test_run_preflight_is_read_only(self):
        import check_defaults
        import gp106_board_copy as board
        import independent_infrared as ir
        import peer_start as peer
        import stage_gp106_cache
        mounts = (Path("/Volumes/usb"), Path("/Volumes/recovery"))
        usb = mounts[0]
        pair = ((71, "key"), (72, "recovery"))
        with patch.object(peer, "verified_media", return_value=(mounts, pair)) as verify, \
                patch.object(peer.lease.base, "mounted_identity", return_value=pair) as mounted, \
                patch.object(peer, "reader") as station, patch.object(peer, "check_launcher") as launcher, \
                patch.object(ir, "helpers") as helpers, patch.object(board, "reader") as reader, \
                patch.object(ir, "local_tools") as dialogs, \
                patch.object(slot, "check_archive") as archive, patch.object(stage_gp106_cache, "folder"), \
                patch.object(slot, "read_slot") as read, patch.object(slot, "create_slot") as create, \
                patch.object(peer.subprocess, "run") as spawn, redirect_stdout(StringIO()) as out:
            read.return_value = record(state=2, body=b"")
            check_defaults.run_inputs(usb)
            verify.assert_called_once_with(usb, profile="run.cfg")
            archive.assert_called_once_with(usb)
            launcher.assert_called_once_with()
            helpers.assert_called_once_with()
            dialogs.assert_not_called()
            station.assert_called_once_with(peer.lease.base.ROOT, "run.cfg")
            reader.assert_called_once_with(peer.lease.base.ROOT)
            self.assertIn("no RAM cache", out.getvalue())
            self.assertEqual(read.call_count, 2)
            self.assertEqual(read.call_args.args[1], 71)
            read.return_value = record(body=b"\x55\xaa" + bytes(board.LENGTH - 2))
            check_defaults.run_inputs(usb, "visit.cfg")
            dialogs.assert_called_once_with()
            verify.assert_called_with(usb, profile="visit.cfg")
            station.assert_called_with(peer.lease.base.ROOT, "visit.cfg")
            check_defaults.run_inputs(usb, "steady.cfg")
            self.assertEqual(dialogs.call_count, 2)
            verify.assert_called_with(usb, profile="steady.cfg")
            station.assert_called_with(peer.lease.base.ROOT, "steady.cfg")
            self.assertIn("gpu-rom --save", out.getvalue())
            self.assertEqual(reader.call_count, 1)
            read.return_value = bytes(slot.SIZE)
            self.assertRaises(ValueError, check_defaults.run_inputs, usb)
            read.side_effect = [slot.ARMED, record()]
            self.assertRaisesRegex(ValueError, "second read", check_defaults.run_inputs, usb)
            read.side_effect = None
            read.return_value = slot.ARMED
            mounted.return_value = (pair[0], (72, "changed"))
            self.assertRaisesRegex(ValueError, "volumes changed", check_defaults.run_inputs, usb)
            spawn.assert_not_called()
            create.assert_not_called()

    def test_board_rechecks_both_recovery_volumes_and_the_running_desktop(self):
        import check_defaults
        import gp106_board_copy as board
        import stage_wireless as wifi
        from unittest.mock import call

        mounts = Path("/Volumes/usb"), Path("/Volumes/recovery")
        pair = ((71, "stick"), (72, "backup"))
        usb = mounts[0]
        with (patch.object(slot, "check_archive") as archive,
              patch.object(slot, "verified_slot", return_value=record(state=2, body=b"")),
              patch.object(wifi.lease.base, "volume_identity", return_value=pair[0]),
              patch.object(wifi.lease, "platform"),
              patch.object(wifi.lease.old, "detected_paths", return_value=mounts),
              patch.object(wifi.lease.base, "mounted_identity", return_value=pair),
              patch.object(wifi.lease, "verify_inputs", return_value=(None, "same")) as verify,
              patch.object(check_defaults, "check_usb") as checked,
              patch.object(board, "check_live") as live,
              patch.object(board, "attended", return_value=0) as start,
              patch.object(slot.os, "getuid", return_value=501),
              patch.object(slot.os, "geteuid", return_value=501)):
            for profile in (*board.auto.DESKTOP, "peer.cfg"):
                live.return_value = ({"boot_session":"one"}, profile)
                checked.reset_mock()
                verify.reset_mock()
                self.assertEqual(slot.run(usb, board=True), 0)
                selected = None if profile == "peer.cfg" else profile
                self.assertEqual(checked.call_args_list, [call(usb, recommend=False, live=selected)] * 2)
                self.assertEqual(verify.call_args_list, [call(*mounts)] * 2)
                start.assert_called_with(wifi.lease.base.ROOT, mounts, pair, live.return_value)
                archive.assert_called_with(usb)
            start.reset_mock()
            verify.side_effect = [(None, "first"), (None, "changed")]
            self.assertRaisesRegex(ValueError, "Recovery", slot.run, usb, board=True)
            start.assert_not_called()

    def test_board_will_not_collect_when_identity_changes_inside_lock(self):
        import gp106_board_copy as board
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / "request-trial").touch()
            with (patch.object(board, "HELPERS", folder),
                  patch.object(board, "check_live", return_value=({"boot_session":"second"}, "visit.cfg")),
                  patch.object(board, "reader") as reader):
                self.assertRaisesRegex(ValueError, "device changed", board.attended, folder, (), (),
                                       ({"boot_session":"first"}, "visit.cfg"))
                reader.assert_not_called()

    def test_valid_checksum_is_not_a_layout_or_source_check(self):
        for size in (512, 0x7fe00, 0x80000, 0x90000):
            body = b"\x55\xaa" + bytes([0x5a]) * (size - 2)
            self.assertEqual(slot.decode(record(body=body)), ("Surface metadata only", body))
        for index, label in enumerate(slot.STATES):
            if index != 7:
                self.assertEqual(slot.decode(record(state=index, body=b"")), (label, b""))
                self.assertRaises(ValueError, slot.decode, record(state=index))
        self.assertRaises(ValueError, slot.decode, record(state=9, body=b""))
        for body in (b"", bytes(512), b"\x55\xaa", b"\x55\xaa" + bytes(511)):
            self.assertRaises(ValueError, slot.decode, record(body=body))

    def test_torn_or_foreign_slots(self):
        data = record()
        for invalid in (slot.ARMED, data[:-1], data+b"x", bytes(slot.SIZE)):
            self.assertRaises(ValueError, slot.decode, invalid)
        for i in (0, 15, 16, 20, 24, 28, 511, 512, 513, 514, 1023, 1024, -1):
            changed = bytearray(data)
            changed[i] ^= 1
            self.assertRaises(ValueError, slot.decode, changed)
            if i not in (24, 514, 1023):
                self.assertRaises(ValueError, slot.decode, checked(changed))

    def test_create_is_exclusive_and_read_does_not_follow_links(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            root = os.open(parent, os.O_RDONLY | os.O_DIRECTORY)
            self.addCleanup(os.close, root)
            dev = os.fstat(root).st_dev
            slot.create_slot(root, dev)
            self.assertEqual(slot.read_slot(root, dev), slot.ARMED)
            self.assertRaises(ValueError, slot.read_slot, root, dev + 1)
            path = parent / slot.NAME
            path.write_bytes(record())
            self.assertRaises(FileExistsError, slot.create_slot, root, dev)
            self.assertEqual(slot.read_slot(root, dev), record())
            source = path.rename(parent / "old")
            os.link(source, path)
            self.assertRaises(ValueError, slot.read_slot, root, dev)
            path.unlink()
            path.symlink_to(source)
            self.assertRaises(OSError, slot.read_slot, root, dev)
            self.assertRaises(FileExistsError, slot.create_slot, root, dev)
            self.assertEqual(source.read_bytes(), record())

    def test_private_save_never_reuses_a_path(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            self.assertRaises(ValueError, slot.save_private, parent, slot.ARMED)
            self.assertRaises(ValueError, slot.save_private, parent, record(state=0, body=b""))
            self.assertFalse(list(parent.iterdir()))
            path = slot.save_private(parent, record())
            self.assertEqual(path.read_bytes(), slot.decode(record())[1])
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(path.parent.stat().st_mode & 0o777, 0o700)
            self.assertNotEqual(slot.save_private(parent, record()), path)
            parent.chmod(0o750)
            self.assertRaises(ValueError, slot.save_private, parent, record())
