from contextlib import ExitStack, redirect_stderr, redirect_stdout
from io import StringIO
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_defaults as defaults
import orchard_setup


class DefaultTests(unittest.TestCase):
    def test_usb_work_default_and_manual_payload(self):
        import stage_fusion as base
        import stage_owner as owner
        import stage_dock as dock
        import stage_one as one
        import stage_work as work
        import stage_native as native
        from stage_front_id import Choice, MENU_REVISIONS, WORK_MENUS

        with tempfile.TemporaryDirectory() as tmp, redirect_stdout(StringIO()) as out:
            root = Path(tmp).resolve()
            boot = {}
            for name in defaults.BOOT_FILES:
                path = root/name
                path.parent.mkdir(parents=True,exist_ok=True)
                path.write_bytes(name.encode())
                boot[name] = defaults.digest(path)
            for slug in ("work", "native", "proof", "step", "bridge", "dock", "one"):
                (root/"SB2"/slug).mkdir(parents=True)
            for slug in WORK_MENUS:
                (root/(slug+".cfg")).write_bytes(Choice(slug,"","",MENU_REVISIONS[slug]).shortcut)
            (root/"work.cfg").write_bytes(work.WORK.shortcut)
            fallback = root/"native.cfg"
            fallback.write_bytes(native.NATIVE.shortcut)
            fallback_files = {str(i):"f"*64 for i in range(385)}
            daily = {str(i):"a"*64 for i in range(388)}
            manual = {str(i):"b"*64 for i in range(391)}
            proposed = manual | {"extra":"c"*64}
            wireless = proposed | {"0": "d"*64}
            share = proposed | {"0": "e"*64}
            ready = proposed | {"0": "f"*64, "extra":"b"*64}
            peer = proposed | {"0": "0"*64, "extra":"a"*64}
            identity = root.stat().st_dev, "volume"
            with patch.object(base, "volume_identity", return_value=identity) as mounted, \
                 patch.object(defaults, "BOOT_FILES", boot), \
                 patch.object(defaults,"inventory",side_effect=lambda d: {"work":daily,"native":fallback_files,"one":proposed,
                              "home":proposed,"wifi":wireless,"share":share,"ready":ready,"peer":peer,
                              "clean":daily}.get(d.name,manual)), \
                 patch.object(one,"TREE",defaults.fingerprint(proposed)), \
                 patch.object(work,"TREE",defaults.fingerprint(daily)), \
                 patch.object(native,"TREE",defaults.fingerprint(fallback_files)), \
                 patch.object(owner,"PROOF_TREE",defaults.fingerprint(manual)), \
                 patch.object(owner,"BRIDGE_TREE",defaults.fingerprint(manual)), \
                 patch.object(dock,"TREE",defaults.fingerprint(manual)), \
                 patch.object(owner,"STEP_TREE",defaults.fingerprint(manual)):
                defaults.check_usb(root)
                self.assertIn("Work, Proof, Step, Bridge, Dock and One payloads matched",out.getvalue())
                self.assertIn("native.cfg fallback", out.getvalue())
                import stage_clean as clean
                shortcut, folder = root/"clean.cfg", root/"SB2/clean"
                shortcut.write_bytes(clean.CLEAN.shortcut)
                self.assertRaisesRegex(ValueError, "Incomplete Bluetooth", defaults.check_usb, root)
                folder.mkdir()
                self.assertRaisesRegex(ValueError, "clean files", defaults.check_usb, root)
                with patch.object(clean, "TREE", defaults.fingerprint(daily)):
                    defaults.check_usb(root, recommend=False)
                    shortcut.write_bytes(work.WORK.shortcut)
                    self.assertRaisesRegex(ValueError, "shortcut: clean.cfg", defaults.check_usb, root)
                shortcut.unlink()
                self.assertRaisesRegex(ValueError, "Incomplete Bluetooth", defaults.check_usb, root)
                folder.rmdir()
                fallback.write_bytes(work.WORK.shortcut)
                self.assertRaisesRegex(ValueError, "shortcut: native.cfg", defaults.check_usb, root)
                fallback.write_bytes(native.NATIVE.shortcut)
                with patch.dict(fallback_files, {"0": "3"*64}):
                    self.assertRaisesRegex(ValueError, "native files", defaults.check_usb, root)
                from stage_wireless import VISIT
                visit = root / "visit.cfg"
                visit_dir = root / "SB2/visit"
                self.assertRaises(ValueError, defaults.check_usb, root, live="visit.cfg", recommend=False)
                visit.write_bytes(VISIT.shortcut)
                visit_dir.mkdir()
                with patch.object(defaults, "direct_entries", return_value=[(VISIT, 391, defaults.fingerprint(manual))]):
                    defaults.inventory.reset_mock()
                    defaults.check_usb(root, live="visit.cfg", recommend=False)
                    self.assertEqual([c.args[0].name for c in defaults.inventory.call_args_list], ["work", "visit"])
                    self.assertRaises(ValueError, defaults.check_usb, root, live="run.cfg", recommend=False)
                    self.assertRaises(ValueError, defaults.check_usb, root, live="visit.cfg")
                    with patch.object(defaults, "inventory", side_effect=[daily, proposed]):
                        self.assertRaisesRegex(ValueError, "visit files", defaults.check_usb, root,
                                               live="visit.cfg", recommend=False)
                    with patch.object(defaults, "inventory", return_value=manual):
                        self.assertRaisesRegex(ValueError, "work files", defaults.check_usb, root,
                                               live="visit.cfg", recommend=False)
                    visit.write_bytes(b"changed")
                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root,
                                           live="visit.cfg", recommend=False)
                visit.unlink()
                visit_dir.rmdir()
                from stage_wireless import STEADY
                steady = root / "steady.cfg"
                steady_dir = root / "SB2/steady"
                steady.write_bytes(STEADY.shortcut)
                steady_dir.mkdir()
                with patch.object(defaults, "direct_entries", return_value=[(STEADY, 391, defaults.fingerprint(manual))]):
                    defaults.inventory.reset_mock()
                    defaults.check_usb(root, live="steady.cfg", recommend=False)
                    self.assertEqual([c.args[0].name for c in defaults.inventory.call_args_list], ["work", "steady"])
                    defaults.check_usb(root)
                    self.assertIn('Do not retry peer startup', out.getvalue())
                    self.assertNotIn('check-defaults --usb "$KINGSTON" --steady', out.getvalue())
                    self.assertNotIn("configfile /steady.cfg", out.getvalue())
                    steady.write_bytes(VISIT.shortcut)
                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root,
                                           live="steady.cfg", recommend=False)
                steady.unlink()
                steady_dir.rmdir()
                from stage_wireless import RELAY
                relay = root / "relay.cfg"
                relay_dir = root / "SB2/relay"
                relay.write_bytes(RELAY.shortcut)
                relay_dir.mkdir()
                with patch.object(defaults, "direct_entries", return_value=[(RELAY, 391, defaults.fingerprint(manual))]):
                    defaults.inventory.reset_mock()
                    defaults.check_usb(root, live="relay.cfg", recommend=False)
                    self.assertEqual([c.args[0].name for c in defaults.inventory.call_args_list], ["work", "relay"])
                    defaults.check_usb(root)
                    self.assertIn('check-defaults --usb "$KINGSTON" --relay', out.getvalue())
                    self.assertNotIn("configfile /relay.cfg", out.getvalue())
                    relay.write_bytes(STEADY.shortcut)
                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root,
                                           live="relay.cfg", recommend=False)
                relay.unlink()
                relay_dir.rmdir()
                import stage_sync as sync
                cfg = root / "sync.cfg"
                cfg.write_bytes(sync.SYNC.shortcut)
                self.assertRaises(ValueError, defaults.check_usb, root)
                folder = root / "SB2/sync"
                folder.mkdir()
                self.assertRaises(ValueError, defaults.check_usb, root)
                with patch.object(sync, "TREE", defaults.fingerprint(manual)):
                    defaults.check_usb(root)
                    self.assertIn("configfile /sync.cfg with no second hotkey", out.getvalue())
                    reader = root / "gpu"
                    reader.mkdir()
                    self.assertRaisesRegex(ValueError, "needs Clock", defaults.check_usb, root)
                    reader.rmdir()
                    newer, other = root / "clock.cfg", root / "SB2/clock"
                    newer.write_bytes(sync.CLOCK.shortcut)
                    self.assertRaises(ValueError, defaults.check_usb, root)
                    other.mkdir()
                    self.assertRaises(ValueError, defaults.check_usb, root)
                    with patch.object(sync, "CLOCK_TREE", defaults.fingerprint(manual)):
                        defaults.check_usb(root)
                        self.assertIn("configfile /clock.cfg with no second hotkey", out.getvalue())
                        import stage_home as home
                        newest = root / "home.cfg"
                        newest.write_bytes(home.HOME.shortcut)
                        self.assertRaises(ValueError, defaults.check_usb, root)
                        (root / "SB2/home").mkdir()
                        self.assertRaises(ValueError, defaults.check_usb, root)
                        with patch.object(home, "TREE", defaults.fingerprint(proposed)):
                            defaults.check_usb(root)
                            self.assertIn("configfile /home.cfg with no second hotkey", out.getvalue())
                            import stage_wireless as wifi
                            newest_wifi = root / "wifi.cfg"
                            newest_wifi.write_bytes(wifi.WIRELESS.shortcut)
                            self.assertRaises(ValueError, defaults.check_usb, root)
                            (root / "SB2/wifi").mkdir()
                            self.assertRaises(ValueError, defaults.check_usb, root)
                            with patch.object(wifi, "TREE", defaults.fingerprint(wireless)):
                                defaults.check_usb(root)
                                self.assertIn("configfile /wifi.cfg with no second hotkey", out.getvalue())
                                share_cfg = root / "share.cfg"
                                share_cfg.write_bytes(wifi.SHARE.shortcut)
                                self.assertRaises(ValueError, defaults.check_usb, root)
                                (root / "SB2/share").mkdir()
                                self.assertRaises(ValueError, defaults.check_usb, root)
                                with patch.object(wifi, "SHARE_TREE", defaults.fingerprint(share)):
                                    defaults.check_usb(root)
                                    self.assertIn("configfile /share.cfg with no second hotkey", out.getvalue())
                                    path = root / "ready.cfg"
                                    path.write_bytes(wifi.READY.shortcut)
                                    self.assertRaises(ValueError, defaults.check_usb, root)
                                    (root / "SB2/ready").mkdir()
                                    self.assertRaises(ValueError, defaults.check_usb, root)
                                    with patch.object(wifi, "READY_TREE", defaults.fingerprint(ready)):
                                        defaults.check_usb(root)
                                        self.assertIn("configfile /ready.cfg with no second hotkey", out.getvalue())
                                        peer_cfg = root / "peer.cfg"
                                        peer_cfg.write_bytes(wifi.PEER.shortcut)
                                        self.assertRaises(ValueError, defaults.check_usb, root)
                                        (root / "SB2/peer").mkdir()
                                        self.assertRaises(ValueError, defaults.check_usb, root)
                                        with patch.object(wifi, "PEER_TREE", defaults.fingerprint(peer)):
                                            defaults.check_usb(root)
                                            self.assertNotIn("configfile /peer.cfg", out.getvalue())
                                            self.assertIn("progress-bar stall reported", out.getvalue())
                                            self.assertTrue(out.getvalue().strip().endswith(
                                                "configfile /ready.cfg with no second hotkey."))
                                            run_cfg = root / "run.cfg"
                                            run_cfg.write_bytes(wifi.RUN.shortcut)
                                            self.assertRaises(ValueError, defaults.check_usb, root)
                                            (root / "SB2/run").mkdir()
                                            self.assertRaises(ValueError, defaults.check_usb, root)
                                            with patch.object(wifi, "RUN_TREE", defaults.fingerprint(manual)):
                                                defaults.check_usb(root)
                                                self.assertNotIn("configfile /run.cfg", out.getvalue())
                                                self.assertIn("desktop stalls reported", out.getvalue())
                                                run_cfg.write_bytes(wifi.PEER.shortcut)
                                                self.assertRaises(ValueError, defaults.check_usb, root)
                                            run_cfg.unlink()
                                            (root / "SB2/run").rmdir()
                                            peer_cfg.write_bytes(wifi.READY.shortcut)
                                            self.assertRaises(ValueError, defaults.check_usb, root)
                                        peer_cfg.unlink()
                                        (root / "SB2/peer").rmdir()
                                        path.write_bytes(wifi.SHARE.shortcut)
                                        self.assertRaises(ValueError, defaults.check_usb, root)
                                    path.unlink()
                                    (root / "SB2/ready").rmdir()
                                    share_cfg.write_bytes(wifi.WIRELESS.shortcut)
                                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                                share_cfg.unlink()
                                (root / "SB2/share").rmdir()
                                newest_wifi.write_bytes(home.HOME.shortcut)
                                self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                            newest_wifi.unlink()
                            (root / "SB2/wifi").rmdir()
                            newest.write_bytes(sync.CLOCK.shortcut)
                            self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                        newest.unlink()
                        (root / "SB2/home").rmdir()
                        reader.mkdir()
                        self.assertRaisesRegex(ValueError, "incomplete GPU", defaults.check_usb, root)
                        with patch("stage_gp106_cache.inspect") as verified:
                            defaults.check_usb(root)
                            self.assertEqual(verified.call_count, 2)
                            verified.assert_called_with(root, identity[0])
                            self.assertIn("not part of default boot", out.getvalue())
                        reader.rmdir()
                        newer.write_bytes(sync.SYNC.shortcut)
                        self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                    newer.unlink()
                    other.rmdir()
                    cfg.write_bytes(b"wrong")
                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                    cfg.unlink()
                    self.assertRaisesRegex(ValueError, "shortcut", defaults.check_usb, root)
                folder.rmdir()
                with patch.dict(proposed,{"extra":"d"*64}), patch.object(one,"STATION_TREE",defaults.fingerprint(proposed)):
                    defaults.check_usb(root)
                    with patch.dict(proposed,{"wrong":"unexpected"}):
                        self.assertRaises(ValueError,defaults.check_usb,root)
                for name in boot:
                    path = root/name
                    path.write_bytes(b"other loader")
                    self.assertRaisesRegex(ValueError,"boot chain",defaults.check_usb,root)
                    path.write_bytes(name.encode())
                for table in (daily,manual,proposed):
                    with patch.dict(table,{"1":"changed"}):
                        self.assertRaises(ValueError,defaults.check_usb,root)
                menu = root/"one.cfg"
                original = menu.read_bytes()
                for old,new in ((b"default=0",b"default=1"),(b"timeout=5",b"timeout=0"),
                                (b"/SB2/work/",b"/SB2/other/"),(b"--hotkey=t",b"--hotkey=a")):
                    menu.write_bytes(original.replace(old,new))
                    self.assertRaises(ValueError,defaults.check_usb,root)
                menu.write_bytes(original)
                mounted.side_effect = [identity,(identity[0],"changed")]
                self.assertRaises(ValueError,defaults.check_usb,root)
        with patch.object(defaults,"check",return_value=0) as check:
            self.assertEqual(orchard_setup.main(["check-defaults","--usb","/Volumes/ubuntu"]),0)
            check.assert_called_once_with(None, usb=Path("/Volumes/ubuntu"), run=False)

    def test_run_boot_hint_requires_a_complete_preflight(self):
        import check_restart
        usb = Path("/Volumes/usb")
        cli = ["check-defaults", "--usb", str(usb)]
        with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
            orchard_setup.main(["check-defaults", "--run"])
        with ExitStack() as stack:
            for name in ("dispatch", "menu", "camera_job", "verify_stream_release", "touch",
                         "early_installed", "login_power"):
                stack.enter_context(patch.object(defaults, name, return_value=True))
            stack.enter_context(patch.object(defaults.os, "getuid", return_value=501))
            stack.enter_context(patch.object(defaults.os, "geteuid", return_value=501))
            stack.enter_context(patch.object(defaults.os.path, "lexists", return_value=False))
            stack.enter_context(patch.object(defaults, "startup_profile", return_value="normal"))
            stack.enter_context(patch.object(defaults, "report",
                                             return_value={"macos_build": "24G720", "ac_power": True, "boot_session":"current"}))
            health = stack.enter_context(patch.object(defaults.bluetooth_health, "check", return_value=True))
            route = stack.enter_context(patch.object(check_restart, "route_present", return_value=True))
            regular = stack.enter_context(patch.object(defaults, "check_usb"))
            preflight = stack.enter_context(patch.object(defaults, "run_inputs"))
            with redirect_stdout(StringIO()):
                self.assertEqual(orchard_setup.main(cli), 0)
                regular.assert_called_once_with(usb, recommend=True)
                preflight.assert_not_called()
            for connected, failure in ((True, None), (False, None), (True, ValueError("missing helper"))):
                route.return_value = connected
                preflight.side_effect = failure
                with redirect_stdout(StringIO()) as out:
                    ok = connected and failure is None
                    self.assertEqual(orchard_setup.main(cli + ["--run"]), 0 if ok else 77)
                    preflight.assert_called_with(usb)
                    self.assertNotIn("configfile /run.cfg", out.getvalue())
                    self.assertEqual("archived inputs verified" in out.getvalue(), ok)
                with redirect_stdout(StringIO()) as out:
                    self.assertEqual(orchard_setup.main(cli + ["--steady"]), 0 if ok else 77)
                    preflight.assert_called_with(usb, "steady.cfg")
                    self.assertNotIn("configfile /steady.cfg", out.getvalue())
                    self.assertEqual("archived inputs verified" in out.getvalue(), ok)
                with redirect_stdout(StringIO()) as out:
                    self.assertEqual(orchard_setup.main(cli + ["--relay"]), 0 if ok else 77)
                    preflight.assert_called_with(usb, "relay.cfg")
                    self.assertEqual("configfile /relay.cfg" in out.getvalue(), ok)
                with redirect_stdout(StringIO()) as out:
                    self.assertEqual(orchard_setup.main(cli + ["--wake"]), 0 if ok else 77)
                    preflight.assert_called_with(usb, "wake.cfg")
                    self.assertEqual("Wake tools and startup files verified" in out.getvalue(), ok)
            route.return_value = True
            preflight.side_effect = None
            health.return_value = False
            with redirect_stdout(StringIO()) as out:
                self.assertEqual(orchard_setup.main(cli + ["--relay"]), 77)
                self.assertNotIn("configfile /relay.cfg", out.getvalue())
                health.assert_called_with("current")
            for profile in ("send", "near", "wave", "carry", "signal", "retry", "pulse", "receipt"):
                for error in (None, ValueError("USB mismatch")):
                    preflight.side_effect = error
                    with redirect_stdout(StringIO()) as out:
                        self.assertEqual(orchard_setup.main(cli + ["--" + profile]), 77)
                    preflight.assert_called_with(usb, profile + ".cfg")
                    self.assertEqual(profile.title() + " media and trial helpers passed" in out.getvalue(), error is None)
                    self.assertEqual(profile.title() + " inputs not confirmed" in out.getvalue(), error is not None)
                    self.assertIn("Stay on this boot", out.getvalue())
                    self.assertNotIn("configfile /" + profile + ".cfg", out.getvalue())
            preflight.side_effect = None
            regular.assert_called_once_with(usb, recommend=True)
            for valid, connected in ((False, True), (True, False)):
                route.return_value = connected
                health.return_value = valid
                regular.reset_mock()
                with redirect_stdout(StringIO()) as out:
                    self.assertEqual(orchard_setup.main(cli), 77)
                regular.assert_called_once_with(usb, recommend=False)
                self.assertNotIn("Normal macOS: early", out.getvalue())

    def test_visit_requires_matching_menu_and_preflight(self):
        usb = Path("/Volumes/usb")
        with patch.object(defaults, "check", return_value=77) as check:
            self.assertEqual(orchard_setup.main(["check-defaults", "--usb", str(usb), "--visit"]), 77)
            check.assert_called_once_with(None, usb=usb, visit=True)
            for options in (["--visit"], ["--visit", "--run", "--usb", str(usb)]):
                with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                    orchard_setup.main(["check-defaults", *options])
        with (patch.object(defaults, "agent", return_value=True),
              patch.object(defaults, "existing", return_value=("menu", b"contents")),
              patch.object(defaults, "sha256") as digest):
            digest.return_value.hexdigest.return_value = defaults.MENU
            self.assertTrue(defaults.menu())
            self.assertFalse(defaults.menu(visit=True))
            digest.return_value.hexdigest.return_value = defaults.VISIT_MENU
            self.assertTrue(defaults.menu())
            self.assertTrue(defaults.menu(visit=True))
            self.assertFalse(defaults.menu(steady=True))
            digest.return_value.hexdigest.return_value = defaults.STEADY_MENU
            self.assertTrue(defaults.menu())
            self.assertTrue(defaults.menu(steady=True))
            self.assertFalse(defaults.menu(relay=True))
            digest.return_value.hexdigest.return_value = defaults.RELAY_MENU
            self.assertFalse(defaults.menu(mesh=True))
            digest.return_value.hexdigest.return_value = defaults.MESH_MENU
            self.assertTrue(defaults.menu(mesh=True))
            self.assertFalse(defaults.menu(start=True))
            digest.return_value.hexdigest.return_value = defaults.START_MENU
            self.assertTrue(defaults.menu(start=True))
            self.assertFalse(defaults.menu(wake=True))
            digest.return_value.hexdigest.return_value = defaults.WAKE_MENU
            self.assertTrue(defaults.menu(wake=True))
            self.assertTrue(defaults.menu(start=True))
            self.assertTrue(defaults.menu(mesh=True))
            self.assertTrue(defaults.menu(relay=True))
            self.assertTrue(defaults.menu(steady=True))
            self.assertTrue(defaults.menu())
            self.assertTrue(defaults.menu(visit=True))

    def test_selected_profile_is_not_evidence_for_installed_files(self):
        data = {"macos_build": "24G720", "compute_trial": "physical-v2", "ac_power": True, "boot_session": "current"}
        with patch.object(defaults.os, "getuid", return_value=501), \
             patch.object(defaults.os, "geteuid", return_value=501), \
             patch.object(defaults, "report", return_value=data), \
             patch("boot_bluetooth.files", return_value=[]), \
             patch.object(defaults, "startup_profile", return_value=None) as active, \
             patch.object(defaults, "trusted", return_value=True) as dispatch, \
             patch.object(defaults, "radio_job", return_value=True) as radio, \
             patch.object(defaults, "camera_job", return_value=True) as camera, \
             patch.object(defaults, "verify_stream_release", return_value="team") as release, \
             patch.object(defaults, "menu", return_value=True) as menu, \
             patch.object(defaults, "login_power", return_value=None) as power, \
             patch.object(defaults, "touch", return_value=True) as touch, \
             patch.object(defaults.bluetooth_health, "check", return_value=True) as health, \
             patch.object(defaults, "verify_efi", return_value=True) as efi, \
             redirect_stdout(StringIO()) as out:
            self.assertEqual(orchard_setup.main(["check-defaults"]), 0)
            self.assertIn("GPU test profile", out.getvalue())
            self.assertIn("Turn On Wi-Fi at Login is on (default)", out.getvalue())
            self.assertIn("does not start the radio on this test boot", out.getvalue())
            self.assertIn("EFI not checked", out.getvalue())
            with patch.dict(data, fusion_trial="waiting", fusion_next="identify", station_video=True):
                self.assertEqual(defaults.check(), 0)
                self.assertIn("all.cfg: built-in Wi-Fi waiting for GTX checks", out.getvalue())
            with patch.dict(data, fusion_trial="stopped"):
                self.assertEqual(defaults.check(), 0)
                self.assertIn("Stopped for this boot", out.getvalue())
            with patch.dict(data, fusion_trial="auto", auto_gtx_loaded=True, auto_video="rgb-ready"):
                self.assertEqual(defaults.check(), 0)
                self.assertIn("GTX qualification driver loaded: True", out.getvalue())
                self.assertIn("No GPU command at startup. CUDA not verified.", out.getvalue())
            efi.assert_not_called()
            active.return_value = "normal"
            self.assertEqual(orchard_setup.main(["check-defaults", "--efi", "/Volumes/ESP"]), 0)
            efi.assert_called_once_with(Path("/Volumes/ESP"))
            health.assert_called_with("current")
            with patch.dict(data, boot_session=None):
                health.reset_mock()
                self.assertEqual(defaults.check(), 77)
                health.assert_not_called()
            health.return_value = False
            with redirect_stdout(StringIO()) as failed:
                self.assertEqual(defaults.check(), 77)
            self.assertIn("CHECK: System Bluetooth file", failed.getvalue())
            self.assertIn("OK: Camera startup files", failed.getvalue())
            self.assertNotIn("For normal macOS, power on", failed.getvalue())
            health.return_value = True
            with patch.dict(data, ac_power=False):
                self.assertEqual(defaults.check(Path("/Volumes/ESP")),77)
                self.assertIn("CHECK: AC connected for normal radio startup",out.getvalue())
            self.assertIn("direct-start station marker", out.getvalue())
            power.return_value = False
            self.assertEqual(defaults.check(), 77)
            self.assertIn("off by preference", out.getvalue())
            power.return_value = True
            self.assertEqual(defaults.check(), 0)
            self.assertIn("Turn On Wi-Fi at Login is on.", out.getvalue())
            for item in (dispatch, radio, camera, release, menu, touch, efi, power, health):
                item.side_effect = ValueError("test")
                self.assertEqual(defaults.check(Path("/Volumes/ESP")), 77)
                item.side_effect = None
            self.assertIn("Turn On Wi-Fi at Login is not confirmed", out.getvalue())
            data["macos_build"] = "other"
            self.assertEqual(defaults.check(), 77)

    def test_check_requires_exact_internal_read_only_tree_throughout(self):
        root = Path("/Volumes/ESP")
        d = dict(Content="EFI", FilesystemType="msdos", BusProtocol="PCI-Express",
                 DeviceIdentifier="disk0s1", DiskUUID="unit", WritableVolume=False)
        files = {str(i): "file" for i in range(400)}
        files["config.plist"] = defaults.AFTER
        with patch.object(Path, "resolve", return_value=root), patch.object(Path, "is_mount", return_value=True), \
             patch.object(defaults, "disk", return_value=d), patch.object(defaults, "mounted", return_value=d) as mount, \
             patch.object(defaults.os, "statvfs") as fs, patch.object(defaults, "inventory", return_value=files), \
             patch.object(defaults, "NORMAL_TREE", defaults.fingerprint(files)), \
             patch.object(defaults, "checked_source") as loader:
            fs.return_value.f_flag = os.ST_RDONLY
            self.assertTrue(defaults.verify_efi(root))
            self.assertEqual(loader.call_count, 2)
            for key, value in (("WritableVolume", True), ("BusProtocol", "USB"), ("DiskUUID", ""),
                               ("DeviceIdentifier", "disk2s1"), ("FilesystemType", "apfs"), ("Content", "other")):
                mount.return_value = d | {key: value}
                with self.assertRaises(ValueError):
                    defaults.verify_efi(root)
            mount.side_effect = [d, d | {"WritableVolume": True}]
            with self.assertRaises(ValueError):
                defaults.verify_efi(root)
            mount.side_effect = None
            mount.return_value = d
            fs.return_value.f_flag = 0
            with self.assertRaises(ValueError):
                defaults.verify_efi(root)
            fs.return_value.f_flag = os.ST_RDONLY
            for key in ("config.plist", "1", "extra"):
                with patch.dict(files, {key:"changed"}), self.assertRaises(ValueError):
                    defaults.verify_efi(root)
            with self.assertRaises(ValueError):
                defaults.verify_efi(Path("/tmp/ESP"))
