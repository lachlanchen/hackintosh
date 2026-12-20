import contextlib
import io
import json
import plistlib
import unittest
from unittest.mock import Mock, patch

import check_continuity as c


class Continuity(unittest.TestCase):
    def test_count_only_matching_bluetooth_process_and_explicit_outcomes(self):
        item = {"processID": 779, "processImagePath": "/usr/sbin/bluetoothd",
                "subsystem": "com.apple.bluetooth", "eventMessage": "Advertising successful (private)"}
        rows = [item, dict(item, processID=800), dict(item, processImagePath="arbitrary"),
                dict(item, subsystem="foreign"), dict(item, eventMessage="start advertising error: (null)"),
                dict(item, eventMessage="Failed to start advertising"), dict(item, eventMessage=None),
                {"count": 5}, False]
        report = c.counts(b"bad\n" + b"\n".join(json.dumps(r).encode() for r in rows), 779)
        self.assertEqual(report, {"successful starts": 1, "failed starts": 1})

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
        mock(c.os, "getuid", return_value=501)
        mock(c, "selection", return_value="original")
        mock(c, "single_instance", return_value="single requested")
        mock(c, "agents", return_value=(True, True, True))
        mock(c, "handoff", return_value="enabled")
        log = mock(c, "startup", return_value={"successful starts": 5})
        mock(c.peer, "powered_controller", return_value=99)
        mock(c.peer, "bluetooth_identity", return_value=99)
        mock(c.peer, "registry", return_value=["private"])
        mock(c.peer, "linked_port", return_value=("en5", (1, 2), "OrchardPort"))
        pair = mock(c.peer, "peer_identity", return_value=None)
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            self.assertEqual(c.observe(), 77)
            log.assert_not_called()
            pair.return_value = ("awdl0", "OrchardPeerPort", 5, 6)
            self.assertEqual(c.observe(), 0)
            svc.side_effect = [sample, ("other", *sample[1:])]
            self.assertEqual(c.observe(events=True), 77)
        self.assertNotIn("private", output.getvalue())
        self.assertNotIn("successful starts", output.getvalue())
