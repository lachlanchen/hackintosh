"""Independent device reporting must never authorize the One T command chain."""
import unittest

import fusion_state as state
import independent_devices as auto
import stage_auto


def endpoint(address, ids, tags, *children):
    return {"pcidebug": address, "IOObjectClass": "IOPCIDevice",
            "IORegistryEntryChildren": list(children), **state.marks(tags),
            **{k: v.to_bytes(4, "little") for k, v in zip(state.IDS, ids)}}


class Automatic(unittest.TestCase):
    def setUp(self):
        self.card = dict(IORegistryEntryID=12, IOObjectClass="MarvellW8897Controller",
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

    def test_station_without_gpu_or_camera(self):
        data = self.observation()
        self.assertTrue(state.station_matches(data, [self.card]))
        self.assertFalse(data["auto_gtx_loaded"])
        self.assertEqual(data["auto_video"], "unconfirmed")
        self.assertNotIn("fusion_next", data)
        self.assertNotIn("fusion_generation", data)
        self.assertFalse(state.station_matches(data, [dict(self.card, IORegistryEntryID=13)]))
        self.assertFalse(state.station_matches(data, [dict(self.card, OrchardBootStage="blocked")]))
        self.assertFalse(state.station_matches(dict(data, macos_build="new"), [self.card]))

    def test_incomplete_station_is_not_ready(self):
        for obj, field in ((self.gate, "OrchardNativeState"), (self.radio, "orchard,independent-station"),
                           (self.card, "OrchardStationRoleResult"), (self.card, "OrchardBootPolicy")):
            old = obj.pop(field)
            self.assertFalse(state.station_matches(self.observation(), [self.card]))
            obj[field] = old
        self.loaded *= 2
        self.assertFalse(state.station_matches(self.observation(), [self.card]))

    def test_camera_without_radio(self):
        video = dict(IOObjectClass="OrchardFrontVideo", CFBundleIdentifier=state.CAMERA,
                     IOPCIUseDeviceMapper=True, OrchardBootPolicy="independent-video-v1",
                     OrchardCameraMapState="rgb-on-demand")
        parent = endpoint("0:20:3", (0x8086, 0x9d32, 0x8086, 0x7270, 1, 0x048000),
                          state.CAMERA_KEYS + ("cio2-expired-seal", "independent-video"), video)
        loaded = f"{state.CAMERA} (0.1.0) {auto.CAMERA_UUID}"
        self.assertEqual(auto.observe(loaded, [parent], [], [])["auto_video"], "rgb-on-demand")
        parent["orchard,station-video"] = b"\1"
        self.assertEqual(auto.observe(loaded, [parent], [], [])["auto_video"], "unconfirmed")

    def test_direct_entry_and_original_pin(self):
        self.assertEqual(stage_auto.AUTO.shortcut, b"if chainloader /SB2/auto/OpenCore.efi; then\n  boot\nfi\n")
        with self.assertRaises(ValueError):
            stage_auto.project({}, b"")
