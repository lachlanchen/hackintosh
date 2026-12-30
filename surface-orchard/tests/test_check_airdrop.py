import io
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import check_airdrop as check
import orchard_setup
import trial_devices as trial


class AirDropTests(unittest.TestCase):
    @patch("check_airdrop.sys.platform", "darwin")
    @patch("check_airdrop.socket.socket")
    @patch("check_airdrop.fcntl.ioctl")
    def test_functional_type_uses_the_exact_station_or_peer_name(self, ioctl, sock):
        sock.return_value.__enter__.return_value.fileno.return_value = 42
        for bad in (None, 1, "en", "en-1", "en0\0", "en"+"1"*14, "awdl00", "awdl2147483648"):
            self.assertIsNone(check.bsd_role(bad))
        sock.assert_not_called()
        wire = struct.Struct("<16sI12x")
        for port, role in (("en6", 2), ("en6", 3), ("awdl8", 4), ("en6", 0)):
            ioctl.return_value = wire.pack(port.encode(), role)
            self.assertEqual(check.bsd_role(port), role)
            ioctl.assert_called_with(42, 0xc02069ad, wire.pack(port.encode(), 0))
        for invalid in (None, b"", wire.pack(b"en7", 3), wire.pack(b"en6", 3)[1:],
                        wire.pack(b"en6", 3)+b"x"):
            ioctl.return_value = invalid
            self.assertIsNone(check.bsd_role("en6"))
        ioctl.side_effect = OSError()
        self.assertIsNone(check.bsd_role("en6"))

    @patch("check_airdrop.sys.platform", "darwin")
    @patch("check_airdrop.socket.socket")
    @patch("check_airdrop.fcntl.ioctl")
    def test_medium_is_a_summary_only_read_of_one_exact_port(self, ioctl, sock):
        sock.return_value.__enter__.return_value.fileno.return_value = 42
        for bad in (None, 1, "", "en", "en0\x00", "en-1", "awdl0", "en" + "1"*14):
            self.assertIsNone(check.bsd_medium(bad))
        sock.assert_not_called()
        wire = struct.Struct("<16sIIIIiQ")
        def response(port=b"en6", count=1, pointer=0):
            return wire.pack(port, 0x180, 0x20, 7, 0x85, count, pointer)
        ioctl.return_value = response()
        self.assertEqual(check.bsd_medium("en6"), (0x80, 0x80, 3))
        ioctl.assert_called_once_with(42, 0xc02c6938, wire.pack(b"en6", 0, 0, 0, 0, 0, 0))
        for invalid in (None, b"", response()[1:], response()+b"x", response(b"en7"),
                        response(count=-1), response(count=0), response(pointer=1)):
            ioctl.return_value = invalid
            self.assertIsNone(check.bsd_medium("en6"))
        ioctl.side_effect = OSError()
        self.assertIsNone(check.bsd_medium("en6"))
        self.assertIn("Ethernet", check.medium_note((32, 32, 3)))
        self.assertIn("no active link", check.medium_note((128, 32, 1)))

    @unittest.skipUnless(sys.platform == "darwin", "requires macOS SystemConfiguration headers")
    def test_reversible_service_transform(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/"check-service"
            subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                            Path(__file__).with_name("apple_wifi_service.m"), "-framework", "Foundation",
                            "-framework", "IOKit", "-framework", "SystemConfiguration", "-o", exe], check=True)
            subprocess.run([exe], check=True)

    @unittest.skipUnless(sys.platform == "darwin", "requires macOS CoreWLAN headers")
    def test_stable_channel_hints_do_not_contact_wifi(self):
        with tempfile.TemporaryDirectory() as work:
            exe = Path(work)/"check-channel"
            for flags, homes, pairs, cache in (([], 3, 1536, 65536), (["-DORCHARD_HOME_36"], 4, 8192, 1048576)):
                subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror", *flags,
                                Path(__file__).with_name("apple_station_channel.m"), "-framework", "AppKit",
                                "-framework", "CoreWLAN", "-framework", "SystemConfiguration", "-o", exe],
                               check=True, timeout=90)
                result = subprocess.check_output([exe], text=True, timeout=10)
                self.assertIn(f"1290 combinations, {homes} possible homes", result)
                self.assertIn(f"{pairs} width and list pairs", result)
                self.assertIn(f"{cache} support and cache pairs", result)

    def test_join_totals_use_only_the_fixed_version_and_valid_phases(self):
        sample=(1,2,1,1,1,0,1,0,0,11,0xe00002c7)
        node=lambda raw: {"OrchardJoinTotals":raw}
        record=lambda values: struct.pack("<11I",*values)
        self.assertEqual(check.join_totals(node(record(sample))), (*sample[1:9],"policy",sample[10]))
        for raw in (None,0,bytearray(record(sample)),record(sample)[1:],record(sample)+b"x"):
            self.assertIsNone(check.join_totals(node(raw)))
        for index,value in ((0,2),(2,0),(4,2),(5,1),(7,2),(8,1),(9,0),(9,20)):
            values=list(sample)
            values[index]=value
            with self.subTest(index=index,value=value):
                self.assertIsNone(check.join_totals(node(record(values))))

    def test_personal_steps_do_not_reinterpret_earlier_versions(self):
        for revision,version in (("binding-7",2),("binding-8",2),("binding-9",1),("binding-9",2),
                                 ("binding-10",1),("binding-10",2),("binding-11",1),("binding-11",2),
                                 ("binding-12",1),("binding-12",2),("binding-13",1),("binding-13",2),
                                 ("binding-14",2)):
            for step in range(20,28):
                raw=struct.pack("<11I",version,2,1,1,1,0,1,0,0,step,0xe00002c7)
                detail=check.join_totals({"OrchardJoinTotals":raw},revision=revision)
                if revision in ("binding-12","binding-13") and version==2 and step==26:
                    self.assertEqual(detail[8],"cooldown")
                elif revision in ("binding-9","binding-10","binding-11","binding-12","binding-13") and version==2 and step<26:
                    self.assertEqual(detail[8],("candidate","specification","advertisement","authentication",
                                                "material","overrideIE")[step-20])
                else:
                    self.assertIsNone(detail)

    def test_selection_refusal_is_not_a_router_password_failure(self):
        def hint(step, sent=0, connected=0, rc=0xe00002c7):
            return check.join_hint((6,3,3,3,0,6,sent,connected,step,rc))
        self.assertIn("No joins submitted",hint("policy"))
        for step in ("decode","stale","lookup","duplicate","channel","filter","missing","policy",
                     *check.PERSONAL_STEPS[20:]):
            self.assertIn("refused locally",hint(step,1,1))
            self.assertNotIn("No joins submitted",hint(step,1,1))
            self.assertIsNone(hint(step,6))
            self.assertIsNone(hint(step,rc=0))
        self.assertIn("did not complete",hint("rejected",1))
        self.assertIn("handed to MLAN",hint("pending",1,rc=0))
        for step in ("rejected","pending","latency","qos","address","identity","submit","associated"):
            self.assertIsNone(hint(step))
        self.assertIsNone(hint("rejected",1,1))
        self.assertIsNone(check.join_hint((6,3,3,2,1,6,0,0,"policy",0xe00002c7)))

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
        # An already-published port cannot confirm the pre-firmware attach step.
        self.assertFalse(trial.completed("attach",[ctrl]))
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
        en = {"IOObjectClass": "OrchardPort", "BSD Name": "en5", "IORegistryEntryID":2, "OrchardStationReady":True}
        station = dict(IOObjectClass="OrchardInfra",IOInterfaceName="en5",IORegistryEntryID=3)
        peer = {"IOObjectClass": "IO80211VirtualInterface", "IOBSDName": "awdl0", "IORegistryEntryID":4}
        ctrl = dict(IOObjectClass="MarvellW8897Controller", IOPCIPrimaryMatch="0x2b3811ab",IORegistryEntryID=1,
                    OrchardNativeController=True,OrchardNativePort=True,
                    CFBundleIdentifier="brainworks.driver.MarvellW8897")

        def valid(*other):
            return check.peer_identity([dict(ctrl, IORegistryEntryChildren=[en, station, *other])])

        self.assertTrue(valid(peer))
        self.assertTrue(valid({"IORegistryEntryChildren": [peer]}))
        self.assertFalse(valid())
        self.assertFalse(valid(peer, peer))
        self.assertFalse(valid(peer | {"BSD Name": "en1"}))
        self.assertFalse(valid(peer | {"IOObjectClass": "IOEthernetInterface"}))
        self.assertFalse(valid(peer | {"IOObjectClass": "other"}))
        self.assertFalse(valid(peer, {"IORegistryEntryChildren": None}))
        self.assertFalse(valid({"IORegistryEntryName": "awdl0"}))
        for invalid in (True, None, "4", 0, 1, 2, 3, -1, 1<<64):
            self.assertIsNone(valid(dict(peer,IORegistryEntryID=invalid)))
        for invalid in ("awdl", "awdl-1", "awdl+1", "awdl01", "awdl2147483648",
                        "awdl1\0", "awdl1\n", "awdl\u0661", "awdl4x", b"awdl0", False, None):
            self.assertFalse(check.peer_name(invalid))
            self.assertIsNone(valid(dict(peer, IOBSDName=invalid)))
        for number in ("0", "8", "2147483647"):
            name = "awdl" + number
            self.assertEqual(valid(dict(peer, IOBSDName=name))[0], name)
        self.assertIsNone(valid(peer, dict(peer, IOBSDName="awdl1", IORegistryEntryID=5)))

    def test_orchard_peer_requires_matching_direct_bsd_and_skywalk_ports(self):
        en = {"IOObjectClass":"OrchardPort", "BSD Name":"en6", "IORegistryEntryID":2,
              "OrchardStationReady":True}
        station = dict(IOObjectClass="OrchardInfra", IOInterfaceName="en6", IORegistryEntryID=3)
        port = {"IOObjectClass":"OrchardPeerPort", "BSD Name":"awdl8",
                "IORegistryEntryID":4, "HiddenInterface":True}
        sky = dict(IOObjectClass="OrchardPeerInterface", IOInterfaceName="awdl8",
                   IOInterfaceNamePrefix="awdl", IOInterfaceUnit=8, IORegistryEntryID=5)

        def inspect(*children):
            return check.peer_identity([dict(IOObjectClass="MarvellW8897Controller",
                IORegistryEntryID=1, IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True,
                OrchardNativePort=True, CFBundleIdentifier="brainworks.driver.MarvellW8897",
                IORegistryEntryChildren=[en,station,*children])])

        self.assertEqual(inspect(port,sky), ("awdl8","OrchardPeerPort",4,5))
        self.assertEqual(inspect(port,sky), inspect(sky,port))
        self.assertNotEqual(inspect(port,sky), inspect(port,dict(sky,IORegistryEntryID=6)))
        for bad in ((port,), (sky,), (port,sky,sky), (port,port,sky),
                    (port, dict(IORegistryEntryChildren=[sky])),
                    (port,sky,{"IOObjectClass":"IO80211Interface","BSD Name":"awdl0","IORegistryEntryID":6}),
                    (dict(port,HiddenInterface=1), sky), (dict(port,IOBSDName="awdl0"),sky),
                    (port,dict(sky,IOInterfaceName="awdl0")), (port,dict(sky,IOInterfaceUnit="8")),
                    (port,dict(sky,IOInterfaceUnit=0)), (port,dict(sky,IOInterfaceNamePrefix="en")),
                    (port,dict(sky,IORegistryEntryID=4)), (port,dict(sky,IORegistryEntryID=3))):
            self.assertIsNone(inspect(*bad))

    @patch("check_airdrop.registry")
    @patch("check_airdrop.system_profile")
    def test_bluetooth_needs_connected_and_powered(self, profile, registry):
        hci = {"BluetoothTransportConnected": True, "Built-In": True, "IORegistryEntryID":31}
        for controllers in ([], [hci, hci], [hci | {"Built-In": 1}],
                            [dict(hci,IORegistryEntryID=True)], [dict(hci,IORegistryEntryID=None)],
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

        profile.return_value = json.dumps({"SPBluetoothDataType": [{"controller_properties": {
            "controller_state":"attrib_on","controller_transport":"USB"}}]})
        registry.side_effect = [[hci], [dict(hci, IORegistryEntryID=32)]]
        self.assertFalse(check.bluetooth_ready())

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_ethernet_port_cannot_pass_even_with_peer_and_system_action(self, run, registry, bluetooth):
        en = {"IOObjectClass": "IOEthernetInterface", "BSD Name": "en5", "IORegistryEntryID":12}
        peer = {"IOObjectClass": "IO80211VirtualInterface", "BSD Name": "awdl0", "IORegistryEntryID":13}
        ctrl = dict(IOObjectClass="MarvellW8897Controller", IOPCIPrimaryMatch="0x2b3811ab", IORegistryEntryID=11,
                    CFBundleIdentifier="brainworks.driver.MarvellW8897")
        run.return_value.returncode = 0
        for present, power in ((False, 15), (True, None), (True, 15)):
            registry.return_value = [dict(ctrl, IORegistryEntryChildren=[en, peer] if present else [en])]
            bluetooth.return_value = power
            self.assertEqual(check.observe(), 77)
        run.return_value.returncode = 77
        self.assertEqual(check.observe(), 77)


class StationCheck(unittest.TestCase):
    def setUp(self):
        role = patch.object(check, "bsd_role",
                            side_effect=lambda name: 4 if check.peer_name(name) else 3)
        self.role = role.start()
        self.addCleanup(role.stop)
        medium = patch.object(check, "bsd_medium", return_value=(128, 128, 3))
        self.medium = medium.start()
        self.addCleanup(medium.stop)
        self.data = dict(marvell_build="native-binding-trial",native_gate="matching")
        self.en = {"IOObjectClass":"OrchardPort","IORegistryEntryID":20,"BSD Name":"en6",
                   "OrchardStationReady":True,"IOInterfaceType":6}
        self.infra = dict(IOObjectClass="OrchardInfra",IOInterfaceName="en6",IORegistryEntryID=30)
        self.ctrl = dict(IOObjectClass="MarvellW8897Controller",IORegistryEntryID=10,
                         IOPCIPrimaryMatch="0x2b3811ab",CFBundleIdentifier="brainworks.driver.MarvellW8897",
                         MarvellFirmwareBands=3,OrchardNativeController=True,OrchardNativePort=True,
                         IORegistryEntryChildren=[self.en,self.infra])

    def test_station_channel_hints_follow_loaded_peer_capabilities(self):
        card = self.ctrl | {"IOLinkStatus": 3}
        port = check.linked_port([card])
        self.assertIsNotNone(port)
        with (patch.object(check, "registry", return_value=[card]),
              patch.object(check, "report", return_value=self.data),
              patch.object(check, "peer_boot") as boot,
              patch.object(check.subprocess, "run") as run,
              patch("sys.stdout", new=io.StringIO())):
            run.return_value.returncode = 0
            self.assertEqual(check.observe(station_only=True, expected_link=port), 0)
            self.assertIn("-DORCHARD_NO_PEER_HINT", run.call_args_list[0].args[0])
            self.assertEqual(run.call_args.args[0][1:], ["en6", "--link"])
            run.reset_mock()
            self.assertEqual(check.observe(station_only=True, expected_link=port, require_home=True), 77)
            boot.assert_not_called()
            self.data["auto_home36"] = True
            for status in (None, (1, 2, 3, 1, True, True), (1, 2, 3, 2, True, False)):
                boot.return_value = status
                self.assertEqual(check.observe(station_only=True, expected_link=port, require_home=True), 77)
            run.assert_not_called()
            boot.return_value = (1, 2, 3, 2, True, True)
            self.assertEqual(check.observe(station_only=True, expected_link=port, require_home=True), 0)
            self.assertIn("-DORCHARD_HOME_36", run.call_args_list[0].args[0])
            self.assertNotIn("-DORCHARD_NO_PEER_HINT", run.call_args_list[0].args[0])
            self.assertEqual(run.call_args.args[0][1:], ["en6", "--peer-link"])

    def test_camera_fault_does_not_hide_link_or_allow_requests(self):
        state = dict(macos_build="24G720", fusion_trial="unconfirmed", fusion_gpio_fault="front",
                     marvell_interface_published=True)
        card = dict(self.ctrl, IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1", IOLinkStatus=3)
        with (patch.object(check, "registry", return_value=[card]), patch.object(check, "report", return_value=state),
              patch.object(check, "powered_controller") as bluetooth, patch.object(check.subprocess, "run") as run):
            for station in (True, False):
                with patch("sys.stdout",new=io.StringIO()) as out:
                    self.assertEqual(check.observe(station_only=station),77)
                    self.assertIn("en6: Wi-Fi driver reports an active link",out.getvalue())
                    self.assertIn("Front camera GPIO check failed",out.getvalue())
            for diff in ({"IOPCIUseDeviceMapper":1},{"OrchardStationMapper":"other"},{"IOLinkStatus":1},
                         {"OrchardStationStopped":True},{"OrchardNoticeError":1}):
                with patch("sys.stdout",new=io.StringIO()) as out:
                    self.assertFalse(check.station_status(state,[card|diff]))
                    self.assertNotIn("active link",out.getvalue())
            run.assert_not_called()
            bluetooth.assert_not_called()

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_sharing_rechecks_the_same_ports_and_power(self, run, registry, bluetooth):
        peer = {"IOObjectClass":"IO80211VirtualInterface","BSD Name":"awdl0","IORegistryEntryID":40}
        full = dict(self.ctrl,IORegistryEntryChildren=[self.en,self.infra,peer])
        other = dict(self.ctrl,IORegistryEntryChildren=[self.en,self.infra,dict(peer,IORegistryEntryID=41)])
        renamed = dict(self.ctrl,IORegistryEntryChildren=[self.en,self.infra,peer|{"BSD Name":"awdl8"}])
        mapped = dict(full, OrchardStationMapper="device-v1")
        run.return_value.returncode=0
        with patch("sys.stdout",new=io.StringIO()):
            for before, middle, after, bt, expected in (
                    (full,full,full,[50,50],0), (full,full,full,[50,51],77),
                    (full,mapped,full,[50],77), (full,full,mapped,[50],77),
                    (full,full,full,[50,None],77), (full,full,full,[None],77),
                    (full,full,other,[50],77), (full,other,full,[50],77),
                    (renamed,renamed,renamed,[50,50],0), (full,full,renamed,[50],77),
                    (self.ctrl,full,full,[50],77), (full,self.ctrl,full,[50],77),
                    (self.ctrl,self.ctrl,self.ctrl,[50],77)):
                registry.side_effect=[[before],[middle],[after]]
                bluetooth.side_effect=bt
                run.reset_mock()
                self.assertEqual(check.observe(),expected)
                self.assertEqual(run.call_count,1 if before!=middle else 2)
                if before == renamed:
                    self.assertEqual(run.call_args.args[0][1:], ["en6","--awdl","awdl8"])
                if before == middle == self.ctrl:
                    self.assertEqual(run.call_args.args[0][1:], ["en6"])
            for bad in (None, (32, 32, 3), (128, 32, 3), (128, 128, 1)):
                for samples in ([bad], [(128, 128, 3), bad]):
                    registry.side_effect = [[full]] * 3
                    bluetooth.side_effect = [50, 50]
                    self.medium.side_effect = samples
                    self.assertEqual(check.observe(), 77)
            self.medium.side_effect = None
            for roles in ([4, 3], [3, 3], [3, None], [None, 4], [2, 4],
                          [3, 4, 2], [3, 4, None], [3, 4, 3, 3], [3, 4, 3, None]):
                registry.side_effect = [[full]] * 3
                bluetooth.side_effect = [50, 50]
                self.role.side_effect = roles
                self.assertEqual(check.observe(), 77)

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_device_peer_requires_stable_boot_port_pair_and_power(self, run, registry, report, bluetooth):
        state=dict(macos_build="24G720",boot_session="private",station_video=True,
                   fusion_trial="manual",fusion_next="measure-clock",fusion_station=10,
                   fusion_role_result=1,fusion_initial_roles=2,marvell_interface_published=True)
        state.update({"fusion_"+k:True for k in ("board","paths","roles","drain","lease",
                      "pmu","audit","handoff","pace","owner","mirror","span","proof","step","bridge",
                      "dock","one","peer")})
        port={"IOObjectClass":"OrchardPeerPort","BSD Name":"awdl2","IORegistryEntryID":40,
              "HiddenInterface":True}
        sky=dict(IOObjectClass="OrchardPeerInterface",IOInterfaceName="awdl2",IOInterfaceNamePrefix="awdl",
                 IOInterfaceUnit=2,IORegistryEntryID=41)
        full=dict(self.ctrl,IOPCIUseDeviceMapper=True,OrchardStationMapper="device-v1",
                  OrchardStationRoleResult=1,OrchardInitialRoles=2,OrchardPeerFirmwareBit15=1,
                  OrchardPeerCreateHistory=259,IOLinkStatus=3,
                  IORegistryEntryChildren=[self.en,self.infra,port,sky])
        replaced=dict(full,IORegistryEntryChildren=[self.en,self.infra,port,dict(sky,IORegistryEntryID=42)])
        run.return_value.returncode=0
        for last,card,bt,rc in ((state,full,9,0),(state,replaced,9,77),(state,full,None,77),
                 (state,dict(full, OrchardPeerCreateHistory=3),9,77),
                 (state,dict(full, OrchardPeerCreateHistory=263),9,77),
                 (state,dict(full, OrchardPeerDiscovery=0x11800703),9,77),
                 (dict(state,fusion_receipt=True),full,9,77),
                 (dict(state,boot_session="changed"),full,9,77),(dict(state,fusion_peer=False),full,9,77),
                 (state,dict(full,OrchardPeerFirmwareBit15=True),9,77),
                 (state,dict(full,IOLinkStatus=1),9,77)):
            report.side_effect=[state,state,state,last]
            registry.side_effect=[[full],[full],[full],[card]]
            bluetooth.side_effect=[9,bt]
            with patch("sys.stdout",new=io.StringIO()) as out:
                self.assertEqual(check.observe(),rc)
                self.assertNotIn("private",out.getvalue())
                self.assertIn("name returned",out.getvalue())
                self.assertEqual("transfer is still required" in out.getvalue(),not rc)
            self.assertEqual(run.call_args.args[0][1:],["en6","--awdl","awdl2"])
        for malformed in (None,0,-1,True,512,"personal"):
            self.assertIn("No confirmed",check.peer_progress(dict(OrchardPeerCreateHistory=malformed)))

    def test_provisional_port_and_changing_history_do_not_prove_creation(self):
        def node(history, **extra):
            return dict(OrchardPeerCreateHistory=history, **extra)

        for value in range(512):
            with self.subTest(value=value), patch("sys.stdout", new=io.StringIO()):
                current = node(value)
                valid = value < 2 or bool(value & 2)
                claim = all(value & bit for bit in (1, 2, 256))
                self.assertEqual(check.creation_history(current), value if valid else None)
                self.assertEqual(check.claimed_history(current), value if claim else None)
                self.assertEqual(check.explain_creation(current, current), claim)
                self.assertFalse(check.explain_creation(current, node(value ^ 4)))
        for value, label in ((0, "No peer capability offer recorded"), (1, "no Apple creation request"),
                             (131, "creation refused"), (35, "window expired"), (258, "No verified capability"),
                             (False, "No stable"), (True, "No stable"), (None, "No stable"), (256, "No stable")):
            with patch("sys.stdout", new=io.StringIO()) as out:
                self.assertFalse(check.explain_creation(node(value), node(value)))
                self.assertIn(label, out.getvalue())
        with patch("sys.stdout", new=io.StringIO()) as out:
            self.assertTrue(check.explain_creation(node(259), node(259, OrchardPeerDiscovery=0x1080061f)))
            self.assertIn("changed", out.getvalue())
            self.assertNotIn("timed Apple candidate", out.getvalue())

    def test_handoff_cannot_substitute_for_creation_or_conflict_with_it(self):
        def outcome(code):
            return dict(OrchardPeerHandoff=code, OrchardPeerCreateHistory=259)

        with patch("sys.stdout", new=io.StringIO()) as out:
            self.assertIsNone(check.explain_handoff({}, {}))
            self.assertTrue(check.explain_creation(outcome(1), outcome(1)))
            self.assertFalse(check.explain_creation(outcome(1), {}))
            self.assertFalse(check.explain_creation(outcome(1), outcome(2)))
            queued = {"OrchardPeerHandoff": 1}
            self.assertFalse(check.explain_creation(queued, queued))
            for value in (True, 1.0, "1", 0, *range(2, 21), None):
                node = outcome(value)
                self.assertFalse(check.explain_creation(node, node))
                self.assertFalse(check.binding_complete({}, node))
            self.assertIn("no verified first home", out.getvalue())
            self.assertIn("No stable station handoff", out.getvalue())

    def test_connection_receipts_explain_rejection_without_promoting_a_transfer(self):
        for code, label in enumerate(("probe owner", "occupied", "startup identity", "port generation",
                                      "duplicate association", "link lost", "unsupported primary",
                                      "connected event", "during publication"), start=11):
            node = {"OrchardPeerHandoff": code}
            with self.subTest(code=code), patch("sys.stdout", new=io.StringIO()) as out:
                self.assertFalse(check.explain_handoff(node, node))
                self.assertIn(label, out.getvalue())
                self.assertFalse(check.explain_handoff({"OrchardPeerHandoff": 1}, node))
                self.assertIn("No stable station handoff", out.getvalue())

    def test_startup_history_explains_an_absent_offer_without_qualifying_a_link(self):
        def record(step):
            return dict(OrchardPeerStartHistory=step, OrchardPeerCreateHistory=0)

        self.assertIsNone(check.start_progress({}, {}))
        for n, label in ((1, "BSD registered"), (2, "peer address verified"), (3, "Apple interface bound")):
            sample = record(10) | {"OrchardPeerBindHistory": n}
            self.assertIn(label, check.start_progress(sample, sample))
            self.assertIn("No stable", check.start_progress(record(10), sample))
        for step, bind in ((9, 1), (10, True), (10, 0), (10, 4), (11, 2), (11, 3.0)):
            sample = record(step) | {"OrchardPeerBindHistory": bind}
            self.assertIn("No stable", check.start_progress(sample, sample))
        for step in (True, 0, -1, 3.0, "private", 12, None):
            self.assertIn("No stable", check.start_progress(record(step), record(step)))
        for changed in ({}, record(8)):
            self.assertIn("No stable", check.start_progress(record(7), changed))
        for step, label in ((1, "admitted"), (6, "Skywalk started"), (7, "role verified"), (11, "paired port")):
            with patch("sys.stdout", new=io.StringIO()) as out:
                self.assertFalse(check.explain_creation(record(step), record(step)))
                self.assertIn(label, out.getvalue())
                self.assertIn("No peer capability offer", out.getvalue())

    def test_setup_state_is_local_cumulative_and_never_a_link(self):
        def record(bits, seen=3):
            return dict(OrchardPeerCreateHistory=seen, OrchardPeerSetupHistory=bits)

        self.assertIsNone(check.setup_progress({}, {}))
        for bits in (False, 1.0, 0, -1, None, "private", 2, 5, 129, 513, 1025, 32768):
            report = check.setup_progress(record(bits), record(bits))
            self.assertIn("No stable", report)
            self.assertNotIn("private", report)
        active = record(0x7fff)
        for other in (record(1), record(0x7fff, 1), record(0x7fff, 259), {}):
            self.assertIn("No stable", check.setup_progress(active, other))
        for seen in (3, 259):
            sample = record(0x7fff, seen)
            with patch("sys.stdout", new=io.StringIO()) as out:
                self.assertEqual(check.explain_creation(sample, sample), seen == 259)
            self.assertIn("local defaults complete", out.getvalue())
            self.assertIn("enable requested, waiting for timing", out.getvalue())
            self.assertIn("No synchronization or transfer proof", out.getvalue())

    def test_firmware_flag_is_not_a_policy_or_link(self):
        def record(bit=2, **extra):
            return dict(OrchardPeerFirmwareBit15=bit, **extra)

        def history(value):
            return record(OrchardPeerPolicyHistory=value)

        self.assertIn("policy unknown", check.dual_channel(record(), record()))
        self.assertIn("did not advertise", check.dual_channel(record(1), record(1)))
        for bad in (None, True, 1.0, 2.0, -1, 0, 1, 3, "private"):
            self.assertIn("not confirmed", check.dual_channel(record(bad), record()))
        for value, expected in ((4, "not confirmed"), (5, "off"), (6, "on")):
            for observer in (False, 1, None):
                self.assertIn("record not confirmed", check.dual_channel(
                    history(value), history(value), observer=observer))
            result = check.dual_channel(history(value), history(value), observer=True)
            self.assertIn("read: " + expected + ".", result)
            self.assertIn("No peer timing", result)
            for other in (True, float(value), 3, 7, "private", 6 if value == 5 else 5, None):
                result = check.dual_channel(history(other), history(value), observer=True)
                self.assertIn("record not confirmed", result)
                self.assertNotIn("private", result)

    def test_channel_history_is_not_a_live_map(self):
        def read(value):
            return dict(OrchardPeerFirmwareBit15=2, OrchardPeerMapHistory=value)

        for value in range(1, 32):
            record = read(value)
            for observer in (None, 1, False):
                self.assertFalse(check.channel_observations(record, record, observer=observer))
            events, sample = check.channel_observations(record, record, observer=True)
            self.assertIn("history only", events)
            self.assertEqual("20 MHz" in events, bool(value & 4))
            self.assertEqual("unknown layout" in events, bool(value & 8))
            self.assertEqual("stale" in events, bool(value & 16))
            self.assertIn("No confirmed", sample)
            for other in (True, float(value), 0, -1, 32, "private", None, value + 1):
                events, _ = check.channel_observations(read(other), record, observer=True)
                self.assertIn("No confirmed", events)
                self.assertNotIn("private", events)

    def test_station_descriptor_counts_need_confirmed_complete_sample(self):
        sample = 0x0307060504030201

        def row(n=sample, policy=5, bit=2):
            return dict(OrchardPeerFirmwareBit15=bit, OrchardPeerPolicyHistory=policy,
                        OrchardPeerReceiptHistory=n)

        for policy in (5, 6):
            record = row(policy=policy)
            _, text = check.channel_observations(record, record, observer=True)
            self.assertIn("plain=1, base pair=2, partial=3, invalid=4, 32-bit=5, 64-bit=6, other=7", text)
            self.assertIn("No clock", text)
        for index in range(7):
            at_limit = row((3 << 56) | (128 << (8 * index)))
            self.assertIn("=128", check.channel_observations(at_limit, at_limit, observer=True)[1])
        for n in (0, -1, None, float(sample), True, 3 << 56, 1 << 64, (3 << 56) | 0x8001,
                  (3 << 56) | 129, "private", sample | (4 << 56), sample ^ (2 << 56)):
            self.assertNotIn("descriptors", check.channel_observations(row(n), row(n), observer=True)[1])
        for changed in (row(sample + 1), row(policy=6), row(policy=4), row(policy=5.0),
                        row(bit=2.0), row(bit=1), row(bit=0), {}, row("private")):
            for a, b in ((row(), changed), (changed, row())):
                result = " ".join(check.channel_observations(a, b, observer=True))
                self.assertNotIn("descriptors", result)
                self.assertNotIn("private", result)

    def test_station_clock_pair_needs_both_confirmed_snapshots(self):
        def packed(d, a, b):
            return (5 << 56) | (d << 40) | (b << 20) | a

        def row(value, bit=2, policy=6):
            return dict(OrchardPeerStationTiming=value, OrchardPeerFirmwareBit15=bit,
                        OrchardPeerPolicyHistory=policy)

        sample = packed(300, 100000, 120000)
        for observer in (1, None, False):
            self.assertIsNone(check.station_timing(row(sample), row(sample), observer=observer))
        for policy in (5, 6):
            record = row(sample, policy=policy)
            result = check.station_timing(record, record, observer=True)
            self.assertIn("100000 and 120000 ns", result)
            self.assertIn("300 us station delta", result)
            self.assertIn("Not a peer receive timestamp", result)
        for value, reason in ((2, "failed"), (3, "too slow"), (4, "inconsistent")):
            record = row(value << 56)
            self.assertIn(reason, check.station_timing(record, record, observer=True))
        for change in (row(sample + 1), row(float(sample)), row(sample, policy=5),
                       row(sample, policy=6.0), row(sample, bit=2.0), {}, row("private")):
            for a, b in ((row(sample), change), (change, row(sample))):
                self.assertEqual(check.station_timing(a, b, observer=True),
                                 "No confirmed station clock pair.")
        bound = row(packed(65066, 1000000, 1000000))
        self.assertIn("65066 us", check.station_timing(bound, bound, observer=True))
        for bad in (0, -1, 1 << 64, float(sample), True, None, "private", (3 << 56) | 1,
                    6 << 56, packed(0, 1, 1), packed(1, 0, 1), packed(1, 1, 0),
                    packed(1, 1000001, 1), packed(1, 1, 1000001), packed(65067, 1, 1)):
            self.assertEqual(check.station_timing(row(bad), row(bad), observer=True),
                             "No confirmed station clock pair.")

    def test_discovery_evidence_separates_packet_from_validated_message(self):
        def report(word,history=259):
            return check.peer_discovery(dict(OrchardPeerDiscovery=word,OrchardPeerCreateHistory=history))
        self.assertIn("No on-channel",report(None))
        for flags,phrase in ((1,"queued"),(3,"opened"),(7,"management"),(15,"header"),(31,"timed")):
            detail=report(0x10800600|flags)
            self.assertIn(phrase,detail)
            self.assertIn("removed",detail)
            self.assertIn("No timing or transfer proof",detail)
        self.assertIn("uncertain",report(0x10800703))
        self.assertIn("not confirmed",report(0x10200503))
        self.assertIn("leading station clock",report(0x10e00503))
        self.assertIn("trailing station clock",report(0x10f0051f))
        self.assertIn("independent RX clock",report(0x1030051f))
        self.assertIn("observation retired",report(0x1080061f))
        for step,name in enumerate(("baseline","installation","readback","recovery","removal","verification")):
            for action,status in enumerate(("sent","response","complete","failed"),1):
                byte=0x10a00001|(step<<16)|(action<<8)
                self.assertIn(f"filter {name} {status}",report(byte))
        for value in (True,"private",-1,0,1<<33,0x10800605,0x10860603,0x10000501,0x10f0081f,
                      0x10000001,0x1030050f,0x10e00001,0x10f00507,0x1070060f):
            self.assertIn("Unconfirmed",report(value))
        for bits in (None,True,1,3,258,512):
            self.assertIn("Unconfirmed",report(0x1080061f,bits))

    def test_only_confirmed_release_survives_a_claim(self):
        def record(phase, action, flags=31):
            return dict(OrchardPeerCreateHistory=259,
                        OrchardPeerDiscovery=0x11000000 | phase<<20 | action<<8 | flags)
        self.assertTrue(check.discovery_closed({}, {}))
        self.assertFalse(check.discovery_closed({}, {}, required=True))
        for phase in range(16):
            for action in range(8):
                node = record(phase, action)
                self.assertEqual(check.discovery_closed(node, node, required=True),
                                 action == 6 and 4 <= phase <= 9)
        released = record(8, 6)
        for other in ({}, record(4, 6), record(8, 6, 3), record(8, 7),
                      released | dict(OrchardPeerCreateHistory=3),
                      released | dict(OrchardPeerDiscovery=True)):
            self.assertFalse(check.discovery_closed(other, released))
            self.assertFalse(check.discovery_closed(released, other))

    def test_direct_follow_history_requires_one_known_matching_claim(self):
        self.assertIsNone(check.follow_history({}, {}))
        for bits in range(64):
            node = dict(OrchardPeerCreateHistory=259, OrchardPeerFollow=0x51000000 | bits)
            stable = bits in (1, 3, 5, 7, 15, 31, 63)
            self.assertEqual("Not proof of a transfer" in check.follow_history(node, node), stable)
            self.assertEqual("window published" in check.follow_history(node, node), bits==63)
            for bad in ({}, dict(node, OrchardPeerCreateHistory=3),
                        dict(node, OrchardPeerFollow=True), dict(node, OrchardPeerFollow=0x51000040)):
                self.assertIn("No stable", check.follow_history(node, bad))
        self.assertIn("No stable", check.follow_history(node, dict(node, OrchardPeerFollow=0x5100001f)))

    def test_home_receipts_require_one_claim_and_synchronized_histories(self):
        def sample(first, last, flags=31):
            return dict(OrchardPeerCreateHistory=259, OrchardPeerDiscovery=0x11800600 | flags,
                        OrchardPeerHomeReceipts=0x31000000 | last<<16 | first<<8 | flags)
        self.assertIsNone(check.home_receipts({}, {}))
        for first in range(128):
            for last in range(128):
                node = sample(first, last)
                report = check.home_receipts(node, node)
                common = report.split("both sides: ")[1].split(".")[0]
                self.assertEqual("32-bit" in common, bool(first & last & 16))
                self.assertEqual("64-bit" in common, bool(first & last & 32))
                self.assertIn("Not a calibrated clock", report)
        quiet = sample(1, 0, 3)
        self.assertIn("plain. No timed", check.home_receipts(quiet, quiet))
        original = sample(16, 16)
        self.assertNotIn("stable", check.home_receipts(original, original))
        for other in (sample(128,0), sample(0,128), sample(4,1,3), sample(4,0,1), sample(16,16,5),
                      dict(original, OrchardPeerDiscovery=0x1180060f),
                      dict(original, OrchardPeerDiscovery=0x1080061f), dict(original, OrchardPeerCreateHistory=1),
                      dict(original, OrchardPeerHomeReceipts=True), dict(original, OrchardPeerHomeReceipts=0x3210101f)):
            self.assertIn("No stable", check.home_receipts(original, other))
            self.assertIn("No stable", check.home_receipts(other, other))
        self.assertIn("No stable", check.home_receipts(sample(1, 0), original))

    def test_action_time_quality_must_agree_with_discovery(self):
        for timed in (False, True):
            for high in range(256):
                for rejected in (False, True):
                    flags = 15 | (16 if timed else 0) | (128 if rejected else 0)
                    node = dict(OrchardPeerCreateHistory=259, OrchardPeerDiscovery=0x11800600 | flags,
                                OrchardPeerHomeReceipts=high<<24 | 0x1000 | flags)
                    result = check.home_receipts(node, node)
                    accepted = high == 0x31 or (high >> 4 == 4 and bool(high & 15) == rejected)
                    self.assertEqual("No stable" not in result, accepted)
                    for i, issue in enumerate(("accuracy", "unsupported format", "counter interval",
                                               "position conversion")):
                        self.assertEqual(issue in result, accepted and high != 0x31 and bool(high & (1 << i)))
                    changed = dict(node, OrchardPeerHomeReceipts=node["OrchardPeerHomeReceipts"] ^ (1 << 24))
                    self.assertIn("No stable", check.home_receipts(changed, node))

    def test_discovery_reasons_require_version_and_corresponding_progress(self):
        for version in (0x10,0x11,0x12):
            for byte in range(256):
                word=(version<<24)|0x800600|byte
                node=dict(OrchardPeerDiscovery=word,OrchardPeerCreateHistory=259)
                outcome=check.peer_discovery(node)
                flags=byte&31
                accepted=(version in (0x10,0x11) and flags in (1,3,7,15,31) and
                          (byte<32 or (version==0x11 and flags>=7 and (byte<128 or flags>=15))))
                self.assertEqual(outcome.startswith("On-channel"),accepted,hex(word))
                self.assertEqual("Rejections across" in outcome,accepted and byte>=32)
                for bit,note in ((32,"radio header"),(64,"integrity"),(128,"RX timestamp")):
                    self.assertEqual(note in outcome,accepted and bool(byte&bit))
                if accepted:
                    self.assertIn("No timing or transfer proof",outcome)
                node["OrchardPeerCreateHistory"]=3
                self.assertIn("Unconfirmed",check.peer_discovery(node))
        self.assertIn("Unconfirmed",check.peer_discovery(
            dict(OrchardPeerDiscovery=0x113005ef,OrchardPeerCreateHistory=259)))

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_role_readback_is_stable_private_and_never_a_peer(self, run, registry, report, bluetooth):
        ap = {"IOObjectClass":"IO80211VirtualInterface","BSD Name":"awdl0","IORegistryEntryID":40}
        card = dict(self.ctrl, IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1",
                    IORegistryEntryChildren=[self.en, self.infra, ap])
        state = dict(macos_build="24G720", boot_session="sample", fusion_trial="manual",
                     fusion_next="measure-clock", fusion_station=10, marvell_interface_published=True)
        for value, note in ((None,"No second"), (1,"distinct at startup"), (2,"shared at startup")):
            data = dict(state, fusion_roles=True, fusion_role_result=value) if value else state
            node = dict(card, OrchardStationRoleResult=value) if value else card
            registry.side_effect = [[node], [node]]
            report.side_effect = [data, data]
            with patch("sys.stdout", new=io.StringIO()) as out:
                self.assertEqual(check.observe(), 77)
                self.assertIn(note, out.getvalue())
                self.assertIn("station-only driver", out.getvalue())
                self.assertEqual("./orchard wifi-link" in out.getvalue(), bool(value))
                self.assertNotIn("sample", out.getvalue())
        data = dict(state, fusion_roles=True, fusion_role_result=2)
        node = dict(card, OrchardStationRoleResult=2)
        for d, n in (({"fusion_trial":"stopped"}, {}), ({"boot_session":"other"}, {}),
                     ({"fusion_station":41}, {}), ({"fusion_station_only":True}, {}),
                     ({"fusion_role_result":1},{"OrchardStationRoleResult":1}),
                     ({}, {"OrchardStationRoleResult":True}), ({}, {"IOPCIUseDeviceMapper":False}),
                     ({}, {"IORegistryEntryChildren":[dict(self.en, IORegistryEntryID=41),self.infra]})):
            for first in (False, True):
                report.side_effect = [data | d, data] if first else [data, data | d]
                registry.side_effect = [[node | n], [node]] if first else [[node], [node | n]]
                with patch("sys.stdout", new=io.StringIO()) as out:
                    self.assertEqual(check.observe(), 77)
                    self.assertNotIn("at startup", out.getvalue())
                    self.assertNotIn("./orchard wifi-link", out.getvalue())
        run.assert_not_called()
        bluetooth.assert_not_called()

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_compute_explanation_is_not_a_capability(self,run,registry,report,bluetooth):
        for kind in ("physical-v2","capacity-v1","inventory-v1","retired",None):
            registry.side_effect=[[],[{}]]
            report.return_value={"compute_trial":kind}
            with patch("sys.stdout",new=io.StringIO()) as out:
                self.assertEqual(check.observe(),77)
                self.assertEqual("Isolated GTX boot" in out.getvalue(),kind in ("physical-v2","capacity-v1","inventory-v1"))
        run.assert_not_called()
        bluetooth.assert_not_called()

    def test_live_refusal_summary_needs_the_matching_build(self):
        for version,step,note in ((1,11,"policy mismatch"),(2,22,"security advertisement")):
            raw=struct.pack("<11I",version,6,3,3,3,0,6,0,0,step,0xe00002c7)
            nodes=[dict(self.ctrl,OrchardJoinTotals=raw)]
            for revision in ("binding-8","binding-9","binding-10","binding-11"):
                match=(revision=="binding-8")==(version==1)
                with patch("sys.stdout",new=io.StringIO()) as out:
                    self.assertEqual(check.station_status(dict(self.data,native_revision=revision),nodes),match)
                    self.assertEqual(note in out.getvalue(),match)
                    self.assertEqual("refused locally" in out.getvalue(),match)

    def test_session_samples_are_not_live_link_or_credential_evidence(self):
        def record(stage,failed=1):
            return struct.pack("<16I",1,*range(13),failed,stage)
        data=dict(self.data,native_revision="binding-11")
        for stage,label in enumerate(check.SESSION_FAILURES):
            ctrl=dict(self.ctrl,OrchardSessionTotals=record(stage,int(stage!=0)))
            sample=check.session_totals(ctrl,revision="binding-11")
            self.assertEqual(sample,(*range(13),int(stage!=0),label))
            with patch("sys.stdout",new=io.StringIO()) as out:
                self.assertTrue(check.station_status(data,[ctrl]))
                self.assertIn("not link status",out.getvalue())
                self.assertIn("failure stage: "+label,out.getvalue())
                self.assertFalse(check.station_status(dict(data,native_revision="binding-10"),[ctrl]))
        raw=record(3)
        for bad in (None,raw.hex(),raw[:-1],raw+b"x",bytes(64),record(16),record(0),b"\2"+raw[1:]):
            ctrl=dict(self.ctrl,OrchardSessionTotals=bad)
            self.assertIsNone(check.session_totals(ctrl,revision="binding-11"))
            with patch("sys.stdout",new=io.StringIO()):
                self.assertFalse(check.station_status(data,[ctrl]))

    def test_power_snapshot_requires_revision_and_consistent_outcomes(self):
        sample = (1, 4, 2, 1, 2, 1, 2, 1, 1, 1, 1, 0)
        encode = lambda values: struct.pack("<12I", *values)
        parse = lambda raw: check.power_totals({"OrchardPowerTotals":raw}, revision="binding-13")
        raw = encode(sample)
        self.assertEqual(parse(raw), sample[1:])
        ctrl = self.ctrl | dict(OrchardPowerTotals=raw)
        with patch("sys.stdout", new=io.StringIO()) as out:
            self.assertTrue(check.station_status(self.data | dict(native_revision="binding-13"), [ctrl]))
            self.assertIn("confirmed Off=1", out.getvalue())
            self.assertIn("not current state", out.getvalue())
            self.assertFalse(check.station_status(self.data | dict(native_revision="binding-12"), [ctrl]))
        for bad in (None, bytes(48), raw[:-1], raw+b"x", raw.hex(), bytearray(raw)):
            self.assertIsNone(parse(bad))
        for index,value in ((0,2),(1,1),(2,0),(3,3),(4,0),(5,3),(6,1),(7,2),(8,2),(9,3),(10,3),(11,2)):
            changed = list(sample)
            changed[index] = value
            self.assertIsNone(parse(encode(changed)),index)

    def test_association_failures_bound_to_recovery_build(self):
        def parse(raw, revision="binding-12"):
            return check.association_totals({"OrchardAssociationFailures":raw},revision=revision)
        counts=tuple(range(1,9))
        for kind,label in enumerate(check.ASSOCIATION_REASONS):
            code={0:0,4:1,5:2}.get(kind,17)
            raw=struct.pack("<10I",1,(kind<<16)+code,*counts)
            self.assertEqual(parse(raw),(counts,label,code))
            self.assertIsNone(parse(raw,"binding-11"))
        for invalid in (None,raw[:39],raw+b".",bytes(40),raw.hex(),b"\2"+raw[1:]):
            self.assertIsNone(parse(invalid))
        for field in (1,0x10000,0x10100,0x40002,0x50001,0x80001):
            self.assertIsNone(parse(struct.pack("<10I",1,field,*counts)))
        self.assertIsNone(parse(struct.pack("<10I",1,0x10001,*([0]*8))))

    def test_anonymous_counts_only(self):
        good=(3,0,2,33,30,13,13,3)
        raw=struct.pack("<9I",1,*good)
        self.assertEqual(check.scan_totals({"OrchardScanTotals":raw}),good)
        for bad in (None,True,raw.hex(),raw[:-1],raw+b"x",b"\2"+raw[1:],bytes(36),
                    struct.pack("<9I",1,3,0,2,33,30,13,14,3),
                    struct.pack("<9I",1,3,0,2,33,30,13,13,2)):
            self.assertIsNone(check.scan_totals({"OrchardScanTotals":bad}))

    def test_scan_interval_excludes_impossible_updates(self):
        def node(*counts):
            return {"OrchardScanTotals":struct.pack("<9I",1,*counts)}
        one = node(1,0,0,7,7,7,7,1)
        three = node(3,0,2,33,33,13,13,3)
        self.assertEqual(check.scan_interval({},three),(3,0,2,33,33,13,13,3))
        self.assertEqual(check.scan_interval(one,three),(2,0,2,26,26,6,6,2))
        self.assertEqual(check.scan_interval(one,one),(0,)*8)
        self.assertIsNone(check.scan_interval(one,{}))
        self.assertIsNone(check.scan_interval(three,one))
        self.assertIsNone(check.scan_interval(dict(OrchardScanTotals=b"bad"),three))
        self.assertIsNone(check.scan_interval(one,node(2,0,0,208,8,7,7,2)))
        self.assertIsNone(check.scan_interval(one,node(2,0,0,9,9,8,6,2)))

    def test_scan_stage_diagnostics(self):
        complete=(3,0,2,33,33,13,13,3)
        for status,expected in ((0,"Association is a separate test"),(77,"Do not infer"),
                                (78,"posted results"),(79,"but no names"),(80,"requested name"),
                                (81,"2.4 or 5 GHz")):
            self.assertIn(expected,check.scan_hint("--scan",status,complete))
        for delta,expected in ((None,"No new"),((0,)*8,"No new"),
                               ((1,1,0,1,1,1,0,1),"notifications"),
                               ((1,1,0,0,0,0,0,1),"batches failed"),
                               ((1,0,0,0,0,0,0,1),"no table"),
                               ((1,0,0,1,0,0,0,1),"parser"),
                               ((1,0,0,1,1,0,0,1),"filters")):
            self.assertIn(expected,check.scan_hint("--scan",78,delta))
        self.assertIn("Cache empty",check.scan_hint("--cached",78,complete))
        self.assertIn("Cache only",check.scan_hint("--cached",0,complete))
        self.assertIn("possibly from an earlier scan",check.scan_hint("--watch",0,complete))
        self.assertIn("final cache empty",check.scan_hint("--watch",78,complete))
        self.assertIn("Do not infer",check.scan_hint("--watch",77,None))

    @patch("check_airdrop.os.geteuid",return_value=501)
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_probe_outcome_exit_codes(self,run,registry,report,uid):
        report.return_value=self.data|dict(native_revision="binding-7")
        registry.return_value=[self.ctrl]
        for result in (0,2,77,78,79,80,81):
            run.return_value.returncode=result
            with patch("sys.stdout",new=io.StringIO()) as out:
                self.assertEqual(check.corewlan_scan("--scan"),77 if result>=77 else result)
            self.assertIn("Running revision: binding-7",out.getvalue())

    @patch("check_airdrop.os.geteuid",return_value=501)
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_corewlan_counts_and_recycling(self,run,registry,report,uid):
        report.return_value=self.data
        run.return_value.returncode=0
        updated=self.ctrl|dict(OrchardScanTotals=struct.pack("<9I",1,3,0,2,33,30,13,13,3))
        for opt in ("--cached","--watch","--scan","--target"):
            with patch("sys.stdout",new=io.StringIO()) as out:
                registry.side_effect=[[self.ctrl],[self.ctrl],[updated]]
                args=[] if opt=="--scan" else [opt]
                self.assertEqual(orchard_setup.main(["wifi-scan",*args]),0)
                self.assertEqual(run.call_args.args[0][1:],["en6",opt])
                self.assertIn("result posts=13",out.getvalue())
                for n in (1,2):
                    run.reset_mock()
                    registry.side_effect=[[self.ctrl]]*n+[[updated|dict(IORegistryEntryID=44)]]
                    self.assertEqual(check.corewlan_scan(opt),77)
                    self.assertEqual(run.call_count,n)
        uid.return_value=0
        with self.assertRaises(ValueError):
            check.corewlan_scan("--scan")

    def test_report_partial_start_without_touching_radio(self):
        cases = [
            ({"marvell_build":"native-attach-blocked"}, self.ctrl, "Retired radio"),
            ({"marvell_build":"scan-list-trial"}, self.ctrl,"Ethernet-style"),
            ({"native_gate":"waiting"}, self.ctrl, "not confirmed"),
            ({}, self.ctrl | dict(OrchardNativeController=1), "incomplete"),
            ({}, self.ctrl | dict(OrchardNoticeError=1), "Do not retry"),
            ({}, {k:v for k,v in self.ctrl.items() if k!="MarvellFirmwareBands"}, "bands not reported"),
            ({}, self.ctrl | dict(OrchardNativePort=False), "not published"),
            ({}, self.ctrl | dict(IORegistryEntryChildren=[self.en]), "binding not confirmed")]
        with patch("check_airdrop.subprocess.run") as run:
            for change, node, note in cases:
                with patch("sys.stdout",new=io.StringIO()) as out:
                    self.assertFalse(check.station_status(self.data|change,[node]))
                    self.assertIn(note,out.getvalue())
            run.assert_not_called()

    @patch("check_airdrop.corewlan_scan")
    def test_watch_is_exclusive_and_never_an_active_scan(self,scan):
        scan.return_value=77
        self.assertEqual(orchard_setup.main(["wifi-scan","--watch"]),77)
        scan.assert_called_once_with("--watch")
        scan.reset_mock()
        for args in (("--watch","--target"),("--cached","--watch"),("--w",)):
            with patch("sys.stderr",new=io.StringIO()), self.assertRaises(SystemExit) as error:
                orchard_setup.main(["wifi-scan",*args])
            self.assertEqual(error.exception.code,2)
        scan.assert_not_called()

    @patch("check_airdrop.powered_controller")
    @patch("check_airdrop.report")
    @patch("check_airdrop.registry")
    @patch("check_airdrop.subprocess.run")
    def test_station_only_tracks_physical_port_and_infra(self,run,registry,report,bluetooth):
        report.return_value = self.data
        run.return_value.returncode = 0
        with patch("sys.stdout",new=io.StringIO()):
            registry.side_effect = [[self.ctrl]]*3
            self.assertEqual(orchard_setup.main(["wifi"]),0)
            self.assertEqual(run.call_args.args[0][1:],["en6","--station-only"])
            registry.side_effect = [[self.ctrl]]*3
            self.assertEqual(orchard_setup.main(["wifi","--review-service"]),0)
            self.assertEqual(run.call_args.args[0][1:],["en6","--review-service"])
            with self.assertRaises(ValueError):
                check.observe(review_service=True)
            with self.assertRaises(ValueError):
                check.observe(station_only=True, expected_link=("en6",), review_service=True)
            for new in (self.ctrl|dict(IORegistryEntryID=11),
                        self.ctrl|dict(IORegistryEntryChildren=[self.en|dict(IORegistryEntryID=21),self.infra]),
                        self.ctrl|dict(IORegistryEntryChildren=[self.en,self.infra|dict(IORegistryEntryID=31)]),
                        self.ctrl|dict(OrchardStationStopped=True)):
                for first in (1,2):
                    run.reset_mock()
                    registry.side_effect = [[self.ctrl]]*first+[[new]]
                    self.assertEqual(check.observe(station_only=True),77)
                    self.assertEqual(run.call_count,first)
            run.return_value.returncode = 77
            registry.side_effect = [[self.ctrl]]*2
            self.assertEqual(check.observe(station_only=True),77)
            bluetooth.assert_not_called()
