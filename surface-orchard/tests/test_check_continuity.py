import contextlib
import io
import json
import plistlib
import unittest
from unittest.mock import Mock, patch

import check_continuity as c


class Continuity(unittest.TestCase):
    def test_init_script_success_does_not_hide_controller_failure(self):
        def row(message, pid=42):
            return json.dumps(dict(processImagePath="/usr/sbin/bluetoothd", processID=pid,
                                   subsystem="com.apple.bluetooth", eventMessage=message)).encode()
        events = b"\n".join((row("BlueTool finished running init script"),
                             row("VSC Read Verbose Config Version Info failed STATUS 718"),
                             row('Bluetooth error - restarting { build=release, reason=108, context="HCI initialization failed" }'),
                             row('reason=108, context="other"'), row('reason=108, context="HCI initialization failed"', 20)))
        with patch.object(c, "read", side_effect=[b"Thu May 21 11:10:00 2020", events]) as read:
            self.assertEqual(c.startup(42), {"init script completed":1, "vendor version request failed":1,
                                             "HCI initialization restart (108)":1})
            self.assertIn(json.dumps(c.STARTUP_EVENTS["HCI initialization restart (108)"]),
                          read.call_args.args[-1])

    def test_usb_setup_is_not_a_successful_advertisement(self):
        service = dict(processImagePath="/usr/sbin/bluetoothd", processID=48,
                       subsystem="com.apple.bluetooth")
        messages = ("HCI Transport is set to USB", "BlueTool finished running boot script",
                    "[bm3_usb][Found_USB_Dongle] -- deviceClass (224), idVendor = 0x1286, "
                    "idProduct = 0x204C -- Not Broadcom (0x0A5C) nor CSR (0x0A12)",
                    "idVendor = 0x1286, idProduct = 0x9999 -- Not Broadcom")
        rows = [dict(service, eventMessage=s) for s in messages]
        rows.append(dict(service, processID=49, eventMessage="BlueTool timed out running boot script!"))
        result = c.counts(b"\n".join(json.dumps(row).encode() for row in rows),48)
        self.assertEqual(result, {"USB transport":1, "boot script completed":1,
                                  "Marvell external match rejected":1})

    def test_one_tether_timeout_requires_correlated_airportd_evidence(self):
        boot = c.UUID(int=5)
        when = c.datetime.strptime("2020-01-01 08:00:00+0800", "%Y-%m-%d %H:%M:%S%z")
        def event(elapsed, thread, message):
            return dict(bootUUID=str(boot), processImagePath="/usr/libexec/airportd",
                        subsystem="com.apple.WiFiManager", processID=25, threadID=thread,
                        machTimestamp=100+elapsed*1000, eventMessage=message,
                        timestamp=(when+c.timedelta(microseconds=elapsed)).strftime("%Y-%m-%d %H:%M:%S.%f%z"))
        req = event(0, 20, "Info: <airport[25]> CONNECT TETHER DEVICE request received from pid 45 (WiFiAgent)")
        err = event(12500000, 33, 'Info: <airport[25]> -[CWXPCSubsystem connect] Failed to enable hotspot device '
                    'hidden returned error RPErrorDomain Code=-71143 "BLE client connect timeout"')
        res = event(12500050, 33, "AutoJoin: <airport[25]> Failed to connect to tether device "
                    "hidden returned error [-71143, RPErrorDomain, ...]")
        def matches(*rows):
            raw = b"malformed\n" + b"\n".join(json.dumps(row).encode() for row in rows)
            return c.tether_timeout_events(raw, boot, 25, when.timestamp(), when.timestamp()+60)
        self.assertTrue(matches(req, err, res))
        for changed in (dict(threadID=20), dict(processID=25.0), dict(processID=26),
                        dict(bootUUID=str(c.UUID(int=1))), dict(subsystem="not-WiFiManager"),
                        dict(processImagePath="/tmp/airportd"), dict(machTimestamp=err["machTimestamp"]),
                        dict(machTimestamp=res["machTimestamp"]+1000000), dict(timestamp=err["timestamp"]),
                        dict(eventMessage=res["eventMessage"].replace("-71143", "-71144"))):
            self.assertFalse(matches(req, err, res | changed))
        self.assertFalse(matches(req, err, res, req))
        self.assertFalse(matches(req, err, err, res))
        self.assertFalse(matches(req, res))
        self.assertFalse(matches(err, res))
        self.assertFalse(matches(req | dict(timestamp="2020-01-01 07:59:59.999999+0800"), err, res))
        self.assertFalse(matches(req | dict(eventMessage=req["eventMessage"].replace("WiFiAgent","Other")), err, res))
        self.assertFalse(matches(req, err | dict(eventMessage=err["eventMessage"].replace("BLE","Other")), res))

    @patch("check_continuity.read")
    def test_hotspot_query_is_scoped_and_optional(self, read):
        boot = str(c.UUID(int=5)).encode()
        for seconds in (-1, 0, 71):
            self.assertFalse(c.hotspot_timeout(0, seconds))
        read.assert_not_called()
        for bad in ([None], [boot, None], [boot, b"21\n22\n"], [boot, b"1"], [boot, b"32", None]):
            read.side_effect = bad
            self.assertFalse(c.hotspot_timeout(0, 60))
        query = read.call_args.args
        self.assertIn("processIdentifier == 32 AND", query[query.index("--predicate")+1])
        self.assertNotIn("--private",query)

    def test_clipboard_flags_only_in_local_activity_options(self):
        boot = c.UUID(int=5)
        message = ("ADVERTISING: hidden opts={ UAPasteboardAvailable = 1; UAPasteboardVersionBit = 0; "
                   "UAUserActivityItemIsNotActiveKey = 0;}")
        row = dict(bootUUID=str(boot), timestamp="2020-01-01 08:00:30.000000+0800", machTimestamp=101,
                   processID=25, processImagePath=c.ACTIVITY_AGENT, subsystem="com.apple.useractivity",
                   category="main", formatString=c.OFFER_FORMAT, eventMessage=message)
        ts = c.datetime.strptime(row["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z").timestamp()
        wrong = [dict(bootUUID=str(c.UUID(int=6))), dict(processID=26), dict(processID=25.0),
                 dict(category="other"), dict(processImagePath="/other/useractivityd"),
                 dict(subsystem="other"), dict(machTimestamp=True), dict(formatString=message),
                 dict(timestamp="2020-01-01 08:00:29.999999+0800"), dict(timestamp="2020-01-01 08:00:31.000000+0800")]
        for bad in ("UAPasteboardAvailable = 0;", "UAPasteboardAvailable = 1; UAPasteboardAvailable = 1;",
                    "XUAPasteboardAvailable = 1;", "UAPasteboardAvailable = 10;", "UAPasteboardAvailable = 1; junk",
                    "", "UAPasteboardAvailable = 1;} opts={UAPasteboardAvailable = 1;"):
            wrong.append(dict(eventMessage="ADVERTISING: UAPasteboardAvailable = 1; opts={"+bad+"}"))
        invalid = b"null\n{}\nmalformed\n" + b"\n".join(json.dumps(row | d).encode() for d in wrong)
        self.assertEqual(c.offer_records(invalid, boot, 25, ts, ts+1), 0)
        valid = b"\n".join(json.dumps(row | dict(machTimestamp=t)).encode() for t in (101,101,108))
        self.assertEqual(c.offer_records(valid, boot, 25, ts, ts+1), 2)

    def test_recent_offers_do_not_cross_process_launches(self):
        boot = str(c.UUID(int=5))
        launch = b"Wed Jan  1 01:00:00 2020"
        with patch.object(c, "read") as read:
            for session,pid in ((boot, True), (boot,1), ("unknown",27), (str(c.UUID(int=0)),27)):
                self.assertIsNone(c.recent_offers(session,pid))
            read.assert_not_called()
            read.side_effect = [launch,b"",launch]
            self.assertEqual(c.recent_offers(boot,27), 0)
            query = read.call_args_list[1].args
            self.assertIn("processID == 27 AND", query[query.index("--predicate")+1])
            read.side_effect = [launch,b"",b"Wed Jan  1 01:01:00 2020"]
            self.assertIsNone(c.recent_offers(boot,27))
            read.side_effect = [launch,None]
            self.assertIsNone(c.recent_offers(boot,27))

    def test_peer_boot_window(self):
        boot = c.UUID(int=1)
        added = dict(bootUUID=str(boot), timestamp="2020-01-01 08:00:21.203310+0800",
                     machTimestamp=200, processImagePath="/usr/libexec/airportd",
                     subsystem="com.apple.WiFiManager",
                     eventMessage="[corewifi] @[24.854890] [iflist] WiFi network interface added (en5), posted notification")
        ignored = dict(bootUUID=str(boot), timestamp="2020-01-01 08:00:21.789922+0800",
                       machTimestamp=300, processImagePath="/usr/libexec/wifip2pd",
                       subsystem="com.apple.wifip2pd",
                       eventMessage="Ignoring en5 because its not a WiFi interface")

        def check(*rows):
            raw = b"bad\n" + b"\n".join(json.dumps(row).encode() for row in rows)
            return c.peer_start_events(raw, boot, "en5", 1577836800)

        self.assertIn("587 ms", check(ignored, added))
        self.assertIn("Timing not established", check(ignored))
        self.assertIn("Timing not established", check(added, dict(ignored, machTimestamp=200)))
        self.assertIn("Repeated", check(added, added, ignored))
        self.assertIn("Repeated", check(added, ignored, ignored))
        self.assertIn("unknown", check())
        for invalid in (dict(bootUUID=str(c.UUID(int=2))), dict(bootUUID=1),
                        dict(timestamp="2020-01-01 00:01:00.000000+0000"),
                        dict(timestamp="2019-12-31 23:59:59.999999+0000"),
                        dict(timestamp=None), dict(machTimestamp=True),
                        dict(processImagePath="/tmp/wifip2pd"), dict(subsystem="private"),
                        dict(eventMessage=ignored["eventMessage"].replace("en5", "en50")),
                        dict(eventMessage=ignored["eventMessage"]+" private")):
            result = check(added, dict(ignored, **invalid))
            self.assertIn("decision unknown", result)
            self.assertNotIn("private", result)
        other = dict(added, eventMessage=added["eventMessage"].replace("en5", "en50"))
        self.assertIn("Timing not established", check(other, ignored))

    def test_peer_recognized_but_capability_missing(self):
        boot = c.UUID(int=7)
        seen = dict(bootUUID=str(boot), timestamp="2020-01-01 00:00:22.000000+0000",
                    machTimestamp=22_000_000_000, processImagePath="/usr/libexec/wifip2pd",
                    subsystem="com.apple.wifip2pd", processID=95, threadID=1,
                    eventMessage="Found new interface en5 with role Infrastructure")
        reason = dict(seen, threadID=2, timestamp="2020-01-01 00:00:28.033000+0000",
                      machTimestamp=28_033_000_000, eventMessage=c.MISSING_AWDL)
        failed = dict(reason, timestamp="2020-01-01 00:00:28.033160+0000", machTimestamp=28_033_160_000,
                      eventMessage="Failed to create interface AWDL on en5 with error "
                                   "<Apple80211Error Operation Not Supported>")

        def check(*rows):
            raw = b"\n".join(json.dumps(r).encode() for r in rows)
            return c.peer_start_events(raw, boot, "en5", 1577836800)

        self.assertIn("6033 ms later: missing capability", check(failed, reason, seen))
        self.assertIn("operation not supported", check(seen, failed))
        self.assertIn("decision unknown", check(reason, failed))
        other = dict(failed, eventMessage=failed["eventMessage"].replace("en5", "en50"))
        for rows in ((seen, reason, other), (seen, reason, other, failed),
                     (seen, reason, reason, failed), (seen, seen, reason, failed),
                     (seen, reason), (seen, dict(reason, eventMessage=c.MISSING_AWDL+" private"), failed)):
            result = check(*rows)
            self.assertNotIn("missing capability", result)
            self.assertNotIn("private", result)
        for change in (dict(threadID=1), dict(processID=96), dict(processID=True),
                       dict(threadID=None), dict(machTimestamp=failed["machTimestamp"]),
                       dict(machTimestamp=failed["machTimestamp"]-1_000_001),
                       dict(timestamp="2020-01-01 00:00:28.032159+0000"),
                       dict(bootUUID=str(c.UUID(int=8))), dict(subsystem="other")):
            self.assertNotIn("missing capability", check(seen, dict(reason, **change), failed))

    def test_post_request_window_does_not_require_a_second_interface_addition(self):
        boot, start = str(c.UUID(int=9)), 1577836828
        cause = dict(bootUUID=boot, timestamp="2020-01-01 08:00:28.002000+0800",
                     machTimestamp=111000000, processImagePath="/usr/libexec/wifip2pd",
                     subsystem="com.apple.wifip2pd", processID=95, threadID=1, eventMessage=c.MISSING_AWDL)
        msg = c.AWDL_FAILED+"en5 with error <Apple80211Error Operation Not Supported>"
        fail = dict(cause, timestamp="2020-01-01 08:00:28.002001+0800",
                    machTimestamp=111001000, eventMessage=msg)
        other = dict(fail, eventMessage=msg.replace("en5 ", "en50 "))
        with patch.object(c, "read") as read:
            for before, after in ((start, start), (start, start-1), (start, start+31),
                                  (float("nan"), start), (True, 2), (1<<9000, start)):
                self.assertIsNone(c.peer_desktop(boot, "en5", before, after))
            self.assertIsNone(c.peer_desktop(boot, 'en5"', start, start+1))
            self.assertIsNone(c.peer_desktop("wrong", "en5", start, start+1))
            read.assert_not_called()

            def check(*rows, begin=start, end=start+1):
                read.return_value = b"bad\n" + b"\n".join(json.dumps(row).encode() for row in rows)
                return c.peer_desktop(boot, "en5", begin, end)

            self.assertIn("missing capability", check(fail, cause))
            self.assertEqual(read.call_args.kwargs, {"timeout":8})
            self.assertIsNone(check(cause, fail, end=start+0.002001))
            self.assertIsNone(check(cause, fail, begin=start+0.002002))
            for rows in ((fail,), (cause, cause, fail), (fail, other, cause), (cause, fail, fail),
                         (dict(cause, processID=91), fail), (dict(cause, threadID=3), fail),
                         (dict(cause, machTimestamp=110000999), fail), (dict(cause, bootUUID=str(c.UUID(int=8))), fail)):
                self.assertIn("not attributed", check(*rows))
            for row in (other, dict(fail, eventMessage=msg+" private"), dict(fail, processID=True),
                        dict(fail, processImagePath="/tmp/wifip2pd"), dict(fail, bootUUID=str(c.UUID(int=4)))):
                self.assertIsNone(check(cause, row))

    def test_peer_query_validates_port_and_boot(self):
        boot = str(c.UUID(int=1))
        with patch.object(c, "read", side_effect=[b"{ sec = 1577836800, usec = 1 }", None]) as read:
            self.assertIsNone(c.peer_startup(boot, 'en5"'))
            self.assertIsNone(c.peer_startup("not a UUID", "en5"))
            read.assert_not_called()
            self.assertIsNone(c.peer_startup(boot, "en5"))
            cmd = read.call_args.args
            self.assertIn('eventMessage CONTAINS "en5"', cmd[-1])
            self.assertIn("wifip2pd", cmd[-1])
            self.assertIn("airportd", cmd[-1])

    def test_effective_and_host_settings(self):
        for values, expected in (
                ((None,None,None), "no explicit value observed"),
                ((True,None,None), "enabled"), ((True,True,True), "enabled"),
                ((False,None,False), "disabled"), ((True,False,True), "unknown"),
                ((None,True,True), "unknown"), (ValueError(), "unknown"), (OSError(), "unknown")):
            with patch.object(c, "boolean", side_effect=values) as read:
                self.assertEqual(c.handoff("ClipboardSharingEnabled"), expected)
                if isinstance(values, tuple):
                    self.assertEqual([call.kwargs["scope"] for call in read.call_args_list],
                                     [None,"current","any"])
        with patch.object(c, "boolean", return_value=None) as read:
            c.preferences()
            self.assertEqual({call.args for call in read.call_args_list},
                             {(c.AGENTS[-1], "ActivityAdvertisingAllowed"),
                              (c.AGENTS[-1], "ActivityReceivingAllowed"),
                              (c.AGENTS[-1], "ClipboardSharingEnabled"),
                              ("com.apple.applicationaccess", "allowActivityContinuation"),
                              ("com.apple.applicationaccess", "allowAirDrop")})

    def test_job_listener_blocks_are_scoped_and_unique(self):
        target="gui/501/com.apple.sharingd"
        header=(target+" = {\n\tstate = running\n\tpid = 17\n\tendpoints = {\n").encode()
        names=c.LISTENERS[0]
        def group(name, value=b"1"):
            return b'\t\t"'+name.encode()+b'" = {\n\t\t\tactive = '+value+b'\n\t\t}\n'
        end=b"\t}\n}\n"
        parts=[group(name) for name in names]
        job=header+b"".join(parts)+end
        self.assertEqual(c._listeners(target,job,names),(17,(True,True,True)))
        self.assertIsNone(c._listeners(target.replace("501","502"),job,names))
        for bad in (b"",job[:-3],job.replace(b"17",b"0"),job.replace(b"running",b"exited"),
                    job.replace(b"17",b"17\n\tpid = 18")):
            self.assertIsNone(c._listeners(target,bad,names))
        for block in (b"",parts[0]*2,group(names[0],b"0"),group(names[0],b"1\n\t\t\tactive = 0"),
                      group(names[0]+".extra"),parts[0].split(b"\t\t}")[0]):
            output=header+block+parts[1]+end
            self.assertEqual(c._listeners(target,output,names),(17,(False,True,False)))

    def test_count_only_matching_bluetooth_process_and_explicit_outcomes(self):
        item = {"processID": 779, "processImagePath": "/usr/sbin/bluetoothd",
                "subsystem": "com.apple.bluetooth", "eventMessage": "Started advertising successfully status = 0"}
        rows = [item, dict(item, processID=800), dict(item, processImagePath="arbitrary"),
                dict(item, subsystem="foreign"), dict(item, eventMessage="start advertising error: (null)"),
                dict(item, eventMessage="Failed to start advertising"), dict(item, eventMessage=None),
                dict(item, processID=779.0), {"count": 5}, False]
        rows.extend(dict(item, eventMessage=text) for text in (
            "Stopped advertising successfully, status = 0", "Advertising successful (private)",
            "Started advertising successfully", "Started advertising successfully, status = 0x01",
            "Started advertising successfully status = 0 then failed",
            "Stopped advertising successfully status = 4073",
            "Not started advertising successfully status = 0",
            "Stopped advertising successfully with status = 1 status = 0"))
        report = c.counts(b"bad\n" + b"\n".join(json.dumps(r).encode() for r in rows), 779)
        self.assertEqual(report, {"successful starts": 1, "successful stops": 1, "failed starts": 1})

    def test_uses_current_bluetooth_start_not_earlier_pid(self):
        with patch.object(c, "read", side_effect=[b"Sun Dec 20 20:38:31 2020", None]) as read:
            self.assertIsNone(c.startup(True))
            self.assertIsNone(c.startup(123))
            cmd = read.call_args.args
            self.assertEqual(cmd[cmd.index("--start")+1], "2020-12-20 20:38:31")
            self.assertEqual(cmd[cmd.index("--end")+1], "2020-12-20 20:39:31")
        with patch.object(c, "read", return_value=b"malformed") as read:
            self.assertIsNone(c.startup(123))
            self.assertEqual(read.call_count, 1)

    def test_preference_is_not_an_advertisement_or_an_integer(self):
        pref = Mock()
        for value, status in [(False, "single requested"), (True, "multiple requested"),
                              (0, "unknown"), ("private", "unknown")]:
            pref.read_bytes.return_value = plistlib.dumps({"LE": {"SupportsMultipleAdvertising": value}})
            self.assertEqual(c.single_instance(pref), status)
        pref.read_bytes.return_value = b"bad"
        self.assertEqual(c.single_instance(pref), "unknown")
        pref.read_bytes.side_effect = FileNotFoundError()
        self.assertEqual(c.single_instance(pref), "no override")

    def test_distinguish_radio_and_peer_lifetimes(self):
        def mock(obj, name, **kwargs):
            p = patch.object(obj, name, **kwargs)
            self.addCleanup(p.stop)
            return p.start()
        sample = ("boot", None, True, c.bt.Service(1, 23, True, False))
        svc = mock(c.bt, "sample", return_value=sample)
        health = mock(c.bluetooth_health, "check", return_value=True)
        report = mock(c.peer, "report", return_value={})
        owner = mock(c.peer, "peer_boot", return_value=("boot", 1))
        mock(c.os, "getuid", return_value=501)
        mock(c, "selection", return_value="original")
        mock(c, "single_instance", return_value="single requested")
        mock(c, "agents", return_value=(True, True, True))
        preference = mock(c, "handoff", return_value="enabled")
        log = mock(c, "startup", return_value={"successful starts": 5})
        startup = mock(c, "peer_startup", return_value="ignored as non-Wi-Fi")
        power = mock(c.peer, "powered_controller", return_value=99)
        mock(c.peer, "bluetooth_identity", return_value=99)
        registry = mock(c.peer, "registry", return_value=[{}])
        link = mock(c.peer, "linked_port", return_value=("en5", (1, 2), "OrchardPort"))
        ready = ((10,(True,True,False)), (11,()), (12,(True,)))
        listeners = mock(c, "listeners", return_value=ready)
        pair = mock(c.peer, "peer_identity", return_value=None)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(c.observe(), 77)
            listeners.assert_not_called()
            self.assertEqual(c.observe(handoff_only=True), 0)
            for profile in ("port", "host"):
                with patch.object(c, "selection", return_value=profile), \
                     patch.object(c, "legacy_label", return_value="unconfirmed") as label, \
                     patch.object(c, "port_identity", return_value=(9,10)) as pair_id:
                    with patch.object(c.peer, "powered_controller") as query:
                        self.assertEqual(c.observe(handoff_only=True), 77)
                        query.assert_not_called()
                    label.return_value = c.LABELS[profile]
                    self.assertEqual(c.observe(handoff_only=True), 0)
                    pair_id.side_effect = [(9,10),(11,12)]
                    self.assertEqual(c.observe(handoff_only=True), 77)
            health.return_value = False
            power.reset_mock()
            skipped = io.StringIO()
            with contextlib.redirect_stdout(skipped), patch.object(c, "recent_offers", return_value=None):
                self.assertEqual(c.observe(handoff_only=True, events=True), 77)
            self.assertIn("Bluetooth power not queried: system service health", skipped.getvalue())
            self.assertNotIn("Stable powered Surface Bluetooth:", skipped.getvalue())
            log.assert_not_called()
            power.assert_not_called()
            health.return_value = True
            report.assert_not_called()
            startup.assert_not_called()
            self.assertIn("paste not checked",output.getvalue())
            on = ("enabled",)*5
            for i in range(5):
                off = on[:i]+("disabled",)+on[i+1:]
                with patch.object(c, "preferences", return_value=off):
                    self.assertEqual(c.observe(handoff_only=True), 0 if i==4 else 77)
                with patch.object(c, "preferences", side_effect=[on,off]):
                    self.assertEqual(c.observe(handoff_only=True), 0 if i==4 else 77)
            preference.return_value="disabled"
            self.assertEqual(c.observe(handoff_only=True), 77)
            preference.return_value="enabled"
            link.side_effect=[link.return_value,None]
            self.assertEqual(c.observe(handoff_only=True), 77)
            link.side_effect=None
            for invalid in (None, ((10,(True,False,True)),*ready[1:]),
                            (*ready[:2],(12,(False,)))):
                listeners.return_value=invalid
                self.assertEqual(c.observe(handoff_only=True), 77)
            listeners.side_effect=[ready,((14,ready[0][1]),*ready[1:])]
            self.assertEqual(c.observe(handoff_only=True), 77)
            log.assert_not_called()
            listeners.side_effect = None
            listeners.return_value = ready
            with patch.object(c, "startup", return_value=None):
                self.assertEqual(c.observe(events=True, handoff_only=True), 0)
            startup.assert_not_called()
            pair.return_value = ("awdl0", "OrchardPeerPort", 5, 6)
            self.assertEqual(c.observe(), 77)
            for bits in (0, 1, 3, 258, True, 512, "private"):
                registry.return_value = [dict(OrchardPeerCreateHistory=bits)]
                self.assertEqual(c.observe(), 77)
            registry.return_value = [dict(OrchardPeerCreateHistory=259)]
            self.assertEqual(c.observe(), 0)
            health.return_value = False
            self.assertEqual(c.observe(), 77)
            health.return_value = True
            owner.side_effect = [("boot", 1), ("boot", 2)]
            self.assertEqual(c.observe(), 77)
            owner.side_effect = None
            report.return_value = dict(fusion_trial="auto", **{"auto_"+name: True for name in
                ("late","peer","ready","share","wireless","home36","map","policy","passive","relay")})
            registry.return_value = [dict(OrchardPeerCreateHistory=259, OrchardPeerStartHistory=11)]
            with patch.object(c.peer, "discovery_closed", return_value=True):
                self.assertEqual(c.observe(), 77)
                registry.return_value[0]["OrchardPeerBindHistory"] = 3
                self.assertEqual(c.observe(), 0)
            self.assertEqual(c.observe(), 77)  # Relay needs a discovery filter release.
            report.return_value = {}
            registry.return_value = [dict(OrchardPeerCreateHistory=259)]
            with patch.object(c.peer, "claimed_history", side_effect=[259, 263]):
                self.assertEqual(c.observe(), 77)
            with patch.object(c, "preferences", return_value=on[:4]+("disabled",)):
                self.assertEqual(c.observe(), 77)
            svc.side_effect = [sample, ("other", *sample[1:])]
            startup.reset_mock()
            self.assertEqual(c.observe(events=True), 77)
            startup.assert_called_once_with("boot", "en5")
        self.assertNotIn("ignored as non-Wi-Fi", output.getvalue())
        self.assertNotIn("private", output.getvalue())
        self.assertNotIn("successful starts", output.getvalue())
