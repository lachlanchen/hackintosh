from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import gp106_imports as gp
import rehearse_station as review


class Review(unittest.TestCase):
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
