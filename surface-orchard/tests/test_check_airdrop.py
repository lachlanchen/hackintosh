import json
import sys
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import check_airdrop as check
import trial_devices as trial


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
        port = {"IOObjectClass":"OrchardPort", "BSD Name":"en6", "OrchardStationReady":True,
                "IOInterfaceType":6}
        station = {"IOObjectClass":"OrchardInfra", "IOInterfaceName":"en6"}
        ctrl = dict(IOObjectClass="MarvellW8897Controller",IOPCIPrimaryMatch="0x2b3811ab",
                    CFBundleIdentifier="brainworks.driver.MarvellW8897",OrchardNativePort=True,
                    OrchardNativeController=True,IORegistryEntryChildren=[port,station])
        self.assertEqual(check.interface([ctrl]),"en6")
        self.assertTrue(trial.completed("attach",[ctrl]))
        self.assertFalse(trial.completed("start",[ctrl]))
        ctrl["MarvellFirmwareBands"]=3
        self.assertTrue(trial.completed("start",[ctrl]))
        for nodes in ([ctrl,ctrl],[ctrl|dict(OrchardStationStopped=True)],[ctrl|dict(OrchardNoticeError=1)]):
            self.assertIsNone(check.interface(nodes))
            with self.assertRaises(ValueError):
                trial.completed("start",nodes)
        for children in ([port,station|dict(IOInterfaceName="en1")],
                         [port|dict(OrchardStationReady=1),station],
                         [port|dict(IOObjectClass="IOEthernetInterface"),station]):
            nodes = [ctrl|dict(IORegistryEntryChildren=children)]
            self.assertIsNone(check.interface(nodes))
            self.assertFalse(trial.completed("start",nodes))
        for bad in (dict(OrchardNativePort=1),dict(OrchardNativeController=False),
                    dict(IORegistryEntryChildren=[port]),dict(IORegistryEntryChildren=[port,station,station])):
            self.assertIsNone(check.interface([ctrl|bad]))

    @patch("check_airdrop.registry", return_value=[])
    @patch("check_airdrop.subprocess.run")
    def test_dont_fall_back_to_any_network(self, run, registry):
        self.assertEqual(check.observe(),77)
        run.assert_not_called()

    def test_peer_must_belong_to_exact_controller(self):
        en = {"IOObjectClass": "IOEthernetInterface", "BSD Name": "en5"}
        peer = {"IOObjectClass": "IO80211VirtualInterface", "IOBSDName": "awdl0"}
        ctrl = dict(IOObjectClass="MarvellW8897Controller", IOPCIPrimaryMatch="0x2b3811ab",
                    CFBundleIdentifier="brainworks.driver.MarvellW8897")

        def valid(*other):
            return check.peer_on_radio([dict(ctrl, IORegistryEntryChildren=[en, *other])])

        self.assertTrue(valid(peer))
        self.assertTrue(valid({"IORegistryEntryChildren": [peer]}))
        self.assertFalse(valid())
        self.assertFalse(valid(peer, peer))
        self.assertFalse(valid(peer | {"BSD Name": "en1"}))
        self.assertFalse(valid(peer | {"IOObjectClass": "IOEthernetInterface"}))
        self.assertFalse(valid(peer | {"IOObjectClass": "other"}))
        self.assertFalse(valid(peer, {"IORegistryEntryChildren": None}))
        self.assertFalse(valid({"IORegistryEntryName": "awdl0"}))

    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.check_output")
    def test_bluetooth_needs_connected_and_powered(self, profile, registry):
        hci = {"BluetoothTransportConnected": True, "Built-In": True}
        for controllers in ([], [hci, hci], [hci | {"Built-In": 1}],
                            [hci | {"BluetoothTransportConnected": False}]):
            registry.return_value = controllers
            self.assertFalse(check.bluetooth_ready())
        profile.assert_not_called()
        registry.return_value = [hci]
        profile.return_value = b"bad"
        self.assertFalse(check.bluetooth_ready())
        for power, transport, expected in (("attrib_on", "USB", True), ("attrib_off", "USB", False),
                                           ("attrib_on", "UART", False)):
            info = {"controller_state": power, "controller_transport": transport}
            profile.return_value = json.dumps({"SPBluetoothDataType": [{"controller_properties": info}]})
            self.assertIs(check.bluetooth_ready(), expected)

    @patch("check_airdrop.bluetooth_ready")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_system_peer_alone_cannot_pass(self, run, registry, bluetooth):
        en = {"IOObjectClass": "IOEthernetInterface", "BSD Name": "en5"}
        peer = {"IOObjectClass": "IO80211VirtualInterface", "BSD Name": "awdl0"}
        ctrl = dict(IOObjectClass="MarvellW8897Controller", IOPCIPrimaryMatch="0x2b3811ab",
                    CFBundleIdentifier="brainworks.driver.MarvellW8897")
        run.return_value.returncode = 0
        for present, power, code in ((False, True, 77), (True, False, 77), (True, True, 0)):
            registry.return_value = [dict(ctrl, IORegistryEntryChildren=[en, peer] if present else [en])]
            bluetooth.return_value = power
            self.assertEqual(check.observe(), code)
        run.return_value.returncode = 77
        self.assertEqual(check.observe(), 77)
