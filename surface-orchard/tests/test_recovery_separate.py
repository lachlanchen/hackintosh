"""Recovery collision regression. All media, service and privileged calls are fixtures."""
from contextlib import ExitStack
import os
from pathlib import Path
import plistlib
import subprocess
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import Mock, call, patch

import recovery_separate as fix


def result(code=0, output=""):
    return subprocess.CompletedProcess((), code, output, "")


class Separate(unittest.TestCase):
    def setUp(self):
        stack = ExitStack()
        self.addCleanup(stack.close)
        self.admin = stack.enter_context(patch.object(fix, "admin", return_value=result()))
        stack.enter_context(patch.object(fix.time, "sleep"))
        self.probe = stack.enter_context(patch.object(fix.os, "kill", side_effect=ProcessLookupError))
        self.usb = {"DeviceNode": "/dev/disk5s1", "MountPoint": "/Volumes/ubuntu",
                    "VolumeUUID": "00000000-0000-0000-0000-000000000041"}
        self.root = {"DeviceNode": "/dev/disk2", "MountPoint": "/Volumes/Ubuntu",
                     "VolumeUUID": "00000000-0000-0000-0000-000000000042"}
        self.pair = self.usb, self.root
        self.rows = [{"BSD Name": d["DeviceNode"][5:], "IORegistryEntryID": i}
                     for i, d in enumerate(self.pair, 1)]
        stack.enter_context(patch.object(fix.media, "scan", return_value=(self.rows, self.pair)))
        self.registry = stack.enter_context(patch.object(fix.media, "registry", return_value=self.rows))
        stack.enter_context(patch.object(fix.subprocess, "check_output", return_value=plistlib.dumps([])))
        self.fingerprint = stack.enter_context(patch.object(fix, "usb_fingerprint", return_value="test"))
        self.expected = fix.identify(self.rows, self.pair)
        self.top = 0
        self.samefile = stack.enter_context(patch.object(Path, "samefile", return_value=True))
        stack.enter_context(patch.object(Path, "is_mount", return_value=True))
        self.status = stack.enter_context(patch.object(fix.media, "status", side_effect=self.state))

    def state(self, item):
        if not item["MountPoint"]:
            return "not mounted"
        if self.top is not None and item is not self.pair[self.top]:
            return fix.HIDDEN
        return item.get("state", "writable")

    def test_local_pin(self):
        marker = self.expected[0]
        with TemporaryDirectory() as tmp:
            record = Path(tmp) / "pin"
            self.assertRaises(FileNotFoundError, fix.pin, record, marker, remember=False)
            fix.pin(record, marker, remember=True)
            fix.pin(record, marker, remember=False)
            self.assertEqual(record.stat().st_mode & 0o777, 0o600)
            self.assertRaises(ValueError, fix.pin, record, b"x"*32, remember=True)
            self.assertEqual(record.read_bytes(), marker)
            link = Path(tmp) / "other"
            os.link(record, link)
            self.assertRaises(ValueError, fix.pin, record, marker, remember=False)
            link.unlink()
            link.symlink_to(record)
            self.assertRaises(OSError, fix.pin, link, marker, remember=True)
            record.chmod(0o644)
            self.assertRaises(ValueError, fix.pin, record, marker, remember=False)

    def test_identity_survives_boot_not_reinsertion(self):
        self.rows[1]["IORegistryEntryID"] += 1
        later = fix.identify(self.rows, self.pair)
        self.assertEqual(later[0], self.expected[0])
        self.assertNotEqual(later[1], self.expected[1])
        self.assertRaises(ValueError, fix.same, self.expected)
        self.fingerprint.return_value = "replacement"
        self.assertRaises(ValueError, fix.same, later)
        duplicates = self.rows + [self.rows[0] | {"IORegistryEntryID": 4}]
        self.assertRaises(ValueError, fix.identify, duplicates, self.pair)
        self.admin.assert_not_called()

    def test_state(self):
        self.assertEqual(fix.plan(self.pair), 0)
        self.top = 1
        self.assertEqual(fix.plan(self.pair), 1)
        self.top = None
        self.assertRaises(ValueError, fix.plan, self.pair)
        self.samefile.return_value = False
        self.root["MountPoint"] = "/Volumes/Ubuntu 1"
        self.assertEqual(fix.plan(self.pair), 1)
        self.root["state"] = "read-only"
        self.assertIsNone(fix.plan(self.pair))
        self.root["state"] = "writable"
        for wrong in ("", "/tmp/Ubuntu", "/Volumes/External", "/Volumes/Ubuntu/a"):
            self.root["MountPoint"] = wrong
            self.assertRaises(ValueError, fix.plan, self.pair)
        self.admin.assert_not_called()

    def drop(self, *args):
        self.assertEqual(args[0], fix.DISK)
        device = args[-1]
        item = self.usb if device == "disk5s1" else self.root
        if args[1] == "unmount":
            item["MountPoint"] = ""
            self.top = None
        else:
            self.assertEqual(args[1], "mount")
            if item is self.root:
                self.assertEqual(args[2], "readOnly")
                item.update(MountPoint="/Volumes/Ubuntu 1", state="read-only")
            else:
                item["MountPoint"] = "/Volumes/ubuntu"
        return result()

    def test_both_automatically_released(self):
        def both(*args):
            if args[1] == "unmount":
                self.root["MountPoint"] = ""
            return self.drop(*args)
        self.admin.side_effect = both
        fix.separate(self.expected, 0)
        self.assertEqual(self.admin.call_args_list, [
            call(fix.DISK, "unmount", "disk5s1"), call(fix.DISK, "mount", "disk5s1"),
            call(fix.DISK, "mount", "readOnly", "disk2")])

    def test_single_release_then_exposed_root(self):
        self.admin.side_effect = self.drop
        fix.separate(self.expected, 0)
        self.assertEqual(self.admin.call_args_list, [
            call(fix.DISK, "unmount", "disk5s1"), call(fix.DISK, "unmount", "disk2"),
            call(fix.DISK, "mount", "disk5s1"), call(fix.DISK, "mount", "readOnly", "disk2")])

    def test_separate_writable_root_only(self):
        self.top = None
        self.root["MountPoint"] = "/Volumes/Ubuntu 1"
        self.samefile.return_value = False
        self.admin.side_effect = self.drop
        fix.separate(self.expected, 1)
        self.assertEqual(self.admin.call_args_list, [
            call(fix.DISK, "unmount", "disk2"), call(fix.DISK, "mount", "readOnly", "disk2")])

    def test_busy_and_swapped_devices(self):
        self.admin.return_value = result(1, "dissented by PID 123 (/Applications/Editor)")
        self.assertRaises(ValueError, fix.separate, self.expected, 0)
        self.admin.assert_called_once_with(fix.DISK, "unmount", "disk5s1")
        def swap(*args):
            self.rows[0]["IORegistryEntryID"] += 55
            return self.drop(*args)
        self.admin.reset_mock()
        self.admin.side_effect = swap
        self.assertRaises(ValueError, fix.separate, self.expected, 0)
        self.admin.assert_called_once_with(fix.DISK, "unmount", "disk5s1")

    def test_confirmed_spotlight_only(self):
        hold = result(1, "dissented by PID 58 (/System/Library/Frameworks/CoreServices.framework/"
                         "Versions/A/Frameworks/Metadata.framework/Versions/A/Support/mds)")
        check = Mock()
        with patch.object(fix, "spotlight_pid", side_effect=[30, 59]):
            self.admin.return_value = hold
            self.assertRaises(ValueError, fix.release, "disk2", check, self.expected[1])
            check.assert_not_called()
            self.admin.assert_called_once()
        self.admin.reset_mock()
        self.admin.side_effect = [hold, result(), result(), result(1), result()]
        with patch.object(fix, "spotlight_pid", side_effect=[30, 58, None, 62, 62, 61]):
            self.assertRaises(ValueError, fix.release, "disk2", check, self.expected[1])
        check.assert_called_once()
        self.assertEqual(self.admin.call_args_list, [
            call(fix.DISK, "unmount", "disk2"),
            call(fix.LAUNCH, "kill", "SIGTERM", fix.MDS + ".index"),
            call(fix.LAUNCH, "kill", "SIGTERM", fix.MDS),
            call(fix.DISK, "unmount", "disk2"),
            call(fix.LAUNCH, "kickstart", fix.MDS)])

    def test_wait_for_both_original_processes_without_signalling_or_polling_after_exit(self):
        polls = {30: 0, 58: 0}

        def check(pid, signal):
            self.assertEqual(signal, 0)
            polls[pid] += 1
            if polls[pid] >= {30: 75, 58: 4}[pid]:
                raise ProcessLookupError
            if pid == 30:
                raise PermissionError

        self.probe.side_effect = check
        fix.wait_for_release((30, 58))
        self.assertEqual(polls, {30: 75, 58: 4})
        self.assertRaises(ValueError, fix.wait_for_release, (30, 30))
        self.probe.side_effect = PermissionError
        with patch.object(fix.time, "monotonic", side_effect=[0, 5]):
            self.assertRaisesRegex(ValueError, "still releasing", fix.wait_for_release, (30, 58))
        self.admin.assert_not_called()

    def test_only_verified_visible_usb_may_use_plain_umount(self):
        hold = result(1, "dissented by PID 58 (/System/Library/Frameworks/CoreServices.framework/"
                         "Versions/A/Frameworks/Metadata.framework/Versions/A/Support/mds)")
        self.usb.update(Internal=False, BusProtocol="USB", FilesystemType="msdos")
        for changed in (None, "hidden", "replacement", "internal", "other-fs", "busy", "reinserted", "removed"):
            with self.subTest(changed=changed), patch.object(fix, "spotlight_pid",
                    side_effect=lambda job: 58 if job == fix.MDS else 30):
                self.top = 1 if changed == "hidden" else 0
                item = self.usb
                if changed == "replacement":
                    item = item | {"DeviceNode": "/dev/disk6s1"}
                if changed == "internal":
                    item = item | {"Internal": True}
                if changed == "other-fs":
                    item = item | {"FilesystemType": "apfs"}
                self.registry.return_value = self.rows
                if changed == "reinserted":
                    self.registry.return_value = [self.rows[0] | {"IORegistryEntryID": 9}, self.rows[1]]
                if changed == "removed":
                    self.registry.return_value = self.rows[:1]
                self.admin.reset_mock()
                self.admin.side_effect = [hold, result(), result(), result(int(changed == "busy"))]
                if changed is None:
                    fix.release("disk5s1", lambda: item, self.expected[1])
                else:
                    self.assertRaises(ValueError, fix.release, "disk5s1", lambda: item, self.expected[1])
                self.assertEqual(self.admin.call_args_list[3:],
                                 [call("/sbin/umount", "/dev/disk5s1")] if changed in (None, "busy") else [])
