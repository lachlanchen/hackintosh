"""Session-scoped call evidence without access to a sensor or a chat client."""
from collections import Counter
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
import unittest
from unittest.mock import patch
from uuid import UUID

import camera_call as call
import fusion_state
import orchard_setup


class CallEvidence(unittest.TestCase):
    def test_independent_color_status_without_install_authority(self):
        from test_independent_devices import endpoint

        data = dict(macos_build="24G720", legacy_camera_kext_loaded=False,
                    front_camera_trial=dict(front_scene=call.camera.SCENE_ATTACHED,
                                            scene_build="unknown or inconsistent"))
        for passive, uuid in ((True, call.auto.PASSIVE_UUID), (False, call.auto.CAMERA_UUID)):
            driver = dict(IOObjectClass="OrchardFrontVideo", CFBundleIdentifier=call.auto.CAMERA,
                          IORegistryEntryID=42, IOPCIUseDeviceMapper=True, OrchardBootPolicy="independent-video-v1",
                          OrchardCameraMapState="rgb-ready", FrontSceneABI=1, RearSceneABI=1,
                          FrontCaptureStatus="streaming", RearCaptureStatus="idle")
            tags = fusion_state.CAMERA_KEYS + ("cio2-expired-seal", "independent-video")
            if passive:
                driver.update(OrchardInfraredPolicy="passive-once-v1", InfraredPreviewStatus="tested")
                tags += ("independent-passive",)
            root = endpoint("0:20:3", (0x8086, 0x9d32, 0x8086, 0x7270, 1, 0x048000), tags, driver)
            loaded = f"{call.auto.CAMERA} (0.1.0) {uuid}\n".encode()
            with (patch.object(call.camera, "run", return_value=loaded) as load,
                  patch.object(call.camera, "registry", return_value=[root])):
                self.assertEqual(call.color_states(data), ("streaming", "idle"))
                self.assertRaises(ValueError, call.camera.camera_state, data, "13", "13")
                for change in (dict(macos_build="other"), dict(legacy_camera_kext_loaded=True)):
                    self.assertIsNone(call.color_states(data | change))
                for change in (dict(RearSceneABI=True), dict(OrchardCameraMapState="expired"),
                               dict(FrontCaptureStatus=[]), dict(IORegistryEntryID=0)):
                    with patch.dict(driver, change):
                        self.assertIsNone(call.color_states(data))
                with patch.dict(root, {"orchard,station-video": b"\1"}):
                    self.assertIsNone(call.color_states(data))
                load.return_value = loaded * 2
                self.assertIsNone(call.color_states(data))
                load.return_value = loaded + b"art.lazying.driver.OrchardCamera (0.1.0) AFCE4921-251A-3343-95FF-1F4694AFD502\n"
                legacy = data | dict(legacy_camera_kext_loaded=True)
                self.assertIsNone(call.color_states(legacy))  # legacy service present
                with patch.object(call.camera, "registry", side_effect=[[], [], [root]]):
                    self.assertEqual(call.color_states(legacy), ("streaming", "idle"))
                load.return_value = load.return_value.replace(b"AFCE4921", b"AFCE4922")
                with patch.object(call.camera, "registry", side_effect=AssertionError):
                    self.assertIsNone(call.color_states(legacy))

    def test_only_in_window_kernel_graphics_recovery_is_counted(self):
        boot = UUID(int=1)
        item = dict(bootUUID=str(boot), timestamp="2026-12-21 21:26:04.311000+0800",
                    eventType="logEvent", processID=0, processImagePath="/kernel",
                    senderImagePath=next(iter(call.graphics.IMAGES)),
                    eventMessage="GPURestartSignaled stampIdx=22 type=2")
        when = call.datetime.strptime(item["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z").timestamp()
        rows = [item, item | dict(eventMessage="GPURestartSkipped stampIdx=22 type=2"),
                item | dict(eventMessage="display_change_handler event = <1>"),
                item | dict(bootUUID=str(UUID(int=2))), item | dict(eventType="lossEvent"),
                item | dict(senderImagePath="/other"), item | dict(processID=111),
                item | dict(processImagePath="/other"), item | dict(processID=False),
                item | dict(timestamp="2026-12-21 21:26:05.311000+0800")]
        self.assertEqual(call.recent("\n".join(map(json.dumps, rows)), boot, when, when+1),
                         Counter(graphics=2))

    def test_only_this_extension_boot_and_window(self):
        boot = UUID(int=1)
        root = "/Library/SystemExtensions/test"
        old, previous, guarded, passive, current = map(str, call.BUILDS)
        item = dict(bootUUID=str(boot), processImageUUID=current, timestamp="2026-12-21 12:00:01.250000+0000",
                    processImagePath=root + call.SUFFIX, subsystem="com.apple.cmio",
                    eventMessage="CMIOExtensionProvider.m:51:-[CMIOExtensionStream _initWithLocalizedName:XYZ]")
        first = call.datetime.strptime(item["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z").timestamp()
        events = [item, item | dict(subsystem="other"), item | dict(bootUUID=str(UUID(int=2))),
                  item | dict(processImagePath="/build/export"+call.SUFFIX, processImageUUID=old),
                  item | dict(processImageUUID=previous), item | dict(processImageUUID=guarded),
                  item | dict(processImageUUID=passive),
                  item | dict(processImageUUID=previous, eventMessage=call.POOL),
                  item | dict(processImagePath="/tmp/other"), item | dict(eventMessage=call.POOL),
                  item | dict(processImageUUID=str(UUID(int=5))), item | dict(processImageUUID=old, eventMessage=call.POOL),
                  item | dict(timestamp="2026-12-21 12:00:02.250000+0000"),
                  item | dict(timestamp="2026-12-21 12:00:01.249999+0000"),
                  item | dict(eventMessage="Orchard color stream ended: read=e00002d5"),
                  item | dict(eventMessage=call.POOL+" not a match"),
                  item | dict(eventMessage="Orchard color stream ended: read=NONHEX"),
                  item | dict(eventMessage=23), item | dict(bootUUID=None), [], {}]
        raw = b"\n".join(json.dumps(row).encode() for row in events) + b"\ntruncated"
        self.assertEqual(call.recent(raw, boot, first, first+1),
                         Counter({11:1, 12:1, 13:1, 14:1, 15:1, (12,"pool"):1, (15,"pool"):1, (15,"read"):1}))

    def test_no_healthy_call_claim_on_activity_alone(self):
        state = dict(scene_build=call.camera.DUAL_VIDEO, front_scene=call.camera.SCENE_ATTACHED,
                     driver_status="stream stopped", rear_capture="idle")
        with (patch.object(call.camera, "camera_report", return_value={"front_camera_trial": state}),
              patch.object(call, "evidence") as read, redirect_stdout(StringIO()) as output):
            read.return_value = Counter()
            self.assertEqual(orchard_setup.main(["camera-call"]), 77)
            read.assert_called_once_with(3)
            read.return_value = Counter({11: 20})
            self.assertEqual(call.report(15), 77)
            for build in (12, 13, 14, 15):
                for k in ("pool", "read"):
                    read.return_value = Counter({13: 5, (build, k): 1})
                    self.assertEqual(call.report(15), 77)
            self.assertIn("Camera 12 activity records 0, terminal read errors 1", output.getvalue())
            self.assertIn("Camera 13 activity records 5, terminal read errors 0", output.getvalue())
            read.return_value = Counter({12: 5})
            for bad in ("stream idle timeout", "station mapping changed", "private-data"):
                state["rear_capture"] = bad
                self.assertEqual(call.report(15), 77)
            self.assertNotIn("private-data", output.getvalue())
            state["rear_capture"] = "streaming"
            read.return_value = Counter({13: 6, "graphics": 3})
            self.assertEqual(call.report(3), 77)
            self.assertIn("System graphics recovery messages: 3", output.getvalue())
            read.return_value = Counter({13: 6})
            self.assertEqual(orchard_setup.main(["camera-call", "--minutes", "60"]), 0)
            self.assertIn("remote picture not tested", output.getvalue())
            read.side_effect = OSError()
            self.assertEqual(call.report(1), 77)
            state["scene_build"] = "unknown"
            read.reset_mock()
            self.assertEqual(call.report(1), 77)
            read.assert_not_called()

    def test_bounded_query(self):
        with patch.object(call.camera, "run") as device:
            for minutes in (-1, 0, 61, True, "x"):
                self.assertRaises(ValueError, call.evidence, minutes)
            with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                orchard_setup.main(["camera-call", "--minutes", "0"])
            device.assert_not_called()
