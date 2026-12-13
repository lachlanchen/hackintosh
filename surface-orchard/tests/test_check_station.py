import io
import sys
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_station as check
import orchard_setup

PORT = {"IOObjectClass": "IOEthernetInterface", "BSD Name": "en7", "IORegistryEntryID": 456}
CTRL = {"IOObjectClass": "MarvellW8897Controller", "IOPCIPrimaryMatch": "0x2b3811ab",
        "CFBundleIdentifier": "brainworks.driver.MarvellW8897", "IORegistryEntryID": 123,
        "IORegistryEntryChildren": [PORT]}
INFRA = {"IOObjectClass": "OrchardInfra", "IOInterfaceName": "en7", "IORegistryEntryID": 789}
NATIVE = dict(CTRL, OrchardNativeController=True, OrchardNativePort=True, MarvellFirmwareBands=3,
              IOLinkStatus=3, IORegistryEntryChildren=[
                  dict(PORT, IOObjectClass="OrchardPort", OrchardStationReady=True, IOInterfaceType=6), INFRA])


class StationTests(unittest.TestCase):
    @patch("check_station.subprocess.check_output")
    def test_one_default_interface_only(self, read):
        for output in (b"", b"interface: en1 \ninterface: en1\n", b"interface: en5?\n",
                       b"interface: en1\ninterface: utun3\n", b"interface: \nen1\n"):
            read.return_value = output
            self.assertIsNone(check.default_port())
        read.return_value = b"   route to: default\n  interface: en1\n      flags: UP\n"
        self.assertEqual(check.default_port(), b"en1")
        read.side_effect = OSError()
        self.assertIsNone(check.default_port())

    @patch("check_station.observe")
    @patch("check_station.registry")
    def test_inactive_or_legacy_never_tests_traffic(self, registry, observe):
        with patch("sys.stdout",new=io.StringIO()):
            for status in (None,False,1,2,0,-1,3.0,"3",0x100000003):
                registry.return_value = [dict(NATIVE,IOLinkStatus=status)]
                self.assertEqual(check.connection(https=True),77)
            registry.return_value = [dict(CTRL,IOLinkStatus=3)]
            self.assertEqual(check.connection(https=True),77)
            observe.assert_not_called()

    @patch("check_station.default_port")
    @patch("check_station.ipv4",return_value="192.0.2.2")
    @patch("check_station.registry",return_value=[NATIVE])
    @patch("check_airdrop.report",return_value=dict(marvell_build="native-binding-trial",native_gate="matching"))
    @patch("check_airdrop.registry",return_value=[NATIVE])
    @patch("check_station.subprocess.run")
    def test_link_without_traffic(self, run, nodes, report, registry, address, route):
        with patch("sys.stdout",new=io.StringIO()) as output:
            run.return_value.returncode = 0
            self.assertEqual(orchard_setup.main(["wifi-link"]),0)
            self.assertEqual(run.call_count,2)
            self.assertEqual(run.call_args.args[0][1:], ["en7","--link"])
            self.assertNotIn("192.0.2",output.getvalue())
            route.assert_not_called()
            address.return_value = None
            self.assertEqual(check.connection(),77)
            address.return_value = "192.0.2.2"
            for other in (dict(NATIVE,IOLinkStatus=1),dict(NATIVE,IORegistryEntryID=999)):
                for stage in range(3):
                    nodes.side_effect = [[NATIVE]]*stage + [[other]]
                    run.reset_mock()
                    self.assertEqual(check.connection(),77)
                    self.assertEqual(run.call_count,stage)
            nodes.side_effect = None
            run.return_value.returncode = 77
            self.assertEqual(check.connection(),77)

    @patch("check_station.default_port")
    @patch("check_station.ipv4",return_value="192.0.2.2")
    @patch("check_station.registry",return_value=[NATIVE])
    @patch("check_station.observe",return_value=0)
    @patch("check_station.subprocess.run")
    def test_bound_transfer_checks_route_and_link(self, run, observe, registry, address, route):
        with patch("sys.stdout",new=io.StringIO()) as output:
            run.return_value.returncode = 0
            for ports,calls,code in (([None],0,77),([b"en1",b"en7"],1,77),
                                     ([b"en1",b"en1",None],2,77),([b"en1"]*3,2,0)):
                route.side_effect = ports
                run.reset_mock()
                self.assertEqual(orchard_setup.main(["wifi-link","--https"]),code)
                self.assertEqual(run.call_count,calls)
            self.assertEqual(run.call_args.args[0][1:],["en7"])
            self.assertEqual(run.call_args.kwargs["input"],b"192.0.2.2\n")
            self.assertNotIn("192.0.2",output.getvalue())
            route.side_effect = None
            route.return_value = b"en1"
            for stage in (1,2,3):
                registry.side_effect = [[NATIVE]]*stage + [[dict(NATIVE,IOLinkStatus=1)]]
                run.reset_mock()
                self.assertEqual(check.connection(https=True),77)
                self.assertEqual(run.call_count,stage-1)

    @patch("check_station.registry")
    def test_require_both_ids(self, registry):
        registry.return_value = [CTRL]
        self.assertEqual(check.station(), ("en7", (123, 456), "IOEthernetInterface"))
        for bad in (False, -1, 0, "123", 456):
            registry.return_value = [CTRL | {"IORegistryEntryID": bad}]
            self.assertIsNone(check.station())
        registry.return_value = [CTRL | {"IORegistryEntryChildren": [PORT, {"BSD Name": "en7"}]}]
        self.assertIsNone(check.station())

    @patch("check_station.subprocess.check_output")
    def test_no_auto_assigned_or_non_unicast(self, read):
        for text in ("", "not an address", "0.0.0.0", "169.254.1.2", "127.1.2.3", "224.0.0.1",
                     "255.255.255.255", "fe80::1", "192.0.2.2\n192.0.2.3"):
            read.return_value = text.encode()
            self.assertIsNone(check.ipv4("en7"))
        read.return_value = b"192.0.2.2\n"
        self.assertEqual(str(check.ipv4("en7")), "192.0.2.2")

    @patch("check_station.subprocess.run")
    @patch("check_station.ipv4", return_value="192.0.2.2")
    @patch("check_station.registry")
    def test_recheck_across_build_and_request(self, registry, addr, run):
        other = CTRL | {"IORegistryEntryID": 789}
        with patch("sys.stdout", new=io.StringIO()) as log:
            run.return_value.returncode = 0
            for snapshots, calls, code in (([[]], 0, 77), ([[CTRL], [other]], 1, 77),
                                           ([[CTRL], [CTRL], [other]], 2, 77), ([[CTRL]] * 3, 2, 0)):
                registry.side_effect = snapshots
                run.reset_mock()
                self.assertEqual(check.verify(), code)
                self.assertEqual(run.call_count, calls)
            self.assertEqual(run.call_args.args[0][1:], ["en7"])
            self.assertEqual(run.call_args.kwargs["input"], b"192.0.2.2\n")
            self.assertNotIn("192.0.2.2", log.getvalue())
            registry.side_effect = None
            registry.return_value = [CTRL]
            run.return_value.returncode = 77
            self.assertEqual(check.verify(), 77)
            run.return_value.returncode = 0
            addr.side_effect = ["192.0.2.2", "192.0.2.2", "192.0.2.3"]
            self.assertEqual(check.verify(), 77)
            run.reset_mock()
            addr.side_effect = [None]
            self.assertEqual(check.verify(), 77)
            run.assert_not_called()
