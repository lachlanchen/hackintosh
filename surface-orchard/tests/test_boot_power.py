"""Test the pre-login installer without launching a helper or running sudo."""
from hashlib import sha256
from pathlib import Path
import plistlib
import stat
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import boot_power as power


class BootPowerTest(unittest.TestCase):
    def test_job_cannot_restart_or_run_the_inspector(self):
        self.assertEqual(plistlib.loads(power.job()), {
            "Label": power.LABEL, "ProgramArguments": [str(power.HELPER)],
            "RunAtLoad": True, "LaunchOnlyOnce": True})

    def test_refuse_changes_in_content_permissions_owner_and_links(self):
        data = b"approved"
        expected = dict(st_mode=stat.S_IFREG | 0o755, st_uid=0, st_gid=0, st_nlink=1)
        pin = sha256(data).hexdigest()
        with patch.object(Path, "lstat") as info, patch.object(Path, "read_bytes", return_value=data):
            info.return_value = SimpleNamespace(**expected)
            power.verify(power.HELPER, pin, 0o755)
            self.assertRaises(ValueError, power.verify, power.HELPER, "other", 0o755)
            for delta in (dict(st_mode=stat.S_IFLNK | 0o755), dict(st_uid=501), dict(st_gid=20),
                          dict(st_mode=stat.S_IFREG | 0o775), dict(st_nlink=2)):
                info.return_value = SimpleNamespace(**(expected | delta))
                self.assertRaises(ValueError, power.verify, power.HELPER, pin, 0o755)

    def test_enable_check_and_rollback_are_nondestructive(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            source = root / "boot-power"
            source.write_bytes(b"reviewed")
            dest, job = root / "program", root / "job.plist"
            original = Path.lstat

            def metadata(path):
                entry = original(path)
                mode = entry.st_mode if not stat.S_ISDIR(entry.st_mode) else stat.S_IFDIR | 0o755
                return SimpleNamespace(st_uid=0, st_gid=0, st_mode=mode, st_nlink=entry.st_nlink)

            def fake_admin(command, *args):
                target = args[-1]
                self.assertTrue(target in (dest, job, root/"boot-power-v1", root/"boot-power-v2") or
                                (target.parent == root and target.name.startswith(".boot-power-")))
                if command == "/bin/mv":
                    args[-2].replace(target)
                    return
                if command == "/bin/rm":
                    target.unlink()
                    return
                self.assertEqual(command, "/usr/bin/install")
                target.write_bytes(args[-2].read_bytes())
                target.chmod(int(args[-3], 8))

            with (patch.object(power, "HELPER", dest), patch.object(power, "JOB", job),
                  patch.object(power, "PIN", sha256(source.read_bytes()).hexdigest()),
                  patch.object(power, "admin", side_effect=fake_admin),
                  patch.object(power, "inspect") as inspect,
                  patch.object(power.subprocess, "run"), patch.object(Path, "lstat", metadata),
                  patch.object(power.os, "getuid", return_value=501),
                  patch.object(power.os, "geteuid", return_value=501)):
                inspect.side_effect = ValueError("not ready")
                self.assertRaisesRegex(ValueError, "not ready", power.run, "enable", source)
                self.assertFalse(dest.exists() or job.exists())
                inspect.side_effect = None
                power.run("enable", source)
                self.assertRaises(ValueError, power.run, "enable", source)
                power.run("check")
                with patch.object(power, "FIRST", sha256(b"prior").hexdigest()):
                    dest.write_bytes(b"prior")
                    inspect.side_effect = ValueError("not ready")
                    self.assertRaisesRegex(ValueError, "not ready", power.run, "upgrade", source)
                    self.assertEqual(dest.read_bytes(), b"prior")
                    inspect.side_effect = None
                    power.run("upgrade", source)
                    power.run("check")
                    power.run("restore")
                    self.assertEqual(dest.read_bytes(), b"prior")
                    power.run("upgrade", source)
                    self.assertEqual((root/"boot-power-v1").read_bytes(), b"prior")
                with patch.object(power, "SECOND", sha256(b"second").hexdigest()):
                    dest.write_bytes(b"second")
                    power.run("upgrade", source)
                    backup = root/"boot-power-v2"
                    self.assertEqual(backup.read_bytes(), b"second")
                    backup.write_bytes(b"bad backup")
                    self.assertRaises(ValueError, power.run, "restore")
                    power.run("check")
                    backup.write_bytes(b"second")
                    power.run("restore")
                    self.assertEqual(dest.read_bytes(), b"second")
                    power.run("upgrade", source)
                    self.assertEqual((root/"boot-power-v1").read_bytes(), b"prior")
                job.write_bytes(b"changed")
                self.assertRaises(ValueError, power.run, "rollback")
                self.assertTrue(dest.exists() and job.exists())
                job.write_bytes(power.job())
                power.run("rollback")
                self.assertFalse(dest.exists() or job.exists())
