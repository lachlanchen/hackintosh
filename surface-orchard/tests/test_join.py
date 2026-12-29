"""The Join upgrade must keep the working Wake boot reachable."""
from pathlib import Path
import unittest
from unittest.mock import Mock, patch

import join_startup as install
import stage_join as join
from stage_daily import fingerprint


class Join(unittest.TestCase):
    def test_only_two_executables_can_change(self):
        radio, gpu = join.review.WIFI_BIN, join.review.GPU_BIN
        original = {str(i): "1" * 64 for i in range(390)}
        original.update({radio: join.wake.RADIO, gpu: join.wake.POWER_SETTLE[1]})
        expected = original | {radio: join.RADIO, gpu: join.POWER_LIMITS[1]}
        with patch.object(join.mesh, "WAKE_TREE", fingerprint(original)), \
                patch.object(join.mesh, "JOIN_TREE", fingerprint(expected)):
            self.assertEqual(join.project(original, expected[radio], expected[gpu]), expected)
            for base, wifi, board in ((original, original[radio], expected[gpu]),
                                      (original, expected[radio], original[gpu]),
                                      (original | {"2": "3"*64}, expected[radio], expected[gpu])):
                self.assertRaises(ValueError, join.project, base, wifi, board)
        self.assertEqual(original[radio], join.wake.RADIO)
        self.assertRaises(ValueError, join.helper, "../request-peer")

    def test_upgrade_reverts_each_partial_change_but_never_reloads(self):
        for fault in ("before", "power", "bluetooth", "menu", "verify", "after", None):
            with self.subTest(fault=fault):
                calls = []

                def stage(name):
                    def record(*args, **kwargs):
                        calls.append(name)
                        if name == fault:
                            raise ValueError(name)
                    return record

                def guard():
                    stage("after" if calls else "before")()

                first, second = Mock(), Mock()
                first.run.side_effect = stage("power")
                second.run.side_effect = stage("bluetooth")
                jobs = ((first, "", None), (second, "", None))
                with (patch.object(install, "JOBS", jobs), patch.object(install, "ready", stage("verify")),
                      patch.object(install, "menu_state", return_value=(install.defaults.WAKE_MENU, None)),
                      patch.object(install.menu, "install", side_effect=stage("menu")) as change,
                      patch.object(install, "restore") as restore):
                    args = ({first: "one", second: "two"}, "new", guard)
                    if fault:
                        self.assertRaisesRegex(ValueError, fault, install.replace, *args)
                        self.assertEqual(restore.call_count, int(fault != "before"))
                    else:
                        install.replace(*args)
                        restore.assert_not_called()
                        self.assertEqual(calls, ["before", "power", "bluetooth", "menu", "verify", "after"])
                    if "menu" in calls:
                        change.assert_called_once_with("new", restart=False)

    def test_restore_validates_all_backups_before_touching_the_menu(self):
        prior = Path("prior")
        with (patch.object(install, "menu_state", return_value=(install.defaults.JOIN_MENU, prior)),
              patch.object(install.menu, "verify", return_value=b"archive"),
              patch.object(install.defaults, "WAKE_MENU", install.sha256(b"archive").hexdigest()),
              patch.object(install, "digest", return_value="new"),
              patch.object(install.wake, "installed"),
              patch.object(install.station, "signed"),
              patch.object(install.power, "verify", side_effect=[None, ValueError("changed")]),
              patch.object(install.menu, "install") as menu,
              patch.object(install.bt, "run") as bt,
              patch.object(install.power, "run") as power):
            self.assertRaisesRegex(ValueError, "changed", install.restore)
            menu.assert_not_called()
            power.assert_not_called()
            bt.assert_not_called()

    def test_restore_most_recent_version_or_stop(self):
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as tmp:
            helper = Path(tmp)/"boot-power"
            helper.write_bytes(b"v3")
            pin = install.sha256(b"v3").hexdigest()
            backup = helper.with_name("boot-power-v3")
            helper.with_name("boot-power-v2").write_bytes(b"v2")
            args = (helper, "boot-power", ("v1", "v2", pin))
            self.assertEqual(install.power.prior(*args, "upgrade"), (backup, pin))
            backup.symlink_to("missing")
            self.assertEqual(install.power.prior(*args, "restore"), (backup, pin))
            self.assertRaises(ValueError, install.power.verify,
                              backup, pin, 0o755)
