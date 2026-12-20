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
