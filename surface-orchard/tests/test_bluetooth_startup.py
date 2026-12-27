from pathlib import Path
import plistlib
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import bluetooth_startup as bt


class Startup(unittest.TestCase):
    def test_composition_pins(self):
        d = bt.scripts()
        self.assertTrue(d[bt.COMBO_SCRIPT].endswith(d[bt.NORMAL_SCRIPT]))

    def test_installed_dispatch_does_not_imply_successful_boot(self):
        with patch.object(bt, "trusted", return_value=True), patch.object(bt, "radio_files") as files, \
             patch.object(bt, "radio_job", return_value=False) as job, patch.object(bt, "replace") as change, \
             patch.object(bt, "confirmed") as power:
            files.return_value = False
            with self.assertRaisesRegex(ValueError, "files are not verified"):
                bt.run("check")
            job.assert_not_called()
            files.return_value = True
            with self.assertRaisesRegex(ValueError, "this boot"):
                bt.run("check")
            job.return_value = True
            bt.run("check")
            change.assert_not_called()
            power.assert_not_called()

    def test_failed_verification_returns_to_original(self):
        installed = [bt.NORMAL_SCRIPT]

        def switch(source, name, new, old):
            self.assertEqual(name, bt.SCRIPT)
            self.assertEqual(installed[-1], old)
            self.assertEqual(source.read_bytes(), bt.scripts()[new])
            installed.append(new)

        with patch.multiple(bt, trusted=lambda _, pin: installed[-1] == pin,
                            radio_job=lambda: True, replace=switch), \
             patch.object(bt, "confirmed", side_effect=[("a", 1), ("a", 2)]):
            with self.assertRaisesRegex(ValueError, "controller changed"):
                bt.run("enable")
        self.assertEqual(installed, [bt.NORMAL_SCRIPT, bt.COMBO_SCRIPT, bt.NORMAL_SCRIPT])

    def test_rollback_without_hardware(self):
        installed = [bt.COMBO_SCRIPT]
        with patch.multiple(bt, trusted=lambda _, pin: pin == installed[-1],
                            radio_job=lambda: False, replace=lambda s, n, new, old: installed.append(new)), \
             patch.object(bt, "confirmed") as active:
            bt.run("rollback")
            active.assert_not_called()
        self.assertEqual(installed, [bt.COMBO_SCRIPT, bt.NORMAL_SCRIPT])


@unittest.skipUnless(sys.platform == "darwin", "Uses macOS plutil with synthetic PCI properties")
class Selector(unittest.TestCase):
    device = {"pcidebug": "1:0:0", "IOObjectClass": "IOPCIDevice", "orchard,native-wifi-trial": b"\1",
              **{k: v.to_bytes(4, "little") for k, v in {
                  "vendor-id": 0x11ab, "device-id": 0x2b38, "class-code": 0x020000,
                  "revision-id": 0, "subsystem-id": 0x45e, "subsystem-vendor-id": 7}.items()}}

    def simulate(self, state="missing", devices=None, build="24G720", model="MacBookPro16,3"):
        # No real registry, launchd, NVRAM, firmware or device access.
        prefix = (bt.ROOT / "radio/start-bluetooth.sh").read_text()
        prefix = prefix.replace("/usr/sbin/nvram", "test_nvram").replace("/usr/sbin/ioreg", "test_ioreg")
        prefix = prefix.replace("/usr/sbin/sysctl", "test_system")
        mock = r"""
test_system() { if [ "$2" = hw.model ]; then echo "$MODEL"; else echo "$BUILD"; fi; }
test_ioreg() { if [ "$1" = -a ]; then printf '%s' "$DEVICE"; fi; }
test_nvram() {
    if [ "$#" -eq 2 ]; then
        printf 'write %s %s\n' "$1" "$2"
        [ "$STATE" != fail ]
        return
    fi
    case "$STATE:$1" in
        first:bluetoothExternalDongleFailed|second:bluetoothInternalControllerInfo) return 0 ;;
        denied:*) echo "not permitted" >&2; return 1 ;;
        *) echo "nvram: Error getting variable - '$1': (iokit/common) data was not found" >&2; return 1 ;;
    esac
}
"""
        tree = plistlib.dumps([self.device] if devices is None else devices).decode()
        p = subprocess.run(["/bin/sh"], input=mock + prefix + "\necho dispatch\n", text=True,
                           capture_output=True, check=True, timeout=10,
                           env={"MODEL": model, "BUILD": build, "STATE": state, "DEVICE": tree})
        lines = p.stdout.splitlines()
        self.assertEqual(lines[-1], "dispatch")
        return lines[:-1]

    def test_missing_pair_and_nonfatal_failure(self):
        for state in ("missing", "fail"):
            self.assertEqual(self.simulate(state),
                ["write bluetoothExternalDongleFailed=%00 bluetoothInternalControllerInfo=" + "%00" * 14])

    def test_preserve_existing_or_unreadable(self):
        for state in ("first", "second", "denied"):
            self.assertEqual(self.simulate(state), [])

    def test_exact_machine_and_single_endpoint(self):
        self.assertEqual(self.simulate(build="24G721"), [])
        self.assertEqual(self.simulate(model="different"), [])
        for devices in ([], [self.device] * 2, [self.device | {"device-id": "OCsAAA=="}],
                        [self.device | {"orchard,native-wifi-trial": b"\0"}],
                        [self.device | {"subsystem-id": bytes(4)}]):
            self.assertEqual(self.simulate(devices=devices), [])
