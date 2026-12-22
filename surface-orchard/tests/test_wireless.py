from hashlib import sha256
import plistlib
import runpy
import unittest
from unittest.mock import patch
from uuid import UUID

import stage_home as home
import stage_wireless as wifi
from stage_daily import direct_profiles


class WirelessImage(unittest.TestCase):
    def test_comparison_permits_only_two_arguments_and_one_uuid(self):
        old = bytearray(0x6000)
        old[0x488:0x498] = UUID(wifi.HOME_UUID).bytes
        old[0x52bf:0x52c4] = bytes.fromhex("bf20000000")
        old[0x53e7:0x53ec] = bytes.fromhex("be20000000")
        new = old.copy()
        new[0x488:0x498] = UUID(wifi.WIRELESS_UUID).bytes
        new[0x52c0] = new[0x53e8] = 0x80
        self.assertRaises(ValueError, wifi.verify_change, old, new)
        with patch.object(home, "BINARY", sha256(old).hexdigest()):
            with patch.object(wifi, "BINARY", sha256(new).hexdigest()):
                wifi.verify_change(old, new)
            for pos in (0, 0x487, 0x488, 0x498, 0x52be, 0x52bf, 0x52c0, 0x52c4,
                        0x53e6, 0x53e7, 0x53e8, 0x53eb, 0x53ec, -1):
                bad = new.copy()
                bad[pos] ^= 0xa0
                with self.subTest(pos=pos), patch.object(wifi, "BINARY", sha256(bad).hexdigest()):
                    self.assertRaises(ValueError, wifi.verify_change, old, bad)

    def test_only_radio_changes_in_pinned_home_tree(self):
        key = home.lease.base.WIFI_BIN
        config = plistlib.dumps({})
        source = {str(i):"a"*64 for i in range(389)}
        source.update({key:home.BINARY, "Cache.efi":home.CACHE[1], "config.plist":sha256(config).hexdigest()})
        expected = source | {key:wifi.BINARY}
        self.assertRaises(ValueError, wifi.project, source, config)
        digest = home.lease.base.fingerprint
        with (patch.object(home, "TREE", digest(source)), patch.object(wifi, "TREE", digest(expected)),
              patch.object(home.lease, "check_picker") as picker):
            self.assertEqual(wifi.project(source, config), expected)
            picker.assert_called_once_with({})
            for field in ("Cache.efi", key, "config.plist", "0"):
                self.assertRaises(ValueError, wifi.project, source | {field:"b"*64}, config)
            self.assertRaises(ValueError, wifi.project, source, config + b" ")
            self.assertEqual(source[key], home.BINARY)

    def test_cli_entry_matches_the_additive_writer(self):
        trial = runpy.run_path(wifi.__file__)["WIRELESS"]
        published, tree, _ = direct_profiles()["wifi"]
        self.assertIs(type(trial), type(published))
        self.assertEqual(trial, published)
        self.assertEqual(tree, wifi.TREE)
        self.assertNotEqual(trial.profile, home.HOME.profile)

    def test_only_controller_reference_methods_can_be_added(self):
        old = {"method_" + str(i) for i in range(1082)}
        new = old | wifi.CONTROLLER
        self.assertEqual(len(new), 1084)
        wifi.controller_imports(old, new)
        for name in (*wifi.CONTROLLER, "method_0"):
            self.assertRaises(ValueError, wifi.controller_imports, old, (new - {name}) | {"foreign"})
        self.assertRaises(ValueError, wifi.controller_imports, old, new | {"foreign"})
        self.assertRaises(ValueError, wifi.controller_imports, new, new)

    def test_ready_adds_exactly_one_paired_reader_and_one_radio_to_share(self):
        self.assertEqual(direct_profiles()["ready"], (wifi.READY, wifi.READY_TREE, wifi.check_ready))
        self.assertNotEqual(wifi.READY.profile, wifi.SHARE.profile)
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"f"*64 for i in range(389)}
        source.update({radio:wifi.SHARE_BINARY, "Cache.efi":home.CACHE[1], "config.plist":sha256(data).hexdigest()})
        expected = source | {radio:wifi.READY_BINARY, "Cache.efi":wifi.READY_CACHE[1]}
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "SHARE_TREE", digest(source)),
              patch.object(wifi, "READY_TREE", digest(expected)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, ready=True), expected)
            for field in (radio, "Cache.efi", "config.plist", "0"):
                self.assertRaises(ValueError, wifi.project, source | {field:"a"*64}, data, ready=True)
            for field in (radio, "Cache.efi"):
                with patch.object(wifi, "READY_TREE", digest(expected | {field:source[field]})):
                    self.assertRaises(ValueError, wifi.project, source, data, ready=True)
            self.assertRaises(ValueError, wifi.project, source, data, share=True, ready=True)
            self.assertRaises(ValueError, wifi.project, source, data + b" ", ready=True)
            self.assertEqual(source[radio], wifi.SHARE_BINARY)
            self.assertEqual(source["Cache.efi"], home.CACHE[1])

    def test_peer_preserves_ready_except_for_the_reader_board_and_radio(self):
        self.assertEqual(direct_profiles()["peer"], (wifi.PEER, wifi.PEER_TREE, wifi.check_peer))
        self.assertNotEqual(wifi.PEER.profile, wifi.READY.profile)
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"f"*64 for i in range(388)}
        source.update({radio:wifi.READY_BINARY, "Cache.efi":wifi.READY_CACHE[1], "config.plist":sha256(data).hexdigest(),
                       wifi.GPU_BIN:wifi.ONE[1]})
        expected = source | {radio:wifi.PEER_BINARY, "Cache.efi":wifi.PEER_CACHE[1], wifi.GPU_BIN:wifi.CAPTURE[1]}
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "READY_TREE", digest(source)),
              patch.object(wifi, "PEER_TREE", digest(expected)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, peer=True), expected)
            for key in (radio, "Cache.efi", "config.plist", "0", wifi.GPU_BIN):
                self.assertRaises(ValueError, wifi.project, source | {key:"a"*64}, data, peer=True)
            for key in (radio, "Cache.efi", wifi.GPU_BIN):
                with patch.object(wifi, "PEER_TREE", digest(expected | {key:source[key]})):
                    self.assertRaises(ValueError, wifi.project, source, data, peer=True)
            for other in ("share", "ready"):
                self.assertRaises(ValueError, wifi.project, source, data, peer=True, **{other:True})

    def test_run_loads_only_opencore_with_peer_board_and_independent_station(self):
        self.assertEqual(direct_profiles()["run"], (wifi.RUN, wifi.RUN_TREE, wifi.check_run))
        self.assertEqual(wifi.RUN.shortcut, b"if chainloader /SB2/run/OpenCore.efi; then\n  boot\nfi\n")
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"a"*64 for i in range(388)}
        source.update({radio:wifi.PEER_BINARY, "Cache.efi":wifi.PEER_CACHE[1],
                       "config.plist":sha256(data).hexdigest(), wifi.GPU_BIN:wifi.CAPTURE[1]})
        expected = source | {radio:wifi.RUN_BINARY}
        del expected["Cache.efi"]
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "PEER_TREE", digest(source)),
              patch.object(wifi, "RUN_TREE", digest(expected)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, run=True), expected)
            self.assertIn("Cache.efi", source)
            for key in (radio, "Cache.efi", "config.plist", "0", wifi.GPU_BIN):
                self.assertRaises(ValueError, wifi.project, source | {key:"b"*64}, data, run=True)
            for other in ("peer", "share", "ready"):
                self.assertRaises(ValueError, wifi.project, source, data, run=True, **{other:True})

    def test_visit_changes_only_run_radio(self):
        self.assertEqual(direct_profiles()["visit"], (wifi.VISIT, wifi.VISIT_TREE, wifi.check_visit))
        self.assertEqual(wifi.desktop("visit.cfg"), (wifi.VISIT, wifi.check_visit))
        self.assertEqual(wifi.desktop("run.cfg"), (wifi.RUN, wifi.check_run))
        self.assertRaises(ValueError, wifi.desktop, "peer.cfg")
        self.assertEqual(wifi.VISIT.shortcut, b"if chainloader /SB2/visit/OpenCore.efi; then\n  boot\nfi\n")
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"a"*64 for i in range(388)}
        source.update({radio:wifi.RUN_BINARY, "config.plist":sha256(data).hexdigest(),
                       wifi.GPU_BIN:wifi.CAPTURE[1]})
        result = source | {radio:wifi.VISIT_BINARY}
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "RUN_TREE", digest(source)),
              patch.object(wifi, "VISIT_TREE", digest(result)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, visit=True), result)
            self.assertRaises(ValueError, wifi.project, source, data + b" ", visit=True)
            for key in (radio, "Cache.efi", "config.plist", "0", wifi.GPU_BIN):
                self.assertRaises(ValueError, wifi.project, source | {key:"b"*64}, data, visit=True)
            for other in ("run", "peer", "share", "ready"):
                self.assertRaises(ValueError, wifi.project, source, data, visit=True, **{other:True})

    def test_steady_changes_only_visit_radio_and_chainloads_directly(self):
        self.assertEqual(direct_profiles()["steady"], (wifi.STEADY, wifi.STEADY_TREE, wifi.check_steady))
        self.assertEqual(wifi.desktop("steady.cfg"), (wifi.STEADY, wifi.check_steady))
        self.assertEqual(wifi.STEADY.shortcut, b"if chainloader /SB2/steady/OpenCore.efi; then\n  boot\nfi\n")
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"a"*64 for i in range(388)}
        source.update({radio:wifi.VISIT_BINARY, "config.plist":sha256(data).hexdigest(),
                       wifi.GPU_BIN:wifi.CAPTURE[1]})
        result = source | {radio:wifi.STEADY_BINARY}
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "VISIT_TREE", digest(source)),
              patch.object(wifi, "STEADY_TREE", digest(result)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, steady=True), result)
            self.assertRaises(ValueError, wifi.project, source, data + b" ", steady=True)
            for key in (radio, "Cache.efi", "config.plist", "0", wifi.GPU_BIN):
                self.assertRaises(ValueError, wifi.project, source | {key:"b"*64}, data, steady=True)
            for other in ("visit", "run", "peer", "share", "ready"):
                self.assertRaises(ValueError, wifi.project, source, data, steady=True, **{other:True})

    def test_relay_changes_only_the_two_reviewed_executables(self):
        self.assertEqual(direct_profiles()["relay"], (wifi.RELAY, wifi.RELAY_TREE, wifi.check_relay))
        self.assertEqual(wifi.desktop("relay.cfg"), (wifi.RELAY, wifi.check_relay))
        self.assertEqual(wifi.RELAY.shortcut, b"if chainloader /SB2/relay/OpenCore.efi; then\n  boot\nfi\n")
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"a"*64 for i in range(388)}
        source.update({radio:wifi.STEADY_BINARY, "config.plist":sha256(data).hexdigest(),
                       wifi.GPU_BIN:wifi.CAPTURE[1]})
        result = source | {radio:wifi.RELAY_BINARY, wifi.GPU_BIN:wifi.POWER_STATE[1]}
        digest = home.lease.base.fingerprint
        with (patch.object(wifi, "STEADY_TREE", digest(source)),
              patch.object(wifi, "RELAY_TREE", digest(result)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, relay=True), result)
            for key in (radio, "Cache.efi", "config.plist", "0", wifi.GPU_BIN):
                self.assertRaises(ValueError, wifi.project, source | {key:"b"*64}, data, relay=True)
            for other in ("visit", "run", "peer", "share", "ready", "steady"):
                self.assertRaises(ValueError, wifi.project, source, data, relay=True, **{other:True})
            with patch.object(wifi, "RELAY_TREE", digest(source | {radio:wifi.RELAY_BINARY})):
                self.assertRaises(ValueError, wifi.project, source, data, relay=True)

    def test_share_changes_only_the_radio_of_the_wireless_trial(self):
        trial, pin, verify = direct_profiles()["share"]
        self.assertEqual((trial, pin, verify), (wifi.SHARE, wifi.SHARE_TREE, wifi.check_share))
        self.assertNotEqual(trial.profile, wifi.WIRELESS.profile)
        data = plistlib.dumps({})
        radio = home.lease.base.WIFI_BIN
        source = {str(i):"a"*64 for i in range(389)}
        source.update({radio:wifi.BINARY, "Cache.efi":home.CACHE[1], "config.plist":sha256(data).hexdigest()})
        result = source | {radio:wifi.SHARE_BINARY}
        fingerprint = home.lease.base.fingerprint
        with (patch.object(wifi, "TREE", fingerprint(source)),
              patch.object(wifi, "SHARE_TREE", fingerprint(result)), patch.object(home.lease, "check_picker")):
            self.assertEqual(wifi.project(source, data, share=True), result)
            self.assertRaises(ValueError, wifi.project, source, data)
            for key in (radio, "Cache.efi", "config.plist", "9"):
                self.assertRaises(ValueError, wifi.project, source | {key:"0"*64}, data, share=True)
            self.assertRaises(ValueError, wifi.project, source, data + b" ", share=True)
            self.assertEqual(source[radio], wifi.BINARY)
