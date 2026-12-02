from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).parents[1] / "tools"))
from wireless_status import report


class WirelessStatusTests(unittest.TestCase):
    def test_global_awdl_is_not_marvell(self):
        r = report([{"IORegistryEntryChildren": [{"BSD Name": "awdl0"}]}], [], ["awdl0"])
        self.assertTrue(r["awdl0_on_system"])
        self.assertFalse(r["awdl0_in_marvell_registry_subtree"])
        self.assertFalse(r["airdrop_transfer_tested"])

    def test_exact_combo_and_actual_attachment(self):
        dev = {"vendor-id": (0x11ab).to_bytes(4, "little"), "device-id": (0x2b38).to_bytes(4, "little"),
               "IORegistryEntryChildren": [{"IOObjectClass": "MarvellW8897Controller",
                                            "MarvellBringupStage": "bar-map-failed"}]}
        r = report([dev], [{"idVendor": 0x1286, "idProduct": 0x204c}], [])
        self.assertTrue(r["experimental_driver_attached"])
        self.assertTrue(r["marvell_bt_usb_visible"])
        self.assertEqual(r["bringup_stage"], ["bar-map-failed"])
        self.assertFalse(r["airdrop_transfer_tested"])

    def test_shallow_attachment_uses_only_its_own_detail_and_usb_client(self):
        child = {"IOObjectClass": "MarvellW8897Controller", "IORegistryEntryID": 9}
        pci = [{"vendor-id": (0x11ab).to_bytes(4, "little"), "device-id": (0x2b38).to_bytes(4, "little"),
                "IORegistryEntryChildren": [child]}]
        details = [{"IORegistryEntryID": n, "MarvellBringupStage": stage}
                   for n, stage in [(8, "unrelated"), (9, "unsupported")]]
        other = {"idVendor": 1, "idProduct": 2,
                 "IORegistryEntryChildren": [{"IORegistryEntryName": "bluetoothd"}]}
        bt = {"idVendor": 0x1286, "idProduct": 0x204c}
        r = report(pci, [bt, other], [], details)
        self.assertEqual(r["bringup_stage"], ["unsupported"])
        self.assertFalse(r["bluetoothd_opened_marvell"])
        bt["IORegistryEntryChildren"] = other["IORegistryEntryChildren"]
        self.assertTrue(report(pci, [bt], [], details)["bluetoothd_opened_marvell"])
