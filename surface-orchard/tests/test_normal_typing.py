from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import plistlib
import shutil
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import check_defaults as defaults
import daily_features
import normal_typing as normal
import undo_typing as undo


class SelectionTests(unittest.TestCase):
    def test_never_infer_an_upgrade_from_file_count_or_config_alone(self):
        files = {str(i): "ok" for i in range(406)}
        files["config.plist"] = undo.ACTIVE
        with patch.object(defaults, "GUARDED_TREE", defaults.fingerprint(files)):
            self.assertEqual(defaults.payload_state(files), "guarded")
            with patch.object(defaults, "inventory", return_value=files), patch.object(defaults, "checked_source"):
                self.assertRaises(ValueError, defaults.verify_payload, Path("/scratch"))
            for key in ("config.plist", "0", "new"):
                self.assertRaises(ValueError, defaults.payload_state, files | {key: "changed"})
        files["config.plist"] = undo.station.AFTER
        with patch.object(defaults, "INACTIVE_TREE", defaults.fingerprint(files)):
            self.assertEqual(defaults.payload_state(files), "inactive")

    def test_unconfirmed_install_stops_before_any_media_access(self):
        with patch.object(normal.work.cover, "checked_workspace") as access:
            self.assertRaises(ValueError, normal.run, "install", Path("/Volumes/ESP"))
            self.assertRaises(ValueError, normal.run, "other", Path("/Volumes/ESP"), confirmed=True)
            access.assert_not_called()

    def test_recheck_failure_uses_local_recovery_but_not_a_changed_disk(self):
        for lost_disk in (False, True):
            with self.subTest(lost_disk=lost_disk), patch.object(normal, "checked_payload",
                    side_effect=[({}, "inactive"), ({}, "guarded")]), patch.object(
                    undo, "state", side_effect=["stock", "guarded"]), patch.object(normal, "checked_source"), \
                    patch.object(normal.station, "replace_config") as write, patch.object(undo, "restore") as recover:
                esp, kit = Path("/example"), Path("/private/copy")
                identity = Mock(side_effect=ValueError("disk") if lost_disk else None)
                guard = Mock(side_effect=[None, ValueError("usb")])
                self.assertRaises(ValueError, normal.switch, esp, kit, kit/"draft", guard, identity, Mock())
                write.assert_called_once()
                if lost_disk:
                    recover.assert_not_called()
                else:
                    recover.assert_called_once_with(esp, kit, write)


@unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_DAILY") == "1", "needs the private daily and Work copies")
class DailyInputTests(unittest.TestCase):
    def setUp(self):
        private = normal.work.cover.checked_workspace()
        self.source = private/normal.daily_base.NAME
        normal.daily_base.verify(self.source)
        temporary = tempfile.TemporaryDirectory(dir=private)
        self.addCleanup(temporary.cleanup)
        self.temp = Path(temporary.name)
        oc = self.source/"EFI/OC"
        self.raw = (oc/"config.plist").read_bytes()
        self.original = normal.inventory(oc)
        self.files, self.encoded = normal.candidate(self.raw, self.original)

    def test_only_input_selection_changes_and_exactly_one_driver_per_kernel(self):
        old = plistlib.loads(self.raw)
        new = plistlib.loads(self.encoded)
        rows = new["Kernel"]["Add"]
        added = rows[11:14]
        for version, index in (("23.6.0", 0), ("24.5.99", 0), ("24.6.0", 1),
                               ("24.6.1", 2), ("25.0.0", 2)):
            def number(text):
                return tuple(map(int, text.split(".")))
            selected = [i for i, row in enumerate(added) if row["Enabled"]
                        and number(row["MinKernel"] or "0") <= number(version)
                        <= number(row["MaxKernel"] or "99")]
            self.assertEqual(selected, [index])
        for row, key in zip(added, (normal.OLDER, normal.work.HID, normal.STOCK)):
            self.assertEqual("Kexts/" + row["BundlePath"], key)
            for item in ("ExecutablePath", "PlistPath"):
                self.assertIn(key + "/" + row[item], self.files)
        rows[11:14] = old["Kernel"]["Add"][11:12]
        self.assertEqual(plistlib.dumps(old), plistlib.dumps(new))
        self.assertRaises(ValueError, normal.candidate, self.raw, self.original | {"new": "extra"})

    def test_private_switch_missing_config_and_rollback(self):
        esp = self.temp/"copy"
        shutil.copytree(self.source, esp, copy_function=shutil.copyfile)
        kit = self.temp/"kit"
        kit.mkdir()
        (kit/undo.BACKUP).write_bytes(self.raw)
        oc = esp/"EFI/OC"
        cfg = oc/"config.plist"
        draft = self.temp/"proposal"
        draft.write_bytes(self.encoded)
        guard = Mock()
        with patch.object(undo.station, "recovery", return_value={"loaders": defaults.LOADERS}):
            normal.stage(esp, self.source, guard)
            self.assertEqual(undo.state(esp, kit), "stock")
            normal.switch(esp, kit, draft, guard, guard, guard)
            self.assertEqual(undo.state(esp, kit), "guarded")
            with redirect_stdout(StringIO()):
                self.assertEqual(daily_features.audit(oc), 0)
            (kit/undo.BACKUP).write_bytes(b"wrong")
            self.assertRaises(ValueError, undo.restore, esp, kit, normal.station.replace_config)
            self.assertEqual(cfg.read_bytes(), self.encoded)
            (kit/undo.BACKUP).write_bytes(self.raw)
            cfg.write_bytes(b"unknown")
            self.assertRaises(ValueError, undo.restore, esp, kit, normal.station.replace_config)
            self.assertEqual(cfg.read_bytes(), b"unknown")
            cfg.unlink()
            undo.restore(esp, kit, normal.station.replace_config)
            self.assertEqual(cfg.read_bytes(), self.raw)
            self.assertEqual(defaults.checked_payload(esp)[1], "inactive")
            with patch.object(normal.work, "exchange") as publish:
                normal.stage(esp, self.source, guard)
                publish.assert_not_called()
                (oc/normal.OLDER/"Contents/Info.plist").write_bytes(b"broken")
                self.assertRaises(ValueError, normal.stage, esp, self.source, guard)
                publish.assert_not_called()
            self.assertEqual(undo.state(esp, kit), "stock")
            (oc/normal.STOCK/"Contents/Info.plist").write_bytes(b"broken")
            self.assertRaises(ValueError, undo.state, esp, kit)
