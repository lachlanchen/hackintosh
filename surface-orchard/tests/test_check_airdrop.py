import sys
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import check_airdrop as check


class AirDropTests(unittest.TestCase):
    def test_only_a_unique_marvell_child(self):
        en = {"IOObjectClass":"IOEthernetInterface", "BSD Name":"en5"}
        controller = {"IOObjectClass":"MarvellW8897Controller", "IOPCIPrimaryMatch":"0x2b3811ab",
                      "CFBundleIdentifier":"brainworks.driver.MarvellW8897", "IORegistryEntryChildren":[en]}
        self.assertEqual(check.interface([controller]), "en5")
        for bad in (None, [], [{}], [controller,controller], [controller|{"IOPCIPrimaryMatch":"other"}]):
            self.assertIsNone(check.interface(bad))
        for children in ([], None, [en,en], [en|{"BSD Name":"awdl0"}], [en|{"IOObjectClass":"unrelated"}]):
            self.assertIsNone(check.interface([controller|{"IORegistryEntryChildren":children}]))

    def test_native_port_needs_the_matching_station(self):
        port = {"IOObjectClass":"OrchardPort", "BSD Name":"en6"}
        station = {"IOObjectClass":"OrchardInfra"}
        ctrl = dict(IOObjectClass="MarvellW8897Controller",IOPCIPrimaryMatch="0x2b3811ab",
                    CFBundleIdentifier="brainworks.driver.MarvellW8897",OrchardNativePort=True,
                    OrchardNativeController=True,IORegistryEntryChildren=[port,station])
        self.assertEqual(check.interface([ctrl]),"en6")
        for bad in (dict(OrchardNativePort=1),dict(OrchardNativeController=False),
                    dict(IORegistryEntryChildren=[port]),dict(IORegistryEntryChildren=[port,station,station])):
            self.assertIsNone(check.interface([ctrl|bad]))

    @patch("check_airdrop.registry", return_value=[])
    @patch("check_airdrop.subprocess.run")
    def test_dont_fall_back_to_any_network(self, run, registry):
        self.assertEqual(check.observe(),77)
        run.assert_not_called()
