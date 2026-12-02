import importlib.util
import json
from pathlib import Path
import plistlib
import tempfile
import unittest
from unittest.mock import patch


spec = importlib.util.spec_from_file_location("audit", Path(__file__).parents[1] / "tools/audit_hardware.py")
audit = importlib.util.module_from_spec(spec)
spec.loader.exec_module(audit)


class HardwareAuditTests(unittest.TestCase):
    def test_nested_devices_are_found(self):
        device = {"vendor-id": bytes.fromhex("ab110000"), "device-id": bytes.fromhex("382b0000"),
                  "IORegistryEntryName": "PXSX", "serial-number": "SECRET"}
        tree = [{"IORegistryEntryChildren": [device]}]
        with patch.object(audit, "run", return_value=plistlib.dumps(tree)):
            result = audit.pci_devices()
        self.assertEqual(result[0]["vendor-id"], "0x11ab")
        self.assertEqual(result[0]["device-id"], "0x2b38")
        self.assertNotIn("SECRET", json.dumps(result))

    def test_usb_identity_not_serial(self):
        device = {"idVendor": 0x1286, "idProduct": 0x204c, "bDeviceClass": 0,
                  "USB Serial Number": "SECRET"}
        with patch.object(audit, "registry", return_value=[device, {"idVendor": 5}]):
            result = audit.usb_devices()
        self.assertEqual(len(result), 1)
        self.assertNotIn("SECRET", json.dumps(result))

    def test_boot_allowlist_excludes_identity_and_nvram(self):
        config = {"PlatformInfo": {"Generic": {"SystemSerialNumber": "SECRET"}},
                  "NVRAM": {"Add": {"password": "SECRET"}},
                  "ACPI": {"Add": [{"Enabled": True, "Path": "SSDT-RMDGPU.aml"},
                                   {"Enabled": False, "Path": "unused.aml"}]},
                  "DeviceProperties": {"Add": {"PciRoot(0x0)/Pci(0x2,0x0)":
                                       {"disable-external-gpu": b"\x01\x00\x00\x00"}}}}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "config.plist"
            path.write_bytes(plistlib.dumps(config))
            result = audit.boot_config(path)
        self.assertEqual(result["enabled_acpi"], ["SSDT-RMDGPU.aml"])
        self.assertNotIn("SECRET", str(result))


if __name__ == "__main__":
    unittest.main()
