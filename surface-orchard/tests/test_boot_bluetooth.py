"""Installer tests use disposable files. No launchd, sudo or Bluetooth requests."""
from hashlib import sha256
from pathlib import Path
import plistlib
import stat
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

import boot_bluetooth as boot


class BluetoothBootTests(unittest.TestCase):
    def test_no_restart_or_extra_arguments(self):
        self.assertEqual(plistlib.loads(boot.job()), {
            "Label": boot.LABEL, "ProgramArguments":[str(boot.HELPER)], "ExitTimeOut":20,
            "RunAtLoad":True, "LaunchOnlyOnce":True})

    def test_requires_reciprocal_host_and_power(self):
        state = ("boot", None, True, SimpleNamespace(running=True, pid=18, failed=False))
        with (patch.object(boot, "sample", return_value=state),
              patch.object(boot.bluetooth_health, "check", return_value=True),
              patch.object(boot.os.path, "lexists", return_value=False),
              patch.object(boot, "registry", return_value=[]),
              patch.object(boot, "legacy_label", return_value="legacy-compatible") as label,
              patch.object(boot, "port_identity", return_value=(2, 3)),
              patch.object(boot, "powered_controller", return_value=None) as power):
            self.assertRaises(ValueError, boot.confirmed)
            power.assert_not_called()
            label.return_value = "host-compatible"
            self.assertRaises(ValueError, boot.confirmed)
            power.return_value = 4
            self.assertEqual(boot.confirmed(), ("boot", state[-1], (2, 3), 4))
            state[-1].failed = True
            self.assertRaises(ValueError, boot.confirmed)

    def test_install_refusal_cleanup_and_rollback(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            source, dest, job = root/"boot-bluetooth", root/"program", root/"test.plist"
            source.write_bytes(b"reviewed")
            lstat = Path.lstat

            def metadata(path):
                st = lstat(path)
                mode = stat.S_IFDIR | 0o755 if stat.S_ISDIR(st.st_mode) else st.st_mode
                return SimpleNamespace(st_uid=0, st_gid=0, st_mode=mode, st_nlink=st.st_nlink)

            def admin(cmd, *args):
                target = args[-1]
                self.assertEqual(target.parent, root)
                if cmd == "/usr/bin/install":
                    target.write_bytes(args[-2].read_bytes())
                    target.chmod(int(args[-3], 8))
                elif cmd == "/bin/mv":
                    if target.exists():
                        self.assertEqual((target, args[0]), (dest, "-f"))
                    else:
                        self.assertEqual(args[0], "-n")
                    args[-2].rename(target)
                else:
                    self.assertEqual(cmd, "/bin/rm")
                    target.unlink()

            with (patch.object(boot, "HELPER", dest), patch.object(boot, "JOB", job),
                  patch.object(boot, "PIN", sha256(source.read_bytes()).hexdigest()),
                  patch.object(boot, "confirmed", side_effect=["present","changed"]) as confirmed,
                  patch.object(boot, "admin", side_effect=admin), patch.object(boot.subprocess, "run"),
                  patch.object(Path, "lstat", metadata), patch.object(boot.os, "getuid", return_value=501),
                  patch.object(boot.os, "geteuid", return_value=501)):
                self.assertRaisesRegex(ValueError, "changed", boot.run, "enable", source)
                self.assertEqual(set(root.iterdir()), {source})
                confirmed.side_effect = None
                boot.run("enable", source)
                boot.run("check")
                self.assertRaises(ValueError, boot.run, "enable", source)
                with (patch.object(boot, "FIRST", sha256(b"old").hexdigest()),
                      patch("boot_power.admin", side_effect=admin)):
                    dest.write_bytes(b"old")
                    confirmed.side_effect = ["present", "changed"]
                    self.assertRaisesRegex(ValueError, "changed", boot.run, "upgrade", source)
                    self.assertEqual(dest.read_bytes(), b"old")
                    confirmed.side_effect = None
                    boot.run("upgrade", source)
                    boot.run("check")
                    backup = root/"boot-bluetooth-v1"
                    self.assertEqual(backup.read_bytes(), b"old")
                    backup.write_bytes(b"unknown")
                    self.assertRaises(ValueError, boot.run, "restore")
                    boot.run("check")
                    backup.write_bytes(b"old")
                    boot.run("restore")
                    self.assertEqual(dest.read_bytes(), b"old")
                    boot.run("upgrade", source)
                    backup.unlink()
                job.write_bytes(b"other")
                self.assertRaises(ValueError, boot.run, "rollback")
                self.assertTrue(dest.exists())
                job.write_bytes(boot.job())
                boot.run("rollback")
                self.assertEqual(set(root.iterdir()), {source})
