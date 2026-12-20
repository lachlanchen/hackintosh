import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_power as power
import orchard_setup
import trial_fusion as trial


def card(name="en4", entry=102):
    return dict(IOObjectClass="MarvellW8897Controller", CFBundleIdentifier="brainworks.driver.MarvellW8897",
                IORegistryEntryID=101, IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True,
                OrchardNativePort=True, IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1",
                OrchardStationRoleResult=1, IORegistryEntryChildren=[
                    {"IOObjectClass": "OrchardPort", "BSD Name": name, "IORegistryEntryID": entry,
                     "OrchardStationReady": True},
                    dict(IOObjectClass="OrchardInfra", IOInterfaceName=name, IORegistryEntryID=103)])


class FusionPowerTests(unittest.TestCase):
    def setUp(self):
        self.row = dict(audit=True, roles=True, gpu="retired", camera="sealed", radio=power.RELEASED,
                        attached=True, station_video=True, controller=101, role_result=1)
        self.steps = ("measure-clock", "clock-status", "resume-color")

    def test_bridge_applies_login_preference_after_publication_once(self):
        login = {"fusion_bridge":True}
        row = dict(self.row, bridge=True, proof=True, generation="same")
        published = row, self.steps
        joined = dict(card(), IOLinkStatus=3,
                      OrchardJoinTotals=struct.pack("<11I", 2, 11, 3, 3, 3, 0, 1, 1, 1, 1, 0))
        with patch.object(trial, "login_snapshot", return_value=login), \
             patch.object(trial, "stopped", return_value=False) as stopped, \
             patch.object(trial, "power_marker", return_value=Path("unused")), \
             patch.object(trial, "present", return_value=False) as used, \
             patch("check_defaults.login_power", return_value=None) as preference, \
             patch.object(trial, "observe", return_value=published) as observe, \
             patch.object(trial, "registry", return_value=[joined]), \
             patch.object(trial, "check", return_value=0) as grant, \
             patch.object(trial, "station_power", return_value=0) as switch:
            self.assertEqual(trial.power_after_start(login,row),0)
            switch.assert_called_once_with(login,published)
            grant.assert_called_once_with("resume-color", proof_only=True,
                                        color_from=(login,published,power.video_link(row,[joined])))
            grant.reset_mock()
            switch.return_value=77
            self.assertEqual(trial.power_after_start(login,row),77)
            switch.return_value=0
            with patch.object(power, "wait_for_join", return_value=None):
                self.assertEqual(trial.power_after_start(login,row),0)
            switch.reset_mock()
            preference.return_value=False
            self.assertEqual(trial.power_after_start(login,row),0)
            preference.return_value=True
            used.return_value=True
            self.assertEqual(trial.power_after_start(login,row),0)
            used.return_value=False
            for changes in (dict(bridge=False), dict(generation="new"), dict(controller=102),
                            dict(camera="rgb-ready"), dict(role_result=3)):
                observe.return_value=dict(row,**changes),self.steps
                self.assertEqual(trial.power_after_start(login,row),77)
            observe.return_value=published
            self.assertEqual(trial.power_after_start(login,dict(row,bridge=False)),77)
            stopped.return_value=True
            self.assertEqual(trial.power_after_start(login,row),77)
            switch.assert_not_called()
            grant.assert_not_called()

    def test_wait_only_for_original_bridge_station(self):
        row = dict(self.row, bridge=True, proof=True)
        idle = dict(card(), IOLinkStatus=1)
        identity = power.target(row,[idle])
        joined = dict(idle, IOLinkStatus=3,
                      OrchardJoinTotals=struct.pack("<11I", 2, 11, 3, 3, 3, 0, 1, 1, 1, 1, 0))
        def wait(samples, cancelled=False):
            it = iter(samples)
            return power.wait_for_join(row,identity,lambda: next(it),lambda: cancelled)
        with patch.object(power.time, "sleep") as sleep:
            self.assertEqual(wait([[idle],[joined]]),power.video_link(row,[joined]))
            sleep.assert_called_once_with(1)
            self.assertRaises(ValueError,wait,[],True)
            for changed in (dict(joined, OrchardNoticeError=True), dict(joined, IORegistryEntryID=999),
                            dict(joined, OrchardJoinTotals=b""), card("en9"), card(entry=105)):
                self.assertRaises(ValueError,wait,[[idle],[changed]])
            with patch.object(power.time,"monotonic",side_effect=[0,1,36]):
                self.assertIsNone(wait([[idle]]))
            row["bridge"]=False
            self.assertRaises(ValueError,wait,[[joined]])

    def test_bridge_latency_does_not_replace_completed_join(self):
        row = dict(self.row, proof=True, bridge=True, role_result=2)

        def sample(change=None):
            words = [2, 11, 3, 3, 3, 0, 1, 1, 1, 1, 0]
            if change:
                words[change[0]] = change[1]
            return dict(card("en5"), IOLinkStatus=3, OrchardStationRoleResult=2,
                        OrchardJoinTotals=struct.pack("<11I", *words))

        first = power.video_link(row, [sample()])
        later = power.video_link(row, [sample((1, 12))])
        self.assertTrue(power.same_video_link(row, first, later))
        self.assertFalse(power.same_video_link(row, later, first))
        self.assertNotEqual(first, power.video_link(row, [sample((9, 15))]))
        self.assertRaises(ValueError, power.video_link, dict(row, bridge=False), [sample()])
        for change in ((1, 0), (1, 0xffffffff), (2, 4), (4, 2), (5, 1), (6, 2),
                       (7, 2), (8, 0), (9, 14), (9, 16), (10, 1)):
            self.assertRaises(ValueError, power.video_link, row, [sample(change)])
        for changed in (dict(IOLinkStatus=1), dict(IORegistryEntryID=7), dict(OrchardStationRoleResult=1)):
            self.assertRaises(ValueError, power.video_link, row, [dict(sample(), **changed)])

    def test_dock_pins_both_role_records_for_power_and_video(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2)
        port = dict(card(), OrchardInitialRoles=2, IOLinkStatus=3,
                    OrchardJoinTotals=struct.pack("<11I",2,11,3,3,3,0,1,1,1,15,0))
        identity = power.target(row,[port])
        self.assertEqual(power.video_link(row,[port])[:2],identity)
        for change in (1,True,False,2.0,None):
            bad = dict(port, OrchardInitialRoles=change)
            self.assertRaises(ValueError, power.target, row, [bad])
            self.assertRaises(ValueError, power.video_link, row, [bad])
            self.assertRaises(ValueError, power.target, dict(row,initial_roles=change), [port])
        self.assertRaises(ValueError,power.target,row,[card()])
        self.assertRaises(ValueError,power.target,self.row,[port])
        self.assertRaises(ValueError,power.target,dict(row,role_result=2),
                          [dict(port,OrchardStationRoleResult=2)])

    def test_dock_automatic_camera_grant_across_latency_reads(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2)
        before = row, self.steps
        def sample(latency, step=1, joins=1, writes=3, entry=102):
            return [dict(card(entry=entry), OrchardInitialRoles=2, IOLinkStatus=3,
                         OrchardJoinTotals=struct.pack("<11I",2,latency,writes,writes,writes,0,
                                                       joins,joins,joins,step,0))]
        expected = power.video_link(row,sample(11,15))
        with (patch.object(trial, "registry") as registry,
              patch.object(trial, "observe", return_value=before),
              patch.object(trial, "login_snapshot", return_value={}),
              patch.object(trial.subprocess, "run") as run):
            registry.side_effect = [sample(12),sample(14)]
            trial.verify_video_link({},before,expected=expected)
            for bad in (sample(11),sample(13,15),sample(13,joins=2),sample(13,writes=4),
                        sample(13,entry=150),sample(0xffffffff)):
                registry.side_effect = [sample(12),bad]
                self.assertRaises(ValueError,trial.verify_video_link,{},before,expected=expected)
            registry.side_effect = [sample(11)]
            self.assertRaises(ValueError,trial.verify_video_link,{},before,expected=expected)
            run.assert_not_called()

    @staticmethod
    def idle_dock(n=69, **changes):
        sample = dict(card("en5"), OrchardInitialRoles=2, IOLinkStatus=1, MarvellFirmwareBands=127,
                      OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,5,3,1,18,1),
                      OrchardPowerTotals=struct.pack("<12I",1,1,2,0,0,0,2,1,1,0,0,0),
                      OrchardScanTotals=struct.pack("<9I",1,n,0,53,885,885,221,221,n))
        return [dict(sample, **changes)]

    def test_disconnected_dock_requires_fresh_serialized_progress(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2)
        identity = power.target(row,self.idle_dock())
        first = power.disconnected_station(row,self.idle_dock())
        other = power.disconnected_station(row,self.idle_dock(70))
        self.assertTrue(power.same_station(first,other,progress=True))
        self.assertFalse(power.same_station(other,first))
        self.assertFalse(power.same_station(first,first,progress=True))
        self.assertFalse(power.same_video_link(row,first,("en5",identity[1],())))
        def wait(*samples):
            i = iter(samples)
            return power.wait_for_join(row,identity,lambda: next(i),lambda: False)
        with patch.object(power.time,"sleep"):
            self.assertEqual(wait(self.idle_dock(),self.idle_dock(),self.idle_dock(70)),other)
            pending = self.idle_dock(70,OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,5,3,1,14,0))
            self.assertRaises(ValueError,power.disconnected_station,row,pending)
            joined = self.idle_dock(70,IOLinkStatus=3,
                                    OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,5,3,2,15,0))
            self.assertEqual(wait(self.idle_dock(),pending,joined),power.video_link(row,joined))
            with patch.object(power.time,"monotonic",side_effect=[0,1,2,3,36]):
                self.assertIsNone(wait(self.idle_dock(),pending,self.idle_dock(70)))
            for changes in (dict(OrchardInitialRoles=True),dict(IORegistryEntryID=999),
                            dict(IOLinkStatus=True),dict(IOLinkStatus=0),dict(OrchardNoticeError=False),
                            dict(OrchardStationStopped=False),dict(OrchardPowerTotals=None),
                            dict(OrchardPowerTotals=struct.pack("<12I",1,1,2,0,0,0,2,1,1,0,0,1)),
                            dict(OrchardScanTotals=struct.pack("<9I",1,70,1,53,885,885,221,221,70)),
                            dict(OrchardJoinTotals=struct.pack("<11I",2,25,6,6,5,1,5,3,1,18,1)),
                            dict(OrchardPowerTotals=struct.pack("<12I",1,1,0,0,0,0,1,1,0,0,0,0)),
                            dict(OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,5,3,3,14,0)),
                            dict(OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,6,3,1,18,1))):
                self.assertRaises(ValueError,wait,self.idle_dock(),self.idle_dock(70,**changes))
            with patch.object(power.time,"monotonic",side_effect=[0,1,36]):
                self.assertIsNone(wait(self.idle_dock()))
        with (patch.object(trial,"registry",return_value=self.idle_dock(70)) as service,
              patch.object(trial,"observe",return_value=(row,self.steps)),
              patch.object(trial,"login_snapshot",return_value={}),
              patch.object(trial.subprocess,"run") as command):
            trial.verify_video_link({},(row,self.steps),expected=other)
            service.side_effect = [self.idle_dock(70),self.idle_dock(69)]
            self.assertRaises(ValueError,trial.verify_video_link,{},(row,self.steps),expected=other)
            command.assert_not_called()

    def test_latency_get_does_not_abort_or_grant_offline_video(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2, one=True, peer_hint=1)
        def sample(n, latency=None, counts=(0,)*7, step=1):
            nodes = self.idle_dock(n, OrchardPeerFirmwareBit15=1)
            if latency is None:
                del nodes[0]["OrchardJoinTotals"]
            else:
                nodes[0]["OrchardJoinTotals"] = struct.pack("<11I", 2, latency, *counts, step, 0)
            return nodes
        def snapshot(*args):
            return power.disconnected_station(row, sample(*args))
        initial = snapshot(69)
        first = snapshot(69, 1)
        self.assertFalse(power.same_station(initial, first, progress=True))
        self.assertTrue(power.same_station(initial, first))
        self.assertFalse(power.same_station(first, initial))
        self.assertFalse(power.same_station(first, snapshot(70, 0)))
        self.assertFalse(power.same_station(first, snapshot(70, 2, (0,)*7, 18)))
        for counters in ((1,0,0,0,0,0,0),(1,1,1,0,0,0,0),(0,0,0,0,1,0,0),
                         (0,0,0,0,1,1,0),(0,0,0,0,1,1,1)):
            self.assertFalse(power.same_station(initial, snapshot(70,1,counters)))
            self.assertFalse(power.same_station(first, snapshot(70,2,counters)))
        history=(6,6,6,0,5,3,1)
        self.assertTrue(power.same_station(snapshot(69,25,history,18), snapshot(70,26,history),
                                           progress=True))
        samples=iter([sample(69),sample(69,1),sample(70,2)])
        with patch.object(power.time,"sleep"):
            expected=power.wait_for_join(row,initial.identity,lambda:next(samples),lambda:False)
        self.assertEqual(expected, snapshot(70,2))
        before=(row,self.steps)
        with (patch.object(trial,"registry",side_effect=[sample(70,3),sample(70,5)]),
              patch.object(trial,"observe",return_value=before),
              patch.object(trial,"login_snapshot",return_value={}),
              patch.object(trial.subprocess,"run") as command):
            trial.verify_video_link({},before,expected=expected)
            command.assert_not_called()

    def test_first_finished_scan_suffices_even_if_no_network_is_present(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2, one=True, peer_hint=1)
        first=self.idle_dock(OrchardPeerFirmwareBit15=1)
        del first[0]["OrchardJoinTotals"],first[0]["OrchardScanTotals"]
        identity=power.target(row,first)
        last=[dict(first[0],OrchardScanTotals=struct.pack("<9I",1,1,0,0,0,0,0,0,1))]
        self.assertRaises(ValueError,power.disconnected_station,row,first)
        def wait(*samples):
            it=iter(samples)
            return power.wait_for_join(row,identity,lambda:next(it),lambda:False)
        with patch.object(power.time,"sleep"):
            self.assertEqual(wait(first,first,last),power.disconnected_station(row,last))
            for update in (dict(OrchardPeerFirmwareBit15=True),dict(OrchardPeerFirmwareBit15=0),
                           dict(OrchardScanTotals=None),dict(OrchardScanTotals=struct.pack("<9I",1,1,1,0,0,0,0,0,1)),
                           dict(IORegistryEntryID=1234)):
                self.assertRaises(ValueError,wait,first,[dict(last[0],**update)])
            # Individually valid snapshots must still yield a valid interval.
            excessive=[dict(last[0],OrchardScanTotals=struct.pack("<9I",1,2,0,0,201,0,0,0,2))]
            self.assertRaises(ValueError,wait,last,excessive)
            self.assertRaises(ValueError,wait,last,first)

    def test_prior_failed_joins_do_not_disable_dock_cameras(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2)
        for step in (1,15):
            sample = self.idle_dock(IOLinkStatus=3,
                       OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,6,4,2,step,0))
            self.assertEqual(power.video_link(row,sample)[2][6:8],(4,2))
            self.assertRaises(ValueError,power.disconnected_station,row,sample)
        for step in (14,16,18):
            sample = self.idle_dock(IOLinkStatus=3,
                       OrchardJoinTotals=struct.pack("<11I",2,25,6,6,6,0,6,4,2,step,0))
            self.assertRaises(ValueError,power.video_link,row,sample)


    def test_proof_video_not_tied_to_first_join(self):
        row = dict(self.row, proof=True)

        def sample(joins=1, change=None):
            values = [2, 11, 1, 1, 1, 0, joins, joins, joins, 15, 0]
            if change:
                index, value = change
                values[index] = value
            return dict(card(), IOLinkStatus=3, OrchardJoinTotals=struct.pack("<11I", *values))

        first = power.video_link(row, [sample()])
        again = power.video_link(row, [sample(2)])
        self.assertNotEqual(first, again)
        self.assertEqual(first[:2], again[:2])
        self.assertRaises(ValueError, power.video_link, self.row, [sample()])
        for diff in ((0, 1), (2, 0), (4, 0), (5, 1), (6, 0), (7, 0), (8, 0), (9, 14), (10, 1)):
            self.assertRaises(ValueError, power.video_link, row, [sample(change=diff)])
        for item in (sample(0), sample(0xffffffff), dict(sample(), IOLinkStatus=1),
                     dict(sample(), OrchardStationStopped=False), dict(sample(), OrchardJoinTotals=b""),
                     dict(sample(), OrchardStationRoleResult=2), dict(sample(), IORegistryEntryID=999)):
            self.assertRaises(ValueError, power.video_link, row, [item])

    def test_handoff_rejects_rejoin_during_check_and_keeps_legacy_clock_rule(self):
        before = dict(self.row, proof=True), self.steps
        joined = dict(card(), IOLinkStatus=3,
                      OrchardJoinTotals=struct.pack("<11I", 2, 11, 1, 1, 1, 0, 2, 2, 2, 15, 0))
        changed = dict(joined, OrchardJoinTotals=struct.pack("<11I", 2, 11, 1, 1, 1, 0, 3, 3, 3, 15, 0))
        with (patch.object(trial, "registry", return_value=[joined]) as registry,
              patch.object(trial, "observe", return_value=before) as observe,
              patch.object(trial, "login_snapshot", return_value={}),
              patch.object(trial, "clock_path", return_value="pinned-clock"),
              patch.object(trial.subprocess, "run") as run):
            trial.verify_video_link({}, before)
            self.assertRaises(ValueError,trial.verify_video_link,{},before,
                              expected=power.video_link(before[0],[changed]))
            registry.side_effect = [[joined], [changed]]
            self.assertRaises(ValueError, trial.verify_video_link, {}, before)
            run.assert_not_called()
            observe.return_value = self.row, self.steps
            trial.verify_video_link({}, observe.return_value)
            run.assert_called_once_with(["pinned-clock"], check=True, timeout=10)

    def test_handoff_only_admits_two_explicit_choices(self):
        with patch.object(trial, "attended", return_value=0) as invoke, \
                patch.object(sys.stdin, "isatty", return_value=True), \
                patch.object(os, "getuid", return_value=501), patch.object(os, "geteuid", return_value=501):
            for device, action in (("wifi", "power-on"), ("cameras", "resume-color")):
                self.assertEqual(orchard_setup.main(["handoff", device]), 0)
                invoke.assert_called_once_with(action, proof_only=True)
                invoke.reset_mock()
            self.assertRaises(ValueError, trial.handoff, "start")
            with patch.object(sys.stdin, "isatty", return_value=False):
                self.assertRaises(ValueError, trial.handoff, "wifi")
            with patch.object(os, "geteuid", return_value=0):
                self.assertRaises(ValueError, trial.handoff, "cameras")
            invoke.assert_not_called()

    def test_delayed_bsd_registration_never_follows_a_replacement(self):
        row = dict(self.row, proof=True, bridge=True, dock=True, initial_roles=2)
        port = dict(card(), OrchardInitialRoles=2)
        identity = power.target(row,[port])
        with patch.object(power.socket, "if_nametoindex") as index, patch.object(power.time, "sleep"):
            index.side_effect = [OSError(), OSError(), 17]
            self.assertEqual(power.wait_for_index(row,identity,lambda:[port]),17)
            self.assertEqual(index.call_count,3)
            index.side_effect = OSError()
            ports = iter([[port],[dict(port,OrchardInitialRoles=1)]])
            self.assertRaisesRegex(ValueError,"Unconfirmed audit station",power.wait_for_index,row,identity,lambda:next(ports))
            ports = iter([[port],[dict(card(entry=202),OrchardInitialRoles=2)]])
            self.assertRaisesRegex(ValueError,"Station changed",power.wait_for_index,row,identity,lambda:next(ports))
            with patch.object(power.time,"monotonic",side_effect=[0,1,8]):
                self.assertRaisesRegex(ValueError,"not registered",power.wait_for_index,row,identity,lambda:[port])

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    @patch("fusion_power.socket.if_nametoindex")
    def test_proof_waits_before_claim_and_rechecks_identity(self, index):
        before = dict(self.row, proof=True), self.steps
        for outcome in ("ready", "missing", "moved", "veto", "reindexed"):
            index.side_effect = [17, 18 if outcome=="reindexed" else 17]
            with tempfile.TemporaryDirectory() as tmp:
                marker = Path(tmp)/"used"
                calls = []

                def invoke(args, **opts):
                    calls.append(args)
                    if len(calls) == 2:
                        self.assertEqual(args[1:], ["--ready", "en4", "101", "102", "103", "17"])
                        self.assertFalse(marker.exists())
                        return subprocess.CompletedProcess(args, 77 if outcome == "missing" else 0)
                    if len(calls) == 3:
                        self.assertTrue(marker.is_dir())
                        self.assertEqual(args[1:], ["en4", "101", "102", "103", "17"])
                    return subprocess.CompletedProcess(args, 0)

                def refresh():
                    return None if outcome == "veto" and len(calls) == 2 else before

                def controller():
                    return [card(entry=104 if outcome == "moved" and len(calls) == 2 else 102)]

                with patch.object(power.subprocess, "run", side_effect=invoke):
                    if outcome == "ready":
                        self.assertEqual(power.enable(before, marker, refresh, controller), 0)
                        self.assertRaises(ValueError, power.enable, before, marker, refresh, controller)
                    else:
                        self.assertRaises(ValueError, power.enable, before, marker, refresh, controller)
                self.assertEqual(marker.exists(), outcome == "ready")
                self.assertEqual(len(calls), 3 if outcome == "ready" else 2)

    def test_only_after_audit_publication(self):
        self.assertTrue(power.eligible(self.row, self.steps))
        self.assertTrue(power.eligible(dict(self.row, gpu="released", role_result=2), self.steps))
        for k in self.row:
            self.assertFalse(power.eligible(dict(self.row, **{k: None}), self.steps))
        for diff in (dict(audit=1), dict(role_result=True), dict(gpu="inspect-board"),
                     dict(camera="rgb-ready"), dict(controller=False), dict(roles=False)):
            self.assertFalse(power.eligible(dict(self.row, **diff), self.steps))
        for steps in (self.steps[:2], ("start",), ("identify", "station-only")):
            self.assertFalse(power.eligible(self.row, steps))
        self.assertIn("power-on", trial.ACTIONS)
        self.assertRaises(ValueError, trial.arguments, "power-on", board=True, receipt=True, paths=True,
                          drain=True, lease=True, pmu=True, audit=True)

    def test_never_guess_a_port(self):
        for name in ("en0", "en2", "en12"):
            self.assertEqual(power.target(self.row, [card(name)]), (name, (101, 102, 103)))
        for name in ("en1", "en01", "en-1", "enx", "awdl0", "en10000"):
            self.assertRaises(ValueError, power.target, self.row, [card(name)])
        for nodes in ([], [card(), card()], [card(entry=101)], [card(entry=103)], [card(entry=True)]):
            self.assertRaises(ValueError, power.target, self.row, nodes)
        for diff in (dict(IORegistryEntryID=99), dict(OrchardStationRoleResult=2),
                     dict(OrchardStationMapper=""), dict(IOPCIUseDeviceMapper=1),
                     dict(OrchardStationStopped=True), dict(OrchardNoticeError=0)):
            self.assertRaises(ValueError, power.target, self.row, [dict(card(), **diff)])

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    def test_spent_before_launch_even_on_timeout(self):
        before = self.row, self.steps
        for failure in (None, 77, "crash"):
            with tempfile.TemporaryDirectory() as tmp:
                path = Path(tmp)/"used"
                calls = []

                def invoke(args, **opts):
                    calls.append(args)
                    self.assertNotIn("sudo", " ".join(map(str, args)))
                    if len(calls) == 1:
                        self.assertFalse(path.exists())
                        self.assertEqual(args[0], "/usr/bin/xcrun")
                        return subprocess.CompletedProcess(args, 0)
                    self.assertTrue(path.is_dir())
                    self.assertEqual(args[1:], ["en4", "101", "102", "103"])
                    if failure == "crash":
                        raise subprocess.TimeoutExpired(args, 15)
                    return subprocess.CompletedProcess(args, failure or 0)

                with patch.object(power.subprocess, "run", side_effect=invoke):
                    def run():
                        return power.enable(before, path, lambda: before, lambda: [card()])
                    if failure:
                        self.assertRaises((ValueError, subprocess.TimeoutExpired), run)
                    else:
                        with patch("builtins.print"):
                            self.assertEqual(run(), 0)
                    self.assertRaises(ValueError, run)
                    self.assertEqual(len(calls), 2)

    @unittest.skipIf(os.getuid() == 0, "Power action only for the foreground user")
    def test_changed_trial_before_or_after(self):
        before = self.row, self.steps
        for check in ("trial", "port"):
            for after in (False, True):
                with tempfile.TemporaryDirectory() as tmp, patch.object(power.subprocess, "run") as call:
                    path = Path(tmp)/"spent"
                    call.return_value.returncode = 0
                    i = int(after)
                    trial_rows = iter([before]*i + [None if check == "trial" else before])
                    ports = iter([[card()]]*(1+i) + [[card(entry=107)]])
                    self.assertRaises(ValueError, power.enable, before, path, lambda: next(trial_rows),
                                      lambda: next(ports))
                    self.assertEqual(path.is_dir(), after)
                    self.assertEqual(call.call_count, 1+i)


if __name__ == "__main__":
    unittest.main()
