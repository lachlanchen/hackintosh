from pathlib import Path
import sys
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import boot_imports as boot
import stage_battery_core as battery


class BootImportTests(unittest.TestCase):
    def test_boot_collection_only_exact_version_owner_and_coverage(self):
        def line(name, owner, version="24.6.0"):
            return f"\t\t{name} in {boot.KERNEL}: {owner} ({version})"
        expected = {"_read": "com.apple.kpi.iokit", "_time": "com.apple.kpi.mach"}
        required, declared = set(expected), set(expected.values())
        a, b = (line(n, owner) for n, owner in expected.items())
        text = f"For arch x86_64:\n{a}\n{b}\n"
        self.assertEqual(boot.check(text, required, declared), expected)
        for bad in (a, b, text+a, text+line("_extra", expected["_time"]), text.replace("24.6.0", "24.6.1"),
                    text.replace("BootKernel", "SystemKernel"), text.replace(str(boot.KERNEL), "/tmp/Boot.kc"),
                    text.replace("kpi.mach", "kpi.private"), text.replace("kpi.iokit", "kpi.libkern")):
            with self.assertRaises(ValueError):
                boot.check(bad, required, declared)
        with self.assertRaises(ValueError):
            boot.check("", set(), declared)

    def test_resolver_blocks_other_systems_or_empty_symbol_lists(self):
        with patch.object(boot.subprocess, "check_output") as run, patch.object(boot, "digest") as digest:
            for build, fingerprint in (("future",boot.KERNEL_HASH), ("24G720","different")):
                run.return_value = build
                digest.return_value = fingerprint
                with self.assertRaisesRegex(ValueError, "24G720"):
                    boot.resolve(Path("missing.kext"))
                run.assert_called_with(["/usr/bin/sw_vers", "-buildVersion"], text=True, timeout=10)
            for bad in ("", "\n", " invalid symbol"):
                run.return_value = bad
                with self.assertRaisesRegex(ValueError, "symbol"):
                    boot.nm(Path("missing"), "-uj")

    def test_reserved_names_can_only_be_reused_in_unchanged_hid_slots(self):
        first = 0x2500
        expected = {first+(299+i)*8: f"__ZN11IOHIDDevice22_RESERVEDIOHIDDevice{12+i}Ev" for i in range(6)}
        def image(bindings):
            instance = Mock()
            instance.table.return_value = (first, range(328))
            instance.bindings.return_value = bindings
            instance.names = {n:{f"slot{n}"} for n in range(328)}
            return instance

        kernel = image({})
        kernel.family_names.side_effect = lambda slot: {"__ZN11IOHIDDevice"+battery.HID_METHODS[slot-299]}
        base, candidate = image(expected), image(expected)
        self.assertEqual(battery.reserved_buttons(base, candidate, kernel), set(expected.values()))
        for changed in (expected | {0: next(iter(expected.values()))},
                        expected | {first+8:"different"}, expected | {first+299*8:"wrong"}):
            with self.assertRaises(ValueError):
                battery.reserved_buttons(base, image(changed), kernel)
        kernel.family_names.side_effect = lambda slot: {"different"}
        with self.assertRaisesRegex(ValueError, "slot 299"):
            battery.reserved_buttons(base, candidate, kernel)
