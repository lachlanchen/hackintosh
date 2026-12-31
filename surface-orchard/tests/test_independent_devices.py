"""Independent device reporting must never authorize the One T command chain."""
import json
import unittest
from pathlib import Path
from unittest.mock import patch
from uuid import UUID

import check_airdrop as peer
import fusion_state as state
import independent_devices as auto
import surface_orchard as app
import stage_auto


def endpoint(address, ids, tags, *children):
    return {"pcidebug": address, "IOObjectClass": "IOPCIDevice",
            "IORegistryEntryChildren": list(children), **state.marks(tags),
            **{k: v.to_bytes(4, "little") for k, v in zip(state.IDS, ids)}}


class Automatic(unittest.TestCase):
    def setUp(self):
        self.card = dict(IORegistryEntryID=12, IOObjectClass="MarvellW8897Controller", CFBundleIdentifier=state.WIFI,
                         OrchardBootPolicy="independent-ac-v1", OrchardBootStage="initializing",
                         IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1",
                         OrchardInitialRoles=2, OrchardStationRoleResult=1)
        self.gate = dict(IOObjectClass="OrchardNativeGate", CFBundleIdentifier=state.WIFI,
                         OrchardBootPolicy="independent-ac-v1", OrchardNativeRevision="binding-18",
                         OrchardStationRoles="peer-home-v1", IOPCIUseDeviceMapper=True,
                         OrchardNativeState="matching")
        self.radio = endpoint("1:0:0", (0x11ab, 0x2b38, 7, 0x045e, 0, 0x020000),
                              state.RADIO_KEYS + state.ROLE_KEYS +
                              ("peer-home", "independent-station", "native-wifi-ready"), self.gate, self.card)
        self.loaded = f"{state.WIFI} (1.0.0) {auto.WIFI_UUID}\n"

    def observation(self):
        data = auto.observe(self.loaded, [], [self.radio], [self.card])
        return dict(data, macos_build="24G720", marvell_interface_published=True)

    def test_blocked_hci_reports_driver_not_plus_or_ready_roles(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.MESH_UUID)
        del self.radio["orchard,native-wifi-ready"]
        self.radio["IORegistryEntryChildren"] = [self.gate]
        self.gate.update(OrchardNativeState="startup-blocked", OrchardRadioMapState="automatic-pending")
        result = auto.observe(self.loaded, [], [self.radio], []) | {"auto_passive": True}
        self.assertEqual(state.automatic_profile(result), "private channel observer")
        self.assertIn("Mesh/HCI drivers", state.wifi_status(result))
        self.assertIn("before mapping; cause unknown", state.wifi_status(result))
        self.assertNotIn("fusion_peer", result)
        self.assertNotIn("auto_mesh", result)
        self.gate["OrchardStartupCheck"] = "ac-timeout"
        self.assertIn("ac-timeout", state.wifi_status(auto.observe(self.loaded, [], [self.radio], [])))

    def test_wake_station_is_independent_but_gpu_requires_the_exact_pair(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.WAKE_UUID)
        for gpu, expected in (("", False), (auto.FENCED_UUID, False), (auto.SETTLE_UUID, True)):
            loaded = self.loaded + (f"{auto.GPU} (0.1.0) {gpu}\n" if gpu else "")
            result = auto.observe(loaded, [], [self.radio], [self.card])
            self.assertTrue(result["auto_wake"])
            self.assertTrue(result["fusion_peer"])
            self.assertEqual(result["auto_gtx_loaded"], expected)
            self.assertEqual(state.automatic_profile(result | {"auto_passive": True}), "wake.cfg")
            self.assertEqual(state.automatic_profile(result | {"auto_passive": True, "auto_start": True}),
                             "private channel observer")
            self.assertNotIn("fusion_next", result)
        self.card["OrchardStationRoleResult"] = 0
        observed = self.observation()
        self.assertNotIn("auto_wake", observed)
        self.assertEqual(state.station_label(observed), "wake.cfg driver")

    def test_station_without_gpu_or_camera(self):
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertEqual(data["auto_video"], "unconfirmed")
        self.assertNotIn("fusion_next", data)
        self.assertNotIn("fusion_generation", data)

    def test_reply_burst_and_send_stations_even_if_gtx_and_camera_are_absent(self):
        original = self.loaded
        for name, uuid, prior in (("reply", auto.REPLY_UUID, "flow"), ("burst", auto.BURST_UUID, "reply"),
                                  ("send", auto.SEND_UUID, "burst"),
                                  ("near", auto.NEAR_UUID, "send"),
                                  ("wave", auto.WAVE_UUID, "near"), ("carry", auto.CARRY_UUID, "wave"), ("signal", auto.SIGNAL_UUID, "carry"),
                                  ("retry", auto.RETRY_UUID, "signal"),
                                  ("pulse", auto.PULSE_UUID, "retry"),
                                  ("receipt", auto.RECEIPT_UUID, "pulse")):
            self.loaded = original.replace(auto.WIFI_UUID, uuid)
            for gpu in ("", auto.LIMITS_UUID, auto.LINES_UUID):
                extra = f"{auto.GPU} (0.1.0) {gpu}\n" if gpu else ""
                result = auto.observe(self.loaded + extra, [], [self.radio], [self.card])
                self.assertTrue(result["auto_" + name] and result["fusion_peer"])
                self.assertEqual(result["auto_gtx_loaded"], gpu == auto.LINES_UUID)
                self.assertEqual(state.automatic_profile(result), "private channel observer")
                result["auto_passive"] = True
                self.assertEqual(state.automatic_profile(result), name + ".cfg")
                self.assertEqual(state.automatic_profile(result | {"auto_" + prior: True}), "private channel observer")
            with patch.dict(self.card, OrchardStationRoleResult=0):
                blocked = self.observation()
                self.assertNotIn("auto_" + name, blocked)
                self.assertEqual(state.station_label(blocked), name + ".cfg driver")

    def test_join_station_does_not_depend_on_a_video_or_gpu_result(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.JOIN_UUID)
        for gpu in ("", auto.SETTLE_UUID, auto.FENCED_UUID, auto.LIMITS_UUID):
            loaded = self.loaded + (f"{auto.GPU} (0.1.0) {gpu}\n" if gpu else "")
            result = auto.observe(loaded, [], [self.radio], [self.card])
            self.assertTrue(result["auto_join"] and result["fusion_peer"])
            self.assertEqual(result["auto_gtx_loaded"], gpu == auto.LIMITS_UUID)
            self.assertNotIn("fusion_next", result)
            self.assertEqual(state.automatic_profile(result), "private channel observer")
            result["auto_passive"] = True
            self.assertEqual(state.automatic_profile(result), "join.cfg")
            self.assertEqual(state.automatic_profile(result | {"auto_wake": True}), "private channel observer")
        self.card["OrchardStationRoleResult"] = 0
        self.assertEqual(state.station_label(self.observation()), "join.cfg driver")

    def test_station_rejects_unrelated_or_changed_driver(self):
        data = self.observation()
        self.assertFalse(state.station_matches(data, [dict(self.card, IORegistryEntryID=13)]))
        self.assertFalse(state.station_matches(data, [dict(self.card, OrchardBootStage="blocked")]))
        self.assertFalse(state.station_matches(dict(data, macos_build="new"), [self.card]))

    def test_policy_needs_the_exact_observer_and_station(self):
        self.assertNotIn("auto_policy", self.observation())
        original = self.loaded
        self.loaded = original.replace(auto.WIFI_UUID, auto.POLICY_UUID)
        data = self.observation()
        self.assertTrue(data["auto_policy"])
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertNotIn("fusion_next", data)
        self.assertEqual(state.automatic_profile(dict(data, auto_passive=True)), "sync.cfg")
        self.assertEqual(state.automatic_profile(dict(data, auto_policy=1, auto_passive=True)), "plus.cfg")
        self.assertNotIn("auto_policy", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += original
        self.assertNotIn("auto_policy", self.observation())
        self.assertFalse(state.station_matches(self.observation(), [self.card]))

    def test_private_map_is_neither_sync_nor_a_manual_grant(self):
        original = self.loaded
        self.assertNotIn("auto_map", self.observation())
        self.loaded = original.replace(auto.WIFI_UUID, auto.MAP_UUID)
        data = self.observation()
        self.assertTrue(data["auto_map"])
        self.assertTrue(data["auto_policy"])
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertNotIn("fusion_next", data)
        self.assertEqual(state.automatic_profile(dict(data, auto_passive=True)), "clock.cfg")
        self.assertEqual(state.automatic_profile(data), "private channel observer")
        for flag in ("auto_passive", "auto_policy"):
            partial = dict(data, auto_passive=True)
            partial[flag] = 1
            self.assertEqual(state.automatic_profile(partial), "private channel observer")
        self.assertNotIn("auto_map", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += original
        self.assertNotIn("auto_map", self.observation())
        self.assertNotIn("auto_policy", self.observation())

    def test_home_needs_exact_radio_and_cannot_release_manual_requests(self):
        original = self.loaded
        self.loaded = original.replace(auto.WIFI_UUID, auto.HOME_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertNotIn("fusion_next", data)
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "home.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertNotIn("auto_home36", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += original
        self.assertNotIn("auto_home36", self.observation())

    def test_wireless_medium_keeps_independent_radio_and_distinct_identity(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.WIRELESS_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertEqual(state.automatic_profile(data), "private channel observer")
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "wifi.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertNotIn("auto_wireless", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += self.loaded.replace(auto.WIRELESS_UUID, auto.HOME_UUID)
        self.assertNotIn("auto_wireless", self.observation())

    def test_capture_identity_does_not_gate_independent_station(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.PEER_UUID)
        for gpu, seen in [("", False), (state.ONE_GPU_UUID, False), (auto.CAPTURE_UUID, True)]:
            with self.subTest(gpu=gpu):
                row = f"{state.GPU} (0.1.0) {gpu}\n" if gpu else ""
                data = auto.observe(self.loaded + row, [], [self.radio], [self.card])
                self.assertIs(data["auto_gtx_loaded"], seen)
                self.assertTrue(data["auto_peer"])
                self.assertNotIn("fusion_next", data)

    def test_menu_recognizes_exactly_the_independent_station_builds(self):
        root = Path(__file__).resolve().parents[1]
        catalog = (root / "menu/StationCatalog.swift").read_text()

        def entries(group):
            values, _ = json.JSONDecoder().raw_decode(catalog.split(f"static let {group} = ", 1)[1])
            for value in values:
                self.assertEqual(value, str(UUID(value)).upper())
            return values

        host = entries("usbOnly") + entries("mixed")
        ids = entries("earlier") + host
        self.assertCountEqual(ids, auto.STATIONS)
        self.assertEqual(len(ids), len(set(ids)))
        # Older images predate HS06. Their Bluetooth startup path is different.
        legacy = {"run.cfg", "visit.cfg", "steady.cfg", "relay.cfg", "mesh.cfg"}
        self.assertCountEqual(host, [v for k, v in auto.DESKTOP.items() if k not in legacy])
        self.assertEqual(entries("usbOnly"), [auto.START_UUID])

    def test_run_tracks_exact_registered_station_even_without_a_gpu(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.RUN_UUID)
        self.assertIn(auto.RUN_UUID, auto.STATIONS)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "run.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless",
                    "auto_share", "auto_ready", "auto_peer", "auto_late"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.loaded += f"{state.GPU} (0.1.0) {auto.CAPTURE_UUID}\n"
        self.assertTrue(self.observation()["auto_gtx_loaded"])
        self.loaded += f"{state.WIFI} (1.0.0) {auto.PEER_UUID}\n"
        self.assertNotIn("auto_late", self.observation())

    def test_visited_station_keeps_daily_roles_without_a_gpu(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.VISIT_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "visit.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless",
                    "auto_share", "auto_ready", "auto_peer", "auto_late", "auto_visit"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.loaded += f"{state.WIFI} (1.0.0) {auto.RUN_UUID}\n"
        self.assertNotIn("auto_visit", self.observation())

    def test_steady_does_not_depend_on_gtx_or_allow_mixed_boot_markers(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.STEADY_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("auto_visit", data)
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "steady.cfg")
        for key in ("auto_steady", "auto_policy", "auto_map", "auto_home36", "auto_passive",
                    "auto_wireless", "auto_share", "auto_ready", "auto_peer", "auto_late"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertEqual(state.automatic_profile(full | {"auto_visit": True}), "private channel observer")
        self.loaded += f"{state.WIFI} (1.0.0) {auto.VISIT_UUID}\n"
        self.assertNotIn("auto_steady", self.observation())

    def test_relay_uses_the_new_station_without_a_gpu_or_live_request(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.RELAY_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "relay.cfg")
        for key in ("auto_relay", "auto_late", "auto_passive"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        for key in ("auto_steady", "auto_visit"):
            self.assertEqual(state.automatic_profile(full | {key: True}), "private channel observer")
        self.loaded += f"{state.GPU} (0.1.0) {auto.CAPTURE_UUID}\n"
        self.assertFalse(self.observation()["auto_gtx_loaded"])
        self.loaded = self.loaded.replace(auto.CAPTURE_UUID, auto.POWER_UUID)
        self.assertTrue(self.observation()["auto_gtx_loaded"])
        self.loaded += f"{state.WIFI} (1.0.0) {auto.STEADY_UUID}\n"
        self.assertNotIn("auto_relay", self.observation())

    def test_peer_station_is_independent_and_cannot_grant_manual_requests(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.PEER_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        self.assertEqual(state.automatic_profile(data), "private channel observer")
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "peer.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless",
                    "auto_share", "auto_ready", "auto_peer"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertNotIn("auto_peer", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += self.loaded.replace(auto.PEER_UUID, auto.READY_UUID)
        self.assertNotIn("auto_peer", self.observation())

    def test_ready_needs_no_gpu_or_camera_for_station_but_checks_full_profile(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.READY_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        self.assertEqual(state.automatic_profile(data), "private channel observer")
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "ready.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless", "auto_share", "auto_ready"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertNotIn("auto_ready", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += self.loaded.replace(auto.READY_UUID, auto.SHARE_UUID)
        self.assertNotIn("auto_ready", self.observation())

    def test_share_is_an_independent_station_not_a_transfer_or_manual_unlock(self):
        self.loaded = self.loaded.replace(auto.WIFI_UUID, auto.SHARE_UUID)
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertNotIn("fusion_next", data)
        self.assertEqual(state.automatic_profile(data), "private channel observer")
        full = dict(data, auto_passive=True)
        self.assertEqual(state.automatic_profile(full), "share.cfg")
        for key in ("auto_policy", "auto_map", "auto_home36", "auto_passive", "auto_wireless", "auto_share"):
            self.assertEqual(state.automatic_profile(full | {key: 1}), "private channel observer")
        self.assertNotIn("auto_share", auto.observe(self.loaded, [], [self.radio], []))
        self.loaded += self.loaded.replace(auto.SHARE_UUID, auto.WIRELESS_UUID)
        self.assertNotIn("auto_share", self.observation())

    def test_peer_observation_requires_same_auto_station(self):
        self.card["OrchardPeerFirmwareBit15"] = 2
        data = dict(self.observation(), boot_session="unit", marvell_build="native-independent")
        self.assertEqual(peer.peer_boot(data, [self.card]), ("unit", 12, 2, 2, True, False))
        home = dict(data, auto_home36=True, auto_map=True, auto_policy=True)
        self.assertEqual(peer.peer_boot(home, [self.card]), ("unit", 12, 2, 2, True, True))
        for field in ("auto_home36", "auto_map", "auto_policy"):
            self.assertFalse(peer.peer_boot(home | {field: 1}, [self.card])[-1])
        for change in (dict(boot_session=""), dict(marvell_build="other"), dict(fusion_peer=False),
                       dict(fusion_next="measure-clock"), dict(fusion_trial="manual")):
            self.assertIsNone(peer.peer_boot(dict(data, **change), [self.card]))
        for change in (dict(OrchardPeerFirmwareBit15=True), dict(OrchardStationStopped=False),
                       dict(OrchardNoticeError=0), dict(CFBundleIdentifier="other"), dict(IORegistryEntryID=13)):
            self.assertIsNone(peer.peer_boot(data, [dict(self.card, **change)]))

    def test_incomplete_station_is_not_ready(self):
        for obj, field in ((self.gate, "OrchardNativeState"), (self.radio, "orchard,independent-station"),
                           (self.card, "OrchardStationRoleResult"), (self.card, "OrchardBootPolicy")):
            old = obj.pop(field)
            self.assertFalse(state.station_matches(self.observation(), [self.card]))
            obj[field] = old
        self.loaded *= 2
        self.assertFalse(state.station_matches(self.observation(), [self.card]))

    def test_camera_without_radio(self):
        video = dict(IOObjectClass="OrchardFrontVideo", CFBundleIdentifier=state.CAMERA, IORegistryEntryID=7,
                     IOPCIUseDeviceMapper=True, OrchardBootPolicy="independent-video-v1",
                     OrchardCameraMapState="rgb-on-demand")
        parent = endpoint("0:20:3", (0x8086, 0x9d32, 0x8086, 0x7270, 1, 0x048000),
                          state.CAMERA_KEYS + ("cio2-expired-seal", "independent-video"), video)
        loaded = f"{state.CAMERA} (0.1.0) {auto.CAMERA_UUID}"
        data = dict(auto.observe(loaded, [parent], [], []), boot_session="unit", macos_build="24G720")
        self.assertEqual(data["auto_video"], "rgb-on-demand")
        self.assertEqual(app.color_release(data), ("unit", "auto.cfg", 7))
        for change in (dict(auto_video="conflict"), dict(auto_camera=False), dict(auto_camera=1 << 64),
                       dict(boot_session=""), dict(fusion_next="measure-clock"), dict(macos_build="other")):
            self.assertIsNone(app.color_release(dict(data, **change)))
        with patch.object(app, "formats", return_value=0) as formats, patch.object(app, "report") as report:
            report.return_value = dict(data, auto_video="rgb-ready")
            self.assertEqual(app.check_cameras(data, "11", "11"), 0)
            formats.assert_called_once_with("11", "sealed")
            report.return_value = dict(data, auto_camera=8)
            self.assertEqual(app.check_cameras(data, "11", "11"), 77)
            report.return_value = dict(data, boot_session="other")
            self.assertEqual(app.check_cameras(data, "11", "11"), 77)
        parent["orchard,station-video"] = b"\1"
        self.assertEqual(auto.observe(loaded, [parent], [], [])["auto_video"], "unconfirmed")

    def test_direct_entry_and_original_pin(self):
        self.assertEqual(stage_auto.AUTO.shortcut, b"if chainloader /SB2/auto/OpenCore.efi; then\n  boot\nfi\n")
        with self.assertRaises(ValueError):
            stage_auto.project({}, b"")
        import stage_sync
        self.assertEqual(stage_sync.SYNC.shortcut, b"if chainloader /SB2/sync/OpenCore.efi; then\n  boot\nfi\n")
        with self.assertRaises(ValueError):
            stage_sync.project({}, b"")
        self.assertEqual(stage_sync.CLOCK.shortcut, b"if chainloader /SB2/clock/OpenCore.efi; then\n  boot\nfi\n")
        with self.assertRaises(ValueError):
            stage_sync.project({}, b"", clock=True)

    def test_only_exact_radio_profiles_can_reach_publication(self):
        import stage_daily as daily
        import stage_sync
        import stage_home
        with self.assertRaises(ValueError):
            stage_home.project({}, b"")
        for sync, trial, tree, method in ((stage_sync, stage_sync.SYNC, "TREE", "check"),
                                          (stage_sync, stage_sync.CLOCK, "CLOCK_TREE", "check_clock"),
                                          (stage_home, stage_home.HOME, "TREE", "check")):
            with patch.object(daily, "verify_inputs", return_value=(1, {}, None, None)), \
                    patch.object(daily, "publish_verified") as write, \
                    patch.object(sync, method, side_effect=ValueError("private check")) as verify:
                files = {"config.plist": "a" * 64}
                with self.assertRaisesRegex(ValueError, "independent policy profile"):
                    daily.add_profile(Path("missing-usb"), None, trial, files, lambda *_: None)
                verify.assert_not_called()
                with patch.object(sync, tree, daily.fingerprint(files)):
                    with self.assertRaisesRegex(ValueError, "private check"):
                        daily.add_profile(Path("missing-usb"), None, trial, files, lambda *_: None)
                verify.assert_called_once_with(trial.profile, files)
                write.assert_not_called()
