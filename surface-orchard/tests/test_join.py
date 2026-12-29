"""The Join upgrade must keep the working Wake boot reachable."""
from hashlib import sha256
import json
from pathlib import Path
import unittest
from unittest.mock import Mock, patch
from uuid import UUID

import independent_devices as devices
import join_startup as install
import peer_start
import stage_join as join
import stage_daily as daily
import stage_wireless
from stage_daily import fingerprint


class Join(unittest.TestCase):
    def test_new_automatic_radios_are_registered_outside_the_boot_tree(self):
        profiles = daily.direct_profiles()
        names = list(profiles)
        # Host uses a previous station. Wake is the first automatic
        # HS06 build with the transition network parser in the driver.
        radios = []
        for name in names[names.index("wake"):]:
            key = name + ".cfg"
            with self.subTest(profile=key):
                self.assertIn(key, devices.DESKTOP)
                self.assertIn(key, devices.POWER_PROFILES)
                self.assertIn(key, peer_start.BIND_PROFILES)
                trial, _, check = profiles[name]
                self.assertEqual(stage_wireless.desktop(key), (trial, check))
                radios.append(UUID(devices.DESKTOP[key]).hex)
        station = (Path(__file__).resolve().parents[1] / "hotspot/Station.swift").read_text()
        mixed = station.split("static func supportsTransition(", 1)[1].split("return [", 1)[1]
        ids, _ = json.JSONDecoder().raw_decode("[" + mixed)
        self.assertCountEqual(ids, radios)
        for file, marker in (("menu/AutoJoin.swift", "static let independent:"),
                             ("radio/BootBluetooth.swift", "static let hostStations:")):
            source = (Path(__file__).resolve().parents[1] / file).read_text()
            raw = source.split(marker, 1)[1].split("= [", 1)[1]
            registered, _ = json.JSONDecoder().raw_decode("[" + raw)
            self.assertTrue(set(radios) <= set(registered), file)
            self.assertEqual(len(set(registered)), len(registered), file)

    def test_future_station_keeps_working_devices_even_with_new_profile_pin(self):
        fixed = {str(i): "1"*64 for i in range(386)}
        fixed.update({key: "2"*64 for key in ("config.plist", "Bluetooth", "Video", "TypeCover")})
        pair = {join.review.WIFI_BIN: join.RADIO, join.review.GPU_BIN: join.POWER_LIMITS[1]}
        files = fixed | pair
        with patch.object(daily, "DAILY_DEVICES", fingerprint(fixed)):
            for slug in ("host", "wake", "join", "future"):
                daily.check_daily_devices(slug, files)
                for key in ("config.plist", "Bluetooth", "Video", "TypeCover"):
                    bad = files | {key: "9" * 64}
                    self.assertRaisesRegex(ValueError, "Daily devices", daily.check_daily_devices, slug, bad)
                for key in pair:
                    changed = files.copy()
                    del changed[key]
                    self.assertRaises(ValueError, daily.check_daily_devices, slug, changed)
                    daily.check_daily_devices(slug, files | {key: "9"*64})
            wrong = files | {"Bluetooth": "7"*64}
            profile = join.mesh.JOIN
            with (patch.object(daily, "verify_inputs", return_value=(1, {}, None, None)),
                  patch.object(daily, "direct_profiles", return_value={"join": (profile, fingerprint(wrong), Mock())}),
                  patch.object(daily, "publish_verified") as publish):
                self.assertRaisesRegex(ValueError, "Daily devices", daily.add_profile, Path("usb"), None,
                                       profile, wrong, Mock())
                publish.assert_not_called()

    def test_shortcut_and_all_earlier_fallback_trees_checked_before_publish(self):
        root = Path("test-only")
        profiles = daily.direct_profiles()
        chain = daily.automatic_chain(profiles)
        self.assertEqual(chain["reply"], "flow")
        self.assertEqual(chain["flow"], "join")
        self.assertEqual(chain["join"], "wake")
        self.assertEqual(chain["wake"], "host")
        self.assertEqual(chain["host"], "port")
        self.assertEqual(daily.automatic_chain(profiles | {"future": None})["future"], "reply")
        files, shortcuts = {}, {}
        for slug, (trial, _, verify) in list(profiles.items()):
            files[slug + "/x"] = "1"*64
            profiles[slug] = (trial, fingerprint({"x": "1"*64}), verify)
            shortcuts[root / (slug + ".cfg")] = sha256(trial.shortcut).hexdigest()
        with patch.object(daily, "check_daily_devices"):
            for target in chain:
                daily.check_fallbacks(root, profiles, target, files, shortcuts)
                name = target
                for _ in range(len(chain)):
                    if name not in chain:
                        break
                    name = chain[name]
                    with self.subTest(profile=target, fallback=name):
                        self.assertRaises(ValueError, daily.check_fallbacks, root, profiles, target,
                                          files | {name+"/x": "2"*64}, shortcuts)
                        self.assertRaises(ValueError, daily.check_fallbacks, root, profiles, target,
                                          files, shortcuts | {root/(name+".cfg"): None})
                self.assertNotIn(name, chain)

    def test_only_two_executables_can_change(self):
        radio, gpu = join.review.WIFI_BIN, join.review.GPU_BIN
        original = {str(i): "1" * 64 for i in range(390)}
        original.update({radio: join.wake.RADIO, gpu: join.wake.POWER_SETTLE[1]})
        expected = original | {radio: join.RADIO, gpu: join.POWER_LIMITS[1]}
        with patch.object(join.mesh, "WAKE_TREE", fingerprint(original)), \
                patch.object(join.mesh, "JOIN_TREE", fingerprint(expected)):
            self.assertEqual(join.project(original, expected[radio], expected[gpu]), expected)
            for base, wifi, board in ((original, original[radio], expected[gpu]),
                                      (original, expected[radio], original[gpu]),
                                      (original | {"2": "3"*64}, expected[radio], expected[gpu])):
                self.assertRaises(ValueError, join.project, base, wifi, board)
        self.assertEqual(original[radio], join.wake.RADIO)
        self.assertRaises(ValueError, join.helper, "../request-peer")

    def test_upgrade_reverts_each_partial_change_but_never_reloads(self):
        for fault in ("before", "power", "bluetooth", "menu", "verify", "after", None):
            with self.subTest(fault=fault):
                calls = []

                def stage(name):
                    def record(*args, **kwargs):
                        calls.append(name)
                        if name == fault:
                            raise ValueError(name)
                    return record

                def guard():
                    stage("after" if calls else "before")()

                first, second = Mock(), Mock()
                first.run.side_effect = stage("power")
                second.run.side_effect = stage("bluetooth")
                jobs = ((first, "", None), (second, "", None))
                with (patch.object(install, "JOBS", jobs), patch.object(install, "ready", stage("verify")),
                      patch.object(install, "menu_state", return_value=(install.defaults.WAKE_MENU, None)),
                      patch.object(install.menu, "install", side_effect=stage("menu")) as change,
                      patch.object(install, "restore") as restore):
                    args = ({first: "one", second: "two"}, "new", guard)
                    if fault:
                        self.assertRaisesRegex(ValueError, fault, install.replace, *args)
                        self.assertEqual(restore.call_count, int(fault != "before"))
                    else:
                        install.replace(*args)
                        restore.assert_not_called()
                        self.assertEqual(calls, ["before", "power", "bluetooth", "menu", "verify", "after"])
                    if "menu" in calls:
                        change.assert_called_once_with("new", restart=False)

    def test_restore_validates_all_backups_before_touching_the_menu(self):
        prior = Path("prior")
        with (patch.object(install, "menu_state", return_value=(install.defaults.JOIN_MENU, prior)),
              patch.object(install.menu, "verify", return_value=b"archive"),
              patch.object(install.defaults, "WAKE_MENU", install.sha256(b"archive").hexdigest()),
              patch.object(install, "digest", return_value="new"),
              patch.object(install.wake, "installed"),
              patch.object(install.station, "signed"),
              patch.object(install.power, "verify", side_effect=[None, ValueError("changed")]),
              patch.object(install.menu, "install") as menu,
              patch.object(install.bt, "run") as bt,
              patch.object(install.power, "run") as power):
            self.assertRaisesRegex(ValueError, "changed", install.restore)
            menu.assert_not_called()
            power.assert_not_called()
            bt.assert_not_called()

    def test_restore_most_recent_version_or_stop(self):
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as tmp:
            helper = Path(tmp)/"boot-power"
            helper.write_bytes(b"v3")
            pin = install.sha256(b"v3").hexdigest()
            backup = helper.with_name("boot-power-v3")
            helper.with_name("boot-power-v2").write_bytes(b"v2")
            args = (helper, "boot-power", ("v1", "v2", pin))
            self.assertEqual(install.power.prior(*args, "upgrade"), (backup, pin))
            backup.symlink_to("missing")
            self.assertEqual(install.power.prior(*args, "restore"), (backup, pin))
            self.assertRaises(ValueError, install.power.verify,
                              backup, pin, 0o755)
