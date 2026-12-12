from hashlib import sha256
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import camera_framing as framing


def profile(*rows):
    head = struct.pack("<11I", 5, 0, 1, 0, 2015, 7, 5, 15, 58, 11, len(rows))
    return head + b"".join(struct.pack("<82I", *r) for r in rows) + b"NANA"


def inspect(blob):
    return framing.dimensions(blob, sha256(blob).hexdigest())


def boot(**changes):
    camera = {"scene_build": framing.NATIVE[1], "front_scene": framing.SCENE_ATTACHED,
              "driver_status": "stream stopped", "front_field": "wide", "rear_pattern": "idle",
              "rear_id": "idle"}
    if changes.get("scene_build") == framing.DUAL_VIDEO:
        del camera["rear_pattern"], camera["rear_id"]
        camera["rear_capture"] = "idle"
    return {"macos_build": "24G720", "ac_power": True, "legacy_camera_kext_loaded": False,
            "boot_session": "this-boot", "front_camera_trial": camera | changes}


class FramingTests(unittest.TestCase):
    def test_only_standalone_vga(self):
        a = [0] * 82
        a[2:4] = a[44:46] = (640, 480)
        a[14:16] = (2592, 1944)
        a[34:36] = (2542, 1922)
        b = a.copy()
        b[34:36] = (2550, 1938)
        other = b.copy()
        other[0:2] = (1920, 1080)
        self.assertEqual(inspect(profile(a, b, other)), ((2592, 1944), {(2542, 1922): 1, (2550, 1938): 1}))
        for invalid in (profile(other), profile(a)[:-4], profile(a)[:44]+b"NANA", profile(), b""):
            with self.assertRaises(ValueError):
                inspect(invalid)
        with self.assertRaises(ValueError):
            framing.dimensions(profile(a), sha256(profile(b)).hexdigest())
        for offset, value in ((14, 600), (34, 9999), (44, 720)):
            wrong = a.copy()
            wrong[offset] = value
            with self.assertRaises(ValueError):
                inspect(profile(a, wrong))

    def test_no_old_binning_or_ambiguous_status(self):
        original = boot(scene_build="continuous video trial", front_field="standard")
        self.assertEqual(framing.allowed(original, "standard"), "standard")
        for field in ("wide", "full"):
            with self.assertRaises(ValueError):
                framing.allowed(original, field)
        for data in (boot(driver_status="idle"), boot(driver_status="stream shutdown unconfirmed"),
                     boot(rear_pattern="rear shutdown unconfirmed"), boot(driver_status="streaming"),
                     boot(scene_build="unknown"), boot(front_field="standard"), boot() | {"ac_power": False},
                     boot() | {"macos_build": "new"}, boot() | {"legacy_camera_kext_loaded": True}):
            with self.assertRaises(ValueError):
                framing.allowed(data, "full")
        for build in framing.NATIVE:
            self.assertEqual(framing.allowed(boot(scene_build=build), "full"), "wide")

    @patch("normal_camera_warmup.verify_field_setup")
    @patch("camera_framing.registry", return_value=[])
    @patch("camera_framing.subprocess.run")
    @patch("camera_framing.report")
    def test_pinned_selector_only_and_confirm_readback(self, report, run, registry, verify):
        from normal_camera_warmup import FIELD_DIR
        registry.return_value = [{}]
        with self.assertRaises(ValueError):
            framing.select(boot(), "full")
        run.assert_not_called()
        registry.return_value = []
        run.return_value.returncode = 0
        run.return_value.stdout = "full\n"
        after = boot(front_field="full")
        for result in (boot(), after | {"boot_session": "different"}, boot(scene_build="unexpected")):
            report.return_value = result
            with self.assertRaises(ValueError):
                framing.select(boot(), "full")
        report.return_value = after
        self.assertEqual(framing.select(boot(), "full"), 0)
        verify.assert_called_with()
        self.assertEqual(run.call_args.args[0], ["/usr/bin/sudo", "-n", "--", str(FIELD_DIR/"front-field"), "full"])
