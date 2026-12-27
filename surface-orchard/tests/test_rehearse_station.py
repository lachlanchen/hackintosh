import os
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gp106_imports as gp
import rehearse_station as review


class Review(unittest.TestCase):
    def test_kit_requires_reviewed_projection(self):
        files = {name: "a"*64 for name in review.DRIVER_FILES}
        files.update({str(i): "b"*64 for i in range(391-len(files))})
        with patch.object(review, "PROJECTION", review.lease.base.fingerprint(files)):
            pins = review.kit_manifest(files)
            self.assertEqual(set(pins), set(review.DRIVER_FILES) | {"helpers/"+k for k in review.HELPERS})
            self.assertRaises(ValueError, review.kit_manifest, files | {"config.plist": "d"*64})
            self.assertRaises(ValueError, review.kit_manifest, files | {"OpenCore.efi": "e"*64})

    def test_review_kit_readback_and_no_replacement(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            source = parent / "source"
            for name in review.DRIVER_FILES:
                path = source / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(name.encode())
            config = {"Misc": {"Boot": {"ShowPicker": True, "Timeout": 5}},
                      "UEFI": {"Quirks": {"RequestBootVarRouting": True}}}
            (source / "config.plist").write_bytes(plistlib.dumps(config))
            clients = {name: parent / name for name in review.HELPERS}
            for name, path in clients.items():
                path.write_bytes(name.encode())
            files = review.lease.inventory(source)
            pins = files | {"helpers/"+k: review.digest(v) for k, v in clients.items()}

            def exclusive_rename(left, right, *, exclusive):
                self.assertTrue(exclusive)
                self.assertFalse(os.path.lexists(right))
                left.rename(right)

            with patch.object(review, "private_folder", return_value=parent), \
                    patch.object(review, "kit_manifest", return_value=pins), \
                    patch.object(review, "verify_menu"), \
                    patch.object(review, "exchange", side_effect=exclusive_rename) as move:
                final = parent / review.KIT
                reader = clients["request-power"]
                good = reader.read_bytes()
                reader.write_bytes(b"wrong client")
                self.assertRaises(ValueError, review.retain, source, clients, files)
                self.assertFalse(final.exists())
                reader.write_bytes(good)
                review.retain(source, clients, files)
                review.retain(source, clients, files)
                move.assert_called_once()
                self.assertEqual(review.lease.inventory(final), pins)
                loader = final / "OpenCore.efi"
                loader.write_bytes(b"unexpected")
                self.assertRaises(ValueError, review.check_kit, final, files)
                loader.unlink()
                helper = final / "helpers/request-power"
                helper.unlink()
                self.assertRaises(OSError, review.check_kit, final, files)
                helper.symlink_to(reader)
                self.assertRaises(ValueError, review.check_kit, final, files)
                helper.unlink()
                helper.write_bytes(good)
                helper.chmod(0o700)
                (final / "config.plist").write_bytes(b"changed")
                self.assertRaises(ValueError, review.retain, source, clients, files)
                move.assert_called_once()
                self.assertEqual((final / "config.plist").read_bytes(), b"changed")

    def test_only_two_executables(self):
        base = {str(i): "a"*64 for i in range(389)}
        base.update({review.WIFI_BIN: review.RELAY_BINARY, review.GPU_BIN: gp.POWER_STATE[1]})
        distinct = review.STATION_DIGEST
        with patch.object(review, "RELAY_TREE", review.lease.base.fingerprint(base)):
            expected = review.projection(base, distinct)
            self.assertEqual({k for k in base if expected[k] != base[k]}, {review.WIFI_BIN, review.GPU_BIN})
            self.assertEqual(expected[review.GPU_BIN], gp.POWER_FENCED[1])
            self.assertRaises(ValueError, review.projection, expected, distinct)
            self.assertRaises(ValueError, review.projection, base, review.RELAY_BINARY)
            self.assertRaises(ValueError, review.projection, base, "d"*64)
            self.assertRaises(ValueError, review.projection, base | {"5": "d"*64}, distinct)
            self.assertRaises(ValueError, review.projection, base | {"extra": distinct}, distinct)

    def test_independent_identical_builds(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(review, "ROOT", Path(tmp).resolve()):
            paths = [review.ROOT / "build" / path for path in ("one", "two")]
            name = "Kexts/Trial.kext"
            for path in paths:
                info = path / "Trial.kext/Contents"
                (info / "MacOS").mkdir(parents=True)
                (info / "Info.plist").write_bytes(b"original")
                (info / "MacOS/Trial").write_bytes(b"candidate")
            manifest = {"Kexts/" + k: v for k, v in review.lease.inventory(paths[0]).items()}
            file, digest = review.paired(paths, name, manifest)
            self.assertEqual(digest, review.digest(file))
            self.assertRaises(ValueError, review.paired, [paths[0]]*2, name, manifest)
            self.assertRaises(ValueError, review.paired, paths, name,
                              manifest | {name + "/Contents/Info.plist": "0"*64})
            copy = paths[1] / "Trial.kext/Contents/MacOS/Trial"
            copy.write_bytes(b"different")
            self.assertRaises(ValueError, review.paired, paths, name, manifest)
            copy.unlink()
            copy.hardlink_to(file)
            self.assertRaises(ValueError, review.paired, paths, name, manifest)
            copy.unlink()
            copy.symlink_to(file)
            self.assertRaises(ValueError, review.paired, paths, name, manifest)

    def test_old_power_profile_rejects_fenced_build(self):
        bundle = Path("OrchardGP106Qualification.kext")
        files = {"Contents/Info.plist": gp.POWER_FENCED[0],
                 "Contents/MacOS/OrchardGP106Qualification": gp.POWER_FENCED[1]}
        with tempfile.TemporaryDirectory() as tmp, patch.object(gp, "inventory", return_value=files):
            bundle = Path(tmp).resolve() / bundle
            bundle.mkdir()
            self.assertEqual(gp._reviewed(bundle, power_fenced=True)[0], files)
            self.assertRaises(ValueError, gp._reviewed, bundle, power_state=True)
            self.assertRaises(ValueError, gp._reviewed, bundle, power_fenced=True, power_state=True)
