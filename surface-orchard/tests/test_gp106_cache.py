import struct
import sys
from pathlib import Path
import unittest
from hashlib import sha256
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gp106_cache as cache
from check_gp106_cache import verify


class FirmwareApplicationTests(unittest.TestCase):
    header = 0x80
    optional = header + 24
    section = optional + 240

    def setUp(self):
        app = bytearray(1024)
        app[:2] = b"MZ"
        struct.pack_into("<I", app, 60, self.header)
        struct.pack_into("<4sHH12xH", app, self.header, b"PE\0\0", 0x8664, 1, 240)
        struct.pack_into("<H", app, self.optional, 0x20b)
        struct.pack_into("<I", app, self.optional + 16, 0x1000)
        struct.pack_into("<I", app, self.optional + 60, 512)
        struct.pack_into("<H", app, self.optional + 68, 10)
        struct.pack_into("<I", app, self.optional + 108, 16)
        struct.pack_into("<4I", app, self.section + 8, 300, 0x1000, 512, 512)
        struct.pack_into("<I", app, self.section + 36, 0x60000020)
        verify(app)
        self.app = app

    def refuse(self, offset, value, kind="<I"):
        app = self.app[:]
        struct.pack_into(kind, app, offset, value)
        with self.assertRaises(ValueError):
            verify(app)

    def test_not_a_driver_or_importer(self):
        for subsystem in (2, 3, 11, 12):
            self.refuse(self.optional + 68, subsystem, "<H")
        for slot in (0, 1, 9, 11, 12, 13, 14):
            self.refuse(self.optional + 112 + 8*slot, 0x1000)
            self.refuse(self.optional + 116 + 8*slot, 1)

    def test_cache_invocation_is_separate_from_direct_clock(self):
        app = bytes(self.app)
        with self.assertRaises(ValueError):
            cache.clock_files("empty", app)
        with patch.object(cache, "APP_HASH", sha256(app).hexdigest()):
            regular = cache.clock_files("direct", app)
            self.assertEqual(regular, {"gpu/check": cache.CLOCK_CHECK, "gpu/cache.efi": app})
            self.assertEqual(regular, cache.clock_files("return", app))
            for label in ("empty", "short", "fixture", "absent"):
                files = cache.clock_files(label, app)
                self.assertEqual(files.pop("boot/grub/grub.cfg"), b"configfile /gpu/check\n")
                self.assertEqual(files, regular if label != "absent" else {"gpu/check": cache.CLOCK_CHECK})
            with self.assertRaises(ValueError):
                cache.clock_files("other", app)
        self.assertEqual(cache.CLOCK_CHECK.splitlines()[-1], b"configfile /clock.cfg")
        self.assertEqual(cache.CLOCK_CHECK.count(b"chainloader "), 1)
        for label in ("empty", "../fixture", "short,invalid"):
            with self.assertRaises(ValueError):
                cache.virtual_card(label)

    def test_home_cli_and_import_use_one_reviewed_trial_type(self):
        from dataclasses import replace
        import runpy
        import stage_home as home
        from stage_daily import direct_profiles
        cli = runpy.run_path(home.__file__)["HOME"]
        reviewed, tree, _ = direct_profiles()["home"]
        self.assertIs(type(cli), type(reviewed))
        self.assertEqual(cli, reviewed)
        self.assertEqual(tree, home.TREE)
        for wrong in (replace(cli, slug="clock"), replace(cli, revision="-2")):
            with self.assertRaises(ValueError):
                _ = wrong.shortcut

    def test_home_remains_direct_and_never_shows_a_digest(self):
        import stage_home as home
        app = bytes(self.app)
        self.assertRaises(ValueError, cache.home_files, "fixture", app)
        with patch.object(home, "CACHE", (len(app), sha256(app).hexdigest())):
            self.assertRaises(ValueError, cache.home_files, "direct", app)
            self.assertRaises(ValueError, cache.home_files, "return", app)
            for label in ("absent", *cache.EXPECTED):
                files = cache.home_files(label, app)
                cfg = files.pop("home.cfg")
                self.assertEqual(files, {} if label == "absent" else {"SB2/home/Cache.efi": app})
                self.assertEqual(cfg, home.HOME.shortcut)
                self.assertEqual(cfg.count(b"chainloader "), 2)
                self.assertIn(b"sleep --interruptible 5\n", cfg)
                self.assertNotIn(b"menuentry", cfg)
                self.assertTrue(cfg.endswith(b"if chainloader /SB2/home/OpenCore.efi; then\n  boot\nfi\n"))
                serial = cache.REPORT + cache.EXPECTED[label] + b"\n" if label != "absent" else b""
                if label == "fixture":
                    with self.assertRaises(ValueError):
                        cache.check_return(label, serial + cache.HOME_RESUME, b"", home=True)
                    serial += cache.GEOMETRY + b"\n"
                cache.check_return(label, serial + cache.HOME_RESUME, b"", home=True)
                for wrong in (serial, cache.HOME_RESUME*2, cache.RESUME,
                              serial + b"Cache SHA256: " + cache.HOME_RESUME,
                              serial + cache.GEOMETRY + b"\n" + cache.HOME_RESUME):
                    with self.assertRaises(ValueError):
                        cache.check_return(label, wrong, b"", home=True)

    def test_wifi_uses_only_its_own_cache_and_loader(self):
        import stage_home as home
        import stage_wireless as wifi
        from stage_daily import direct_profiles
        trial, pin, _ = direct_profiles()["wifi"]
        self.assertEqual((trial, pin), (wifi.WIRELESS, wifi.TREE))
        app = bytes(self.app)
        with patch.object(home, "CACHE", (len(app), sha256(app).hexdigest())):
            for label in ("absent", *cache.EXPECTED):
                files = cache.home_files(label, app, wireless=True)
                cfg = files.pop("wifi.cfg")
                self.assertEqual(files, {} if label == "absent" else {"SB2/wifi/Cache.efi": app})
                self.assertEqual(cfg, trial.shortcut)
                self.assertEqual(cfg, home.HOME.shortcut.replace(b"/home/", b"/wifi/").replace(
                    cache.HOME_RESUME, cache.WIFI_RESUME))
                expected = cache.EXPECTED.get(label)
                serial = cache.REPORT + expected + b"\n" if expected else b""
                if label == "fixture":
                    serial += cache.GEOMETRY + b"\n"
                cache.check_return(label, serial + cache.WIFI_RESUME, b"", home=True, wireless=True)
                for marker in (b"", cache.HOME_RESUME, cache.WIFI_RESUME*2, cache.RESUME,
                               cache.WIFI_RESUME + cache.HOME_RESUME):
                    with self.assertRaises(ValueError):
                        cache.check_return(label, serial + marker, b"", home=True, wireless=True)

    def test_share_cache_does_not_fall_back_to_another_loader(self):
        import stage_home as home
        import stage_wireless as wifi
        from stage_daily import direct_profiles
        trial, pin, _ = direct_profiles()["share"]
        self.assertEqual((trial, pin), (wifi.SHARE, wifi.SHARE_TREE))
        app = bytes(self.app)
        opts = dict(home=True, wireless=True, share=True)
        with patch.object(home, "CACHE", (len(app), sha256(app).hexdigest())):
            self.assertRaises(ValueError, cache.home_files, "empty", app, share=True)
            for label in ("absent", *cache.EXPECTED):
                files = cache.home_files(label, app, wireless=True, share=True)
                cfg = files.pop("share.cfg")
                self.assertEqual(files, {} if label == "absent" else {"SB2/share/Cache.efi": app})
                self.assertEqual(cfg, trial.shortcut)
                self.assertEqual(cfg, wifi.WIRELESS.shortcut.replace(b"/wifi/", b"/share/").replace(
                    cache.WIFI_RESUME, cache.SHARE_RESUME))
                report = cache.EXPECTED.get(label)
                serial = cache.REPORT + report + b"\n" if report else b""
                if label == "fixture":
                    serial += cache.GEOMETRY + b"\n"
                cache.check_return(label, serial + cache.SHARE_RESUME, b"", **opts)
                for marker in (b"", cache.HOME_RESUME, cache.WIFI_RESUME, cache.SHARE_RESUME * 2,
                               cache.RESUME, cache.SHARE_RESUME + cache.WIFI_RESUME):
                    self.assertRaises(ValueError, cache.check_return, label, serial + marker, b"", **opts)

    def test_ready_uses_only_the_packing_reader_and_its_own_loader(self):
        import stage_wireless as wifi
        app = bytes(self.app)
        options = dict(home=True, wireless=True, share=True, ready=True)
        marker = cache.READY_RESUME
        with patch.object(wifi, "READY_CACHE", (len(app), sha256(app).hexdigest())):
            self.assertRaises(ValueError, cache.home_files, "empty", app, wireless=True, ready=True)
            self.assertRaises(ValueError, cache.home_files, "fixture", app, wireless=True, share=True)
            for name in ("absent", *cache.EXPECTED):
                files = cache.home_files(name, app, wireless=True, share=True, ready=True)
                cfg = files.pop("ready.cfg")
                self.assertEqual(cfg, wifi.READY.shortcut)
                self.assertEqual(cfg, wifi.SHARE.shortcut.replace(b"/share/", b"/ready/").replace(
                    cache.SHARE_RESUME, marker))
                self.assertEqual(files, {} if name == "absent" else {"SB2/ready/Cache.efi": app})
                serial = b"" if name == "absent" else cache.REPORT + cache.EXPECTED[name] + b"\n"
                if name == "fixture":
                    serial += cache.GEOMETRY + b"\n"
                    self.assertRaises(ValueError, cache.check_return, name, serial + marker, b"", **options)
                    serial += cache.PACKING + b"\n"
                cache.check_return(name, serial + marker, b"", **options)
                for wrong in (b"", cache.SHARE_RESUME, marker*2, marker+cache.WIFI_RESUME,
                              cache.PACKING+b"\n"+marker, marker+cache.PACKING):
                    self.assertRaises(ValueError, cache.check_return, name, serial+wrong, b"", **options)

    def test_peer_provisions_only_virtual_media_and_requires_its_own_reader(self):
        import stage_wireless as wifi
        import gp106_capture as slot
        app = bytes(self.app)
        options = dict(wireless=True, share=True, ready=True, peer=True)
        self.assertRaises(ValueError, cache.home_files, "fixture", app, **options)
        with patch.object(wifi, "PEER_CACHE", (len(app), sha256(app).hexdigest())):
            for name in ("absent", *cache.EXPECTED):
                files = cache.home_files(name, app, **options)
                self.assertEqual(files.pop(slot.NAME), slot.ARMED)
                self.assertEqual(files.pop("peer.cfg"), wifi.PEER.shortcut)
                self.assertTrue(wifi.PEER.shortcut.endswith(b"if chainloader /SB2/peer/OpenCore.efi; then\n  boot\nfi\n"))
                self.assertEqual(files, {} if name == "absent" else {"SB2/peer/Cache.efi": app})
                serial = b"" if name == "absent" else cache.REPORT + cache.EXPECTED[name] + b"\n"
                if name == "fixture":
                    serial += cache.GEOMETRY + b"\n" + cache.PACKING + b"\n"
                cache.check_return(name, serial + cache.PEER_RESUME, b"", home=True, **options)
                self.assertRaises(ValueError, cache.check_return, name, serial + cache.READY_RESUME, b"",
                                  home=True, **options)
            self.assertRaises(ValueError, cache.home_files, "empty", app, peer=True)

    def test_grub_must_return_with_only_the_expected_report(self):
        stamp = b"0" * 64
        digest = b"Cache SHA256: " + stamp + b"\r\n"
        for label in ("direct", "return", "absent", *cache.EXPECTED):
            expected = cache.EXPECTED.get(label)
            serial = cache.REPORT + expected + b"\r\n" if expected else b""
            if label == "fixture":
                serial += digest
            if label not in ("direct", "return"):
                with self.assertRaises(ValueError):
                    cache.check_return(label, serial, stamp)
                if expected:
                    with self.assertRaises(ValueError):
                        cache.check_return(label, cache.RESUME + b"\n" + serial, stamp)
                serial += cache.RESUME + b"\n"
            cache.check_return(label, serial, stamp)
            for extra in (cache.REPORT, digest, cache.RESUME, b"x" * (1024*1024+1)):
                with self.assertRaises(ValueError):
                    cache.check_return(label, serial + extra, stamp)
            if expected:
                with self.assertRaises(ValueError):
                    cache.check_return(label, b"", stamp)
        with self.assertRaises(ValueError):
            result = cache.REPORT + cache.EXPECTED["fixture"] + b"\r\n" + digest + cache.RESUME
            cache.check_return("fixture", result, b"1" * 64)

    def test_single_file_backed_entry(self):
        self.refuse(self.section + 36, 0xe0000020)
        self.refuse(self.section + 36, 0x40000040)
        self.refuse(self.optional + 16, 0x1000 + 300)
        self.refuse(self.section + 20, 0)
        self.refuse(self.section + 16, 0)
        self.refuse(self.section + 12, 0xfffffff0)
        start = self.section
        self.app[start + 40:start + 80] = self.app[start:start + 40]
        self.refuse(self.header + 6, 2, "<H")

    def test_truncation(self):
        self.refuse(60, 0xffffffff)
        self.refuse(self.optional + 60, 128)
        for n in range(len(self.app)):
            with self.assertRaises(ValueError):
                verify(self.app[:n])
