import copy
from pathlib import Path
import sys
import unittest

root = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(root / "gpu"), str(root / "tools")]
from audio_status import report
from cuda_pascal import surface_endpoint
from stage_experiments import profiles
from stage_gpu_presence import power_profile, TABLE
from stage_gp106_identity import candidate as identity_profile, GPU, MARKER
from usb_orchard_suite import configurations, menu
from orchard_postboot import gpu_state
from gp106_aperture import configuration as aperture_config, NEW, OPT_IN


class ExperimentTests(unittest.TestCase):
    def test_exact_physical_pascal(self):
        port = {"IOObjectClass": "IOPCIDevice", "IORegistryEntryName": "RP05",
                "vendor-id": bytes.fromhex("86800000"), "pcidebug": "0:28:4(2:2)"}
        row = {"IOObjectClass": "IOPCIDevice", "vendor-id": bytes.fromhex("de100000"),
               "device-id": bytes.fromhex("201c0000"), "pcidebug": "2:0:0"}
        def below(*children):
            return port | {"IORegistryEntryChildren": [{"IOObjectClass": "IOPCI2PCIBridge",
                                                        "IORegistryEntryChildren": list(children)}]}
        self.assertEqual(surface_endpoint([below(row)])[0], b"0000:02:00.0")
        self.assertEqual(surface_endpoint([below(row | {"pcidebug":"10:27:1"})])[0], b"0000:0a:1b.1")
        for addr in ("no-bus", "0:32:0", "256:0:0", "2:0:8", None):
            address, state = surface_endpoint([below(row | {"pcidebug": addr})])
            self.assertIsNone(address)
            self.assertIn("already enumerated", state)
        self.assertIn("multiple", surface_endpoint([below(row,row)])[1])
        self.assertIn("presence unknown", surface_endpoint(
            [below({"IOObjectClass":"IOPCIDevice", "IORegistryEntryName":"GFX0"})])[1])
        self.assertIn("no PCI", surface_endpoint([below(), row])[1])  # unrelated identical GPU
        self.assertIn("unknown", surface_endpoint([below(row) | {"pcidebug": "0:29:4"}])[1])

    def test_experiments_are_independent(self):
        original = {"ACPI": {"Add": [{"Path":"SSDT-RMDGPU.aml","Enabled":True}]},
                    "Kernel":{"Add":[]}, "NVRAM":{"Add":{}},
                    "DeviceProperties":{"Add":{"PciRoot(0x0)/Pci(0x2,0x0)":{"disable-external-gpu":b"\1\0\0\0"}}},
                    "Misc":{"Boot":{},"Security":{}}}
        saved = copy.deepcopy(original)
        configs = profiles(original)
        self.assertEqual(saved, original)
        wifi, gpu = configs["wifi-names"], configs["gpu-visibility"]
        self.assertEqual(wifi["ACPI"], saved["ACPI"])
        self.assertEqual(wifi["DeviceProperties"], saved["DeviceProperties"])
        entry, = wifi["Kernel"]["Add"]
        self.assertEqual((entry["MinKernel"],entry["MaxKernel"]), ("24.6.0","24.6.0"))
        suite = configurations(original)
        self.assertEqual(suite["wifi"], wifi)
        self.assertEqual(suite["full"]["Kernel"]["Add"].pop(), entry)
        self.assertEqual(suite["full"], suite["gpu"])
        self.assertEqual(suite["gpu"], identity_profile(original, gpu))
        aperture = aperture_config(original)
        self.assertEqual(aperture["DeviceProperties"]["Add"][GPU], {OPT_IN:b"\1"})
        self.assertEqual(aperture["Misc"]["Boot"]["Timeout"], 5)
        self.assertTrue(aperture["Misc"]["Boot"]["ShowPicker"])
        self.assertEqual(aperture["Kernel"]["Add"][-1]["BundlePath"], NEW+".kext")
        for unchanged in (original, *suite.values()):
            self.assertFalse(any(e["BundlePath"] == NEW+".kext" for e in unchanged["Kernel"]["Add"]))
        self.assertEqual(original, saved)
        self.assertEqual(gpu["Kernel"], saved["Kernel"])
        self.assertFalse(gpu["ACPI"]["Add"][0]["Enabled"])
        for cfg in configs.values():
            self.assertFalse(cfg["Misc"]["Security"]["AllowSetDefault"])
            self.assertEqual(cfg["Misc"]["Boot"]["LauncherOption"], "Disabled")
        powered = power_profile(original, gpu)
        self.assertEqual(powered["ACPI"]["Add"].pop()["Path"], TABLE)
        self.assertEqual(powered, gpu)
        with self.assertRaises(ValueError):
            power_profile(original, wifi)
        modified = copy.deepcopy(gpu)
        modified["Misc"]["Security"]["AllowSetDefault"] = True
        with self.assertRaises(ValueError):
            power_profile(original, modified)
        identity = identity_profile(original, gpu)
        self.assertEqual(identity["DeviceProperties"]["Add"].pop(GPU), {MARKER: b"\x01"})
        experiment = identity["Kernel"]["Add"].pop()
        self.assertEqual((experiment["Arch"], experiment["MinKernel"], experiment["MaxKernel"]),
                         ("x86_64", "24.6.0", "24.6.0"))
        self.assertEqual(identity, gpu)
        for other in (original, wifi, power_profile(original, gpu), modified):
            with self.assertRaises(ValueError):
                identity_profile(original, other)
        owned = copy.deepcopy(original)
        owned["DeviceProperties"]["Add"][GPU.lower()] = {"untouched": b"x"}
        with self.assertRaises(ValueError):
            identity_profile(owned, profiles(owned)["gpu-visibility"])

    def test_remembered_link_is_not_working_audio(self):
        data = {"SPBluetoothDataType":[{"device_not_connected":[{"Private AirPods":{}}]}]}
        self.assertEqual(report(data)["airpods_named_disconnected"], 1)
        self.assertFalse(report(data)["bluetooth_default_output"])
        self.assertNotIn("Private", str(report(data)))

    def test_suite_grub_menu_requires_selection_and_has_recovery(self):
        cfg = menu().decode("ascii")
        self.assertIn("set timeout=-1\n", cfg)
        for name in ("full", "wifi", "gpu"):
            self.assertEqual(cfg.count(f"chainloader /SB2/orchard/{name}/OpenCore.efi"), 1)
        self.assertIn("configfile /boot/grub/grub.cfg", cfg)
        self.assertNotIn("save_env", cfg)

    def test_gpu_observer_requires_silicon_readback(self):
        node = {"OrchardIdentityState": "GP106-identified", "OrchardBoot0": 0x136000a1}
        self.assertEqual(gpu_state([node]), "GP106-identified")
        for nodes in ([], [node,node], [node | {"OrchardBoot0":0xffffffff}],
                      [{"OrchardIdentityState":"GP106-identified"}]):
            self.assertNotEqual(gpu_state(nodes), "GP106-identified")
