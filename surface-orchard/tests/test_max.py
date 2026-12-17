import io
from contextlib import ExitStack, redirect_stdout
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import stage_max as target
from stage_front_id import Trial


class MaxShortcut(unittest.TestCase):
    def setUp(self):
        self.stack = stack = ExitStack()
        self.addCleanup(stack.close)
        self.usb = usb = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
        self.entry = usb/"max.cfg"
        (usb/"audit.cfg").write_bytes(target.audit.AUDIT.shortcut)
        (usb/"work.cfg").write_bytes(target.work.WORK.shortcut)
        stack.enter_context(redirect_stdout(io.StringIO()))
        for module, method, result in (
            (target.lease, "platform", None), (target.audit, "checked_helpers", None),
            (target.lease.old, "detected_paths", (usb, usb/"other")),
            (target.lease, "verify_inputs", (None, {}, None, None)),
            (target.work, "check_jobs", 0), (target.subprocess, "run", None),
            (target, "report", {"ac_power": True}), (target, "route_present", True),
        ):
            stack.enter_context(patch.object(module, method, return_value=result))
        self.volume = stack.enter_context(patch.object(target.lease.base, "mounted_identity", return_value=1))

    def test_only_add_the_known_loader(self):
        with patch.object(target, "targets") as review:
            target.main(True)
            self.assertEqual(review.call_count, 2)
            target.main(False)
            with self.assertRaisesRegex(ValueError, "Existing entry"):
                target.main(True)
        self.assertEqual(self.entry.read_bytes(), Trial("audit", "", "").shortcut)
        self.assertIn(b"  "+target.DIRECT.replace(b"\n  boot\nfi", b"\n    boot\n  fi"),
                      target.audit.AUDIT.shortcut)
        self.assertEqual((self.usb/"audit.cfg").read_bytes(), target.audit.AUDIT.shortcut)
        self.assertEqual((self.usb/"work.cfg").read_bytes(), target.work.WORK.shortcut)
        self.assertEqual(len(target.shortcuts(self.usb)), 3)

    def test_changed_inputs_or_mount_leave_no_entry(self):
        with self.assertRaises((OSError, ValueError)):
            target.main(True)
        with patch.object(target, "targets"):
            self.volume.side_effect = [1, 2]
            with self.assertRaisesRegex(ValueError, "changed"):
                target.main(True)
        self.assertFalse(self.entry.exists())

    def test_foreign_shortcut_is_never_repaired(self):
        self.entry.write_bytes(b"other")
        with patch.object(target, "targets"):
            for write in (True, False):
                with self.assertRaises(ValueError):
                    target.main(write)
        self.assertEqual(self.entry.read_bytes(), b"other")
        self.entry.unlink()
        self.entry.symlink_to(self.usb/"audit.cfg")
        with self.assertRaises(ValueError):
            target.shortcuts(self.usb)
