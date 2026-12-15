from hashlib import sha256
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import normal_station as install
import undo_station as undo


def put(root, path, blob):
    dest = root/path
    dest.parent.mkdir(parents=True, exist_ok=True)
    dest.write_bytes(blob)
    return sha256(blob).hexdigest()


class Recovery(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        base = Path(temp.name).resolve()
        self.esp, self.kit = base/"esp", base/"rescue"
        self.cfg = self.esp/"EFI/OC/config.plist"
        self.proposal = base/"proposed"
        self.proposal.write_bytes(b"new")
        self.cfg.parent.mkdir(parents=True)
        self.cfg.write_bytes(b"old")
        loaders = {p: put(self.esp, p, b"loader") for p in install.LOADERS}
        drivers = {p: put(self.esp, p, b"old-driver") for p in undo.FALLBACK}
        kit = {undo.BACKUP: put(self.kit, undo.BACKUP, b"old"),
               "radio-rollback.json": put(self.kit, "radio-rollback.json", json.dumps({"loaders": loaders}).encode())}
        pins = patch.multiple(undo, BEFORE=kit[undo.BACKUP], AFTER=sha256(b"new").hexdigest(),
                              KIT=kit, FALLBACK=drivers)
        pins.start()
        self.addCleanup(pins.stop)

    def switch(self, guard, identity=lambda: None, flush=lambda: None):
        with patch.object(install, "inventory_check"):
            install.switch(self.esp, self.kit, self.proposal, {}, {}, guard, identity, flush)

    def test_roundtrip_and_repeat(self):
        self.switch(lambda: None)
        self.assertEqual(undo.state(self.esp, self.kit), "station")
        for missing in (False, True):
            if missing:
                self.cfg.unlink()
                self.assertEqual(undo.state(self.esp, self.kit), "missing")
            undo.restore(self.esp, self.kit, install.replace_config)
            undo.restore(self.esp, self.kit, self.fail)
            self.assertEqual(self.cfg.read_bytes(), b"old")

    def test_never_overwrite_unknown_or_redirected_configuration(self):
        self.cfg.write_bytes(b"unrelated")
        with self.assertRaises(ValueError):
            undo.restore(self.esp, self.kit, self.fail)
        self.cfg.unlink()
        self.cfg.symlink_to(self.proposal)
        with self.assertRaises(ValueError):
            undo.restore(self.esp, self.kit, self.fail)

    def test_each_rollback_input_is_required_before_switch(self):
        for root, names in ((self.kit, undo.KIT), (self.esp, undo.FALLBACK), (self.esp, install.LOADERS)):
            for name in names:
                path = root/name
                blob = path.read_bytes()
                path.write_bytes(b"changed")
                with self.assertRaises(ValueError):
                    self.switch(self.fail)
                path.write_bytes(blob)
                self.assertEqual(self.cfg.read_bytes(), b"old")

    def test_link_or_power_failure_before_and_after_activation(self):
        for responses in ([ValueError("AC")], [None, ValueError("join")]):
            with self.assertRaises(ValueError):
                self.switch(Mock(side_effect=responses))
            self.assertEqual(self.cfg.read_bytes(), b"old")
        with self.assertRaises(OSError):
            self.switch(lambda: None, flush=Mock(side_effect=[None, OSError("flush"), None]))
        self.assertEqual(self.cfg.read_bytes(), b"old")

    def test_replaced_device_is_not_an_automatic_rollback_target(self):
        with self.assertRaisesRegex(ValueError, "different"):
            self.switch(lambda: None, identity=Mock(side_effect=ValueError("different device")))
        self.assertEqual(self.cfg.read_bytes(), b"new")

    def test_install_requires_explicit_confirmation(self):
        with self.assertRaisesRegex(ValueError, "confirmation"):
            install.run("install", self.esp, None)

    def test_mount_guard_rejects_readonly_writes_and_other_internal_disks(self):
        detail = dict(Content="EFI", FilesystemType="msdos", BusProtocol="PCI-Express",
                      DeviceIdentifier="disk0s1", DiskUUID="unique", WritableVolume=False, FreeSpace=36000000)
        pin = dict(partuuid="UNIQUE")
        with patch.object(install, "mounted", return_value=detail) as mount:
            install.mount_guard(self.esp, detail, pin, False)
            with self.assertRaises(ValueError):
                install.mount_guard(self.esp, detail, pin, True)
            for change in (dict(DiskUUID="other"), dict(DeviceIdentifier="disk1s1"), dict(BusProtocol="USB"),
                           dict(WritableVolume=True), dict(Content="Basic Data"), dict(FilesystemType="apfs")):
                mount.return_value = detail | change
                with self.assertRaises(ValueError):
                    install.mount_guard(self.esp, detail, pin, False)

    def test_partial_alias_and_unrelated_files_are_not_treated_as_staged(self):
        root = self.esp/"EFI/OC"
        front = install.inventory(root)
        others = {"previous"+str(i): put(root, "previous"+str(i), b"backup") for i in range(11)}
        aliases = {"Kexts/"+name+"/binary": sha256(b"new-driver").hexdigest() for name in install.NAMES.values()}
        with patch.object(install, "OTHER", install.fingerprint(others)), \
             patch.object(install, "LOADERS", {p: install.digest(self.esp/p) for p in install.LOADERS}), \
             patch.object(install, "signature"):
            install.inventory_check(self.esp, front, aliases)
            with self.assertRaises(ValueError):
                install.inventory_check(self.esp, front, aliases, complete=True)
            for name in aliases:
                put(root, name, b"wrong")
                with self.assertRaises(ValueError):
                    install.inventory_check(self.esp, front, aliases)
                put(root, name, b"new-driver")
            install.inventory_check(self.esp, front, aliases, complete=True)
            put(root, "previous0", b"changed")
            with self.assertRaises(ValueError):
                install.inventory_check(self.esp, front, aliases, complete=True)

    def test_normal_kit_and_dispatch_pins(self):
        base = install.ROOT/"radio"
        prefix = (base/"start-normal.sh").read_bytes()
        legacy = (base/install.SCRIPT).read_bytes()
        original = install.compose(legacy, (base/"start-native.sh").read_bytes())
        self.assertEqual(sha256(prefix + original).hexdigest(), install.NORMAL_SCRIPT)
        self.assertEqual(install.digest(install.ROOT/"tools"/install.HELPER), install.UNDO_PIN)


if __name__ == "__main__":
    unittest.main()
