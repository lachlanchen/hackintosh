from copy import deepcopy
from pathlib import Path
import plistlib
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_setup
import review_typecover as cover


class CoverReview(unittest.TestCase):
    def test_only_two_overrides(self):
        old = {cover.COVER: ["original"]*323, "Touchscreen": ["one", "two"]}
        for i, (parent, name) in cover.SLOTS.items():
            old[cover.COVER][i] = parent+name
        clean = deepcopy(old)
        patched = deepcopy(old)
        for i, (_, name) in cover.SLOTS.items():
            patched[cover.COVER][i] = "__ZN30"+cover.COVER+name
        cover.compare(old, clean, patched)
        for group in (clean, patched):
            for key, pos in (("Touchscreen", 1), (cover.COVER, 0), (cover.COVER, 253), (cover.COVER, 322)):
                original = group[key][pos]
                group[key][pos] = "changed"
                with self.assertRaises(ValueError):
                    cover.compare(old, clean, patched)
                group[key][pos] = original
        self.assertEqual(clean, old)

    def test_private_variant_retains_every_other_component(self):
        row = dict(Enabled=True, Arch="x86_64", BundlePath=cover.PLUGIN, PlistPath=cover.INFO,
                   ExecutablePath=cover.EXE, MinKernel="", MaxKernel="")
        entries = [dict(BundlePath=f"Driver{i}.kext") for i in range(11)] + [row]
        entries.extend([dict(BundlePath="MarvellW8897Kext.kext"), dict(BundlePath="OrchardFrontVideo.kext")])
        data = dict(Kernel=dict(Add=entries), DeviceProperties={"station": b"marker"})
        result = plistlib.loads(cover.variant(plistlib.dumps(data)))
        expected = deepcopy(data)
        expected["Kernel"]["Add"][11].update(BundlePath=cover.BUNDLE, MinKernel="24.6.0", MaxKernel="24.6.0")
        self.assertEqual(result, expected)
        for key, bad in (("BundlePath", cover.PLUGIN.upper()), ("Enabled", 1), ("Enabled", False),
                         ("Arch", "Any"), ("ExecutablePath", ""), ("PlistPath", "wrong"),
                         ("MinKernel", "23"), ("MaxKernel", "25")):
            value = deepcopy(data)
            value["Kernel"]["Add"][11][key] = bad
            with self.assertRaises(ValueError):
                cover.variant(plistlib.dumps(value))
        for name in (cover.PLUGIN, cover.PLUGIN.upper(), cover.BUNDLE.lower()):
            value = deepcopy(data)
            value["Kernel"]["Add"].append(dict(BundlePath=name))
            with self.assertRaises(ValueError):
                cover.variant(plistlib.dumps(value))

    def test_rehearsal_is_explicit(self):
        with patch.object(cover, "review", return_value=0) as review:
            self.assertEqual(orchard_setup.main(["review-typing", "build/typecover.123456"]), 0)
            review.assert_called_once_with(Path("build/typecover.123456").absolute())
        for wrong in (Path("other"), Path("/Volumes/ESP"), Path("build/typecover.bad").absolute()):
            with self.assertRaises(ValueError):
                cover.review_binary(wrong, Path())
