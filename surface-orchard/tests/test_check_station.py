import io
import struct
import subprocess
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
    def test_station_gateway_is_scoped_and_must_not_change(self, read):
        route = b"  gateway: 192.0.2.1\n  interface: en7\n"
        row = b"? (192.0.2.1) at (incomplete) on en7 ifscope [ethernet]\n"
        self.assertFalse(check.unresolved_gateway("en7\n"))
        read.assert_not_called()
        read.side_effect = [route, row, route]
        self.assertTrue(check.unresolved_gateway("en7"))
        self.assertEqual(read.call_args_list[0].args[0][-3:], ("-ifscope", "en7", "default"))
        self.assertEqual(read.call_args_list[1].args[0][-3:], ("-i", "en7", "192.0.2.1"))
        for values in ([route.replace(b"en7", b"en1")], [route + route],
                       [route, row, route.replace(b".1", b".2")],
                       [route, row.replace(b"en7", b"en1")], [route, row + row],
                       [route, row.replace(b"(incomplete)", b"01:02:03:04:05:06")],
                       [route, subprocess.TimeoutExpired("arp", 3)], [OSError()]):
            read.side_effect = values
            self.assertFalse(check.unresolved_gateway("en7"))

    @patch("check_station.unresolved_gateway", return_value=True)
    @patch("check_station.default_port", return_value=b"en1")
    @patch("check_station.ipv4", return_value="192.0.2.2")
    @patch("check_station.registry", return_value=[NATIVE])
    @patch("check_station.observe", return_value=0)
    @patch("check_station.subprocess.run")
    def test_https_failure_reports_incomplete_arp_without_identifiers(self, run, observe, registry,
                                                                     address, route, gateway):
        run.return_value.returncode = 1
        with patch("sys.stdout", new=io.StringIO()) as output:
            self.assertEqual(check.connection(https=True), 77)
        gateway.assert_called_once_with("en7")
        self.assertIn("gateway ARP entry is incomplete", output.getvalue())
        self.assertNotIn("192.0.2", output.getvalue())

    @patch("check_station.time.sleep")
    @patch("check_station.ipv4", return_value="private-address")
    @patch("check_station.station_sample")
    def test_watch_menu_join_is_one_fresh_attempt(self, sample, address, sleep):
        port = check.port_identity([NATIVE])
        def state(selected=2, submitted=2, connected=2, step="readback", rc=0, *, link=False, gate=1):
            counts = (30, 1, 1, 1, 0, selected, submitted, connected, step, rc)
            return ((gate, "binding-12", port), counts, port if link else None,
                    dict(OrchardScanTotals=struct.pack("<9I", 1, 4, 0, 0, 7, 6, 5, 5, 4)))
        active = state(3, 3, 3, "associated", link=True)
        def watch(*observations, result=77):
            sample.side_effect = observations
            with patch("sys.stdout", new_callable=io.StringIO) as output:
                self.assertEqual(check.watch_join(), result)
            self.assertNotIn("private-address", output.getvalue())
            return output.getvalue()
        watch(None)
        watch(state(3, 3, step="pending"))
        sleep.assert_not_called()
        self.assertIn("No new selection", watch(state(), state(link=True)))
        with patch("check_continuity.hotspot_timeout", return_value=True) as timeout:
            self.assertIn("Bluetooth LE before Wi-Fi authentication", watch(state(), state()))
            self.assertNotIn("Bluetooth LE", watch(state(), state(3, 3, step="rejected", rc=1)))
            self.assertNotIn("Bluetooth LE", watch(state(), state(4)))
            timeout.assert_called_once()
        self.assertIn("expired", watch(state(), state(3, step="stale", rc=1)))
        self.assertIn("password error", watch(state(), state(3, 3, step="rejected", rc=1)))
        self.assertIn("No completed join", watch(state(), state(3, 3, step="readback")))
        self.assertIn("no longer active", watch(state(), state(3, 3, 3)))
        self.assertIn("multiple selections", watch(state(), state(5, 4, 3)))
        self.assertIn("counters reset", watch(state(), state(1, 1, 1)))
        self.assertIn("Station changed", watch(state(), state(gate=2)))
        address.assert_not_called()
        self.assertIn("Link or request changed", watch(state(), active, state(4, 3, 3, link=True)))
        self.assertIn("usable IPv4", watch(state(), active, active, result=0))
        address.assert_called_with("en7")
        address.return_value = None
        self.assertIn("no usable IPv4", watch(state(), active, active))
        sleep.assert_called_with(60)

    @patch("check_station.watch_join", return_value=77)
    def test_watch_cli_never_requests_https(self, watch):
        self.assertEqual(orchard_setup.main(["wifi-link", "--watch"]), 77)
        with patch("sys.stdout", new_callable=io.StringIO):
            self.assertEqual(orchard_setup.main(["wifi-link", "--watch", "--sustain"]), 77)
        with patch("sys.stderr", new_callable=io.StringIO):
            self.assertRaises(SystemExit, orchard_setup.main, ["wifi-link", "--watch", "--https"])
        watch.assert_called_once_with()

    @patch("check_station.report")
    @patch("check_station.registry")
    def test_mapped_station_requires_complete_fusion_observation(self,registry,report):
        gate = dict(IOObjectClass="OrchardNativeGate",IORegistryEntryID=100,CFBundleIdentifier=check.WIFI,
                    OrchardNativeRevision="binding-18",OrchardNativeState="matching",
                    OrchardRadioMapState=check.RELEASED,IOPCIUseDeviceMapper=True)
        card = dict(NATIVE,IOPCIUseDeviceMapper=True,OrchardStationMapper="device-v1",
                    OrchardJoinTotals=struct.pack("<11I",2,20,2,2,2,0,5,1,1,15,0))
        registry.side_effect=lambda _,kind,d: [gate] if kind=="OrchardNativeGate" else [card]
        data = dict(fusion_trial="manual",fusion_next="measure-clock",fusion_station=123,
                    marvell_interface_published=True)
        report.return_value=data
        expected=check.linked_port([card])
        self.assertEqual(check.join_generation(expected),(100,"binding-18",2,1,1))
        for obj,change in ((gate,dict(OrchardRadioMapState="checking")),(gate,dict(OrchardClassMismatch="X")),
                           (card,dict(OrchardStationMapper="other")),(card,dict(IOPCIUseDeviceMapper=1)),
                           (data,dict(fusion_station=456)),(data,dict(fusion_trial="unconfirmed")),
                           (data,dict(fusion_next="start")),(data,dict(marvell_interface_published=False))):
            with patch.dict(obj,change):
                self.assertIsNone(check.join_generation(expected))

    @patch("check_station.registry")
    def test_join_fingerprint_tracks_the_record_not_an_en_number(self,registry):
        gate=dict(IOObjectClass="OrchardNativeGate",IORegistryEntryID=100,
                  CFBundleIdentifier="brainworks.driver.MarvellW8897",
                  OrchardNativeRevision="binding-11",OrchardNativeState="matching")
        expected=check.linked_port([NATIVE])
        def join(sent=1,connected=1,verified=2,failed=0):
            raw=struct.pack("<11I",2,20,2,2,verified,failed,5,sent,connected,15,0)
            return dict(NATIVE,OrchardJoinTotals=raw)
        def read(ctrl,g=gate):
            registry.side_effect=[[g],[ctrl]]
            return check.join_generation(expected)
        first=read(join())
        self.assertEqual(first,(100,"binding-11",2,1,1))
        self.assertNotEqual(first,read(join(2,2)))
        for ctrl in (NATIVE,join(1,0),join(2,2,1),join(2,2,1,1),dict(join(),IORegistryEntryID=101)):
            self.assertIsNone(read(ctrl))
        self.assertEqual(read(join(),gate|dict(OrchardNativeRevision="binding-12")),(100,"binding-12",2,1,1))
        for change in (dict(OrchardNativeRevision="binding-13"),dict(OrchardNativeState="waiting"),
                       dict(IORegistryEntryID=True),dict(OrchardClassMismatch="IOTest")):
            self.assertIsNone(read(join(),gate|change))

    @patch("check_station.time.sleep")
    @patch("check_station.time.monotonic",return_value=0)
    @patch("check_station.subprocess.run")
    @patch("check_station.observe",return_value=0)
    @patch("check_station.default_port",return_value=b"en1")
    @patch("check_station.join_generation")
    @patch("check_station.ipv4",return_value="test-address")
    @patch("check_station.registry",return_value=[NATIVE])
    def test_sustained_link_stops_on_changes(self,registry,addr,join,route,observe,run,clock,sleep):
        def test():
            run.reset_mock()
            return orchard_setup.main(["wifi-link","--https","--sustain"])
        with patch("sys.stdout",new=io.StringIO()) as log:
            self.assertEqual(check.connection(sustain=True),77)
            for port in (None,b"en7",b"other"):
                route.return_value=port
                self.assertEqual(test(),77)
            route.return_value=b"en1"
            join.return_value=None
            self.assertEqual(test(),77)
            run.assert_not_called()
            observe.assert_not_called()
            join.return_value=(123,)
            run.return_value.returncode=0
            original=check.linked_port([NATIVE])
            for changed in ((original,(124,),"test-address"),(original,(123,),"changed"),
                            (("en8",*original[1:]), (123,), "test-address")):
                self.assertEqual(check.connection(https=True,sustain=True,expected=changed),77)
            run.assert_not_called()
            self.assertEqual(test(),0)
            self.assertEqual(run.call_count,7)
            self.assertEqual([c.args[0] for c in sleep.call_args_list],[10,30,60,90,120])
            self.assertNotIn("test-address",log.getvalue())
            for step in range(1,13):
                join.side_effect=[(123,)]*step+[(124,)]
                self.assertEqual(test(),77)
                self.assertEqual(run.call_count,1+step//2)
            join.side_effect=None
            clock.side_effect=(0,0,21)
            self.assertEqual(test(),77)
            self.assertEqual(run.call_count,1)
            clock.side_effect=None
            run.side_effect=(None,subprocess.TimeoutExpired("probe",18))
            self.assertEqual(test(),77)
            self.assertEqual(run.call_count,2)

    @patch("check_station.time.sleep")
    @patch("check_station.time.monotonic", return_value=0)
    @patch("check_station.subprocess.run")
    @patch("check_station.observe", return_value=0)
    @patch("check_station.default_port", return_value=b"en7")
    @patch("check_station.join_generation", return_value=(100, "binding-12", 2, 1, 1))
    @patch("check_station.ipv4", return_value="test-address")
    @patch("check_station.registry", return_value=[NATIVE])
    def test_direct_boot_stays_on_the_station(self, registry, addr, join, route, observe, run, clock, sleep):
        original = check.linked_port([NATIVE])
        expected = original, join.return_value, addr.return_value
        run.return_value.returncode = 0

        def test():
            run.reset_mock()
            return check.connection(https=True, sustain=True, expected=expected, direct=True)

        with patch("sys.stdout", new=io.StringIO()) as log:
            self.assertEqual(check.connection(https=True, sustain=True, direct=True), 77)
            for other in (None, b"en1", b"en8", b"utun1"):
                route.return_value = other
                self.assertEqual(test(), 77)
                run.assert_not_called()
            observe.assert_not_called()
            route.return_value = b"en7"
            self.assertEqual(test(), 0)
            self.assertEqual(run.call_count, 7)
            self.assertEqual([x.args[0][-1] for x in run.call_args_list[1:]], ["en7"]*6)
            # Reverting to the backup route before or after any sample is a failure.
            for step in range(1, 13):
                route.side_effect = [b"en7"]*step + [b"en1"]
                self.assertEqual(test(), 77)
                self.assertEqual(run.call_count, 1 + step//2)
            route.side_effect = None
            join.return_value = (100, "binding-12", 2, 2, 2)
            self.assertEqual(test(), 77)
            run.assert_not_called()
            self.assertNotIn("test-address", log.getvalue())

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
