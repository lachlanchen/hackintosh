from contextlib import ExitStack, redirect_stdout
from copy import deepcopy
from hashlib import sha256
from io import StringIO
from pathlib import Path
import plistlib
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_setup
import review_normal_video as video
import review_normal_native as native
import undo_front


def configs():
    normal = {
        "Misc": {"Boot": {"LauncherOption": "Full", "ShowPicker": True, "Timeout": 5},
                 "Security": {"AllowSetDefault": True}},
        "UEFI": {"Quirks": {"RequestBootVarRouting": True}},
        "DeviceProperties": {"Add": {}}, "Kernel": {"Add": []},
    }
    usb = deepcopy(normal)
    usb["Misc"]["Boot"]["LauncherOption"] = "Disabled"
    usb["Misc"]["Security"]["AllowSetDefault"] = False
    return normal, usb


class ReviewTests(unittest.TestCase):
    def test_station_projection_keeps_normal_picker_and_aliases_only_two_drivers(self):
        normal, usb = configs()
        for cfg in (normal, usb):
            cfg["Kernel"]["Add"] = [dict(BundlePath=name, Comment="test") for name in native.NAMES]
        marked = deepcopy(usb)
        marked["DeviceProperties"]["Add"][native.WLAN] = {"orchard,native-wifi-trial": b"\1", native.START: b"\x0c"}
        marked["Kernel"]["Add"][0]["Comment"] = "station"
        out = plistlib.loads(native.projected(plistlib.dumps(normal), usb, marked))
        self.assertEqual([row["BundlePath"] for row in out["Kernel"]["Add"]], list(native.NAMES.values()))
        self.assertEqual(out["Misc"], normal["Misc"])
        self.assertEqual(out["DeviceProperties"]["Add"][native.WLAN],
                         {"orchard,native-wifi-trial": b"\1", native.NORMAL_START: b"\x0c"})
        self.assertNotIn(native.NORMAL_START, marked["DeviceProperties"]["Add"][native.WLAN])
        for keys, value in (
                (("DeviceProperties", "Add", native.WLAN, native.NORMAL_START), b"\x0c"),
                (("DeviceProperties", "Add", native.WLAN, native.START), b"\1"),
                (("DeviceProperties", "Add", native.WLAN, "orchard,native-wifi-ready"), b"\1"),
                (("Kernel", "Add", 1, "BundlePath"), "other.kext"),
                (("Kernel", "Add", 0, "ExecutablePath"), "other"),
                (("Misc", "Boot", "Timeout"), 0)):
            bad = deepcopy(marked)
            entry = bad
            for key in keys[:-1]:
                entry = entry[key]
            entry[keys[-1]] = value
            with self.assertRaises(ValueError):
                native.projected(plistlib.dumps(normal), usb, bad)

    def test_native_cli_only_accepts_rehearsal(self):
        with patch.object(video, "review") as run, patch.object(sys, "stderr", StringIO()):
            self.assertEqual(orchard_setup.main(["review-normal-native"]), 0)
            for arg in ("--install", "--restart", "/Volumes/EFI"):
                with self.assertRaises(SystemExit):
                    orchard_setup.main(["review-normal-native", arg])
            run.assert_called_once_with(with_station=True)

    def test_only_two_typed_policy_differences(self):
        normal, usb = configs()
        video.compare_policy(normal, usb)
        for path, key, change in (("Boot", "LauncherOption", "Full"), ("Boot", "Timeout", 0),
                                  ("Security", "AllowSetDefault", 0), ("Boot", "ShowPicker", 1)):
            bad = deepcopy(usb)
            bad["Misc"][path][key] = change
            with self.assertRaises(ValueError):
                video.compare_policy(normal, bad)
        for new in ("Kernel", "DeviceProperties", "ACPI", "NVRAM"):
            with self.assertRaises(ValueError):
                video.compare_policy(normal, usb | {new: {"changed": True}})

    def test_cli_has_no_target_or_install_mode(self):
        with patch.object(video, "review") as run, patch.object(sys, "stderr", StringIO()):
            self.assertEqual(orchard_setup.main(["review-normal-video"]), 0)
            for arg in ("--install", "--restart", "/Volumes/EFI"):
                with self.assertRaises(SystemExit):
                    orchard_setup.main(["review-normal-video", arg])
            run.assert_called_once_with()

    def test_source_change_is_not_followed(self):
        with tempfile.TemporaryDirectory() as td:
            f = Path(td).resolve()/"input"
            f.write_bytes(b"one")
            pin = video.digest(f)
            alias = f.with_name("alias")
            alias.symlink_to(f)
            with self.assertRaises(ValueError):
                video.checked_source(alias, pin)
            f.write_bytes(b"two")
            with self.assertRaises(ValueError):
                video.checked_source(f, pin)

    def test_private_reconstruction_and_failed_swap(self):
        with ExitStack() as stack:
            root = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
            private = root/"private"
            private.mkdir(mode=0o700)
            base, dual, live = private/"normal", private/"dual", root/"front"
            base.mkdir()
            (base/"EFI/OC").mkdir(parents=True)
            (dual/video.KEY).parent.mkdir(parents=True)
            (live/video.EXE).parent.mkdir(parents=True)
            (live/video.EXE).write_bytes(b"live")
            (dual/video.KEY).write_bytes(b"dual")
            normal, _ = configs()
            original = base/"normal-radio-bounded.plist"
            original.write_bytes(plistlib.dumps(normal))
            pin = video.digest(original)
            stack.enter_context(patch.object(undo_front, "NORMAL", pin))
            candidate = video.candidate(original.read_bytes())
            trial = plistlib.loads(candidate)
            trial["Misc"]["Boot"]["LauncherOption"] = "Disabled"
            trial["Misc"]["Security"]["AllowSetDefault"] = False
            (dual/"config.plist").write_bytes(plistlib.dumps(trial))
            loaders = {}
            for file in video.LOADERS:
                target = base/file
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(file.encode())
                loaders[file] = video.digest(target)
            (dual/"OpenCore.efi").write_bytes((base/"EFI/OC/OpenCore.efi").read_bytes())
            for i in range(382):
                for folder in (base/"EFI/OC", dual):
                    (folder/str(i)).write_bytes(b"pinned")
            files = video.inventory(dual)
            live_hash = video.digest(live/video.EXE)
            dual_files = files | {"config.plist": sha256(candidate).hexdigest()}
            summary = {"baseline": {"output": "recorded", "exit_code": 1},
                       "no_additional_validation_errors": True}
            stack.enter_context(patch.multiple(
                video, ROOT=root, BASE=base, LIVE_BUNDLE=live, DUAL=SimpleNamespace(profile=dual),
                LOADERS=loaders, NORMAL=pin, VALIDATOR=original, VALIDATOR_SHA=pin,
                VIDEO_TREE=video.fingerprint(files), DUAL_SHA=files[video.KEY], LIVE=live_hash,
                COLOR=video.fingerprint(dual_files), FRONT=video.fingerprint(dual_files | {video.KEY:live_hash}),
                FINDINGS=sha256(b"recorded").hexdigest()))
            stack.enter_context(patch.object(video, "signature"))
            stack.enter_context(patch.object(video, "validate_pair", return_value=summary))
            if not private.stat().st_uid:
                stack.enter_context(patch.object(video,"checked_workspace",return_value=private))
            stack.enter_context(redirect_stdout(StringIO()))
            before = video.inventory(root)
            video.review()
            self.assertEqual(video.inventory(root), before)
            with patch("update_front_scene.os.replace", side_effect=OSError("interrupted")):
                with self.assertRaisesRegex(OSError, "interrupted"):
                    video.review()
            self.assertEqual(video.inventory(root), before)
            summary["baseline"]["output"] = "different"
            with self.assertRaisesRegex(ValueError, "validator"):
                video.review()
            self.assertEqual(video.inventory(root), before)
            self.assertEqual(set(private.iterdir()), {base, dual})
