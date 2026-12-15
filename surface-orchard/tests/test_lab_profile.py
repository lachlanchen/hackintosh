from contextlib import redirect_stdout
from copy import deepcopy
from io import StringIO
import os
import plistlib
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_postboot as boot
import camera_runtime as camera
from orchard_setup import main
import stage_lab as lab
import stage_native as native
import stage_preview as preview
import trial_devices as trial
import resume_station as resume


def config():
    props = {lab.IGPU: {"disable-external-gpu": b"\1\0\0\0"}, lab.WLAN: {"orchard,native-wifi-trial": b"\1"},
             lab.CIO2: {"orchard,front-scene-trial": b"\1"}}
    add = [dict(Arch="x86_64", Enabled=True, MinKernel="24.6.0", MaxKernel="24.6.0", BundlePath=path+".kext")
           for path in ("MarvellW8897Kext", "OrchardFrontVideo")]
    station = dict(ACPI=dict(Add=[dict(Path="SSDT-RMDGPU.aml", Enabled=True)]),
                   Kernel=dict(Add=add, Quirks=dict(DisableIoMapper=True)),
                   Misc=dict(Boot=dict(ShowPicker=True, Timeout=5, LauncherOption="Disabled"),
                             Security=dict(AllowSetDefault=False)),
                   DeviceProperties=dict(Add=props), UEFI=dict(Quirks=dict(RequestBootVarRouting=True)))
    passive = deepcopy(station)
    passive["ACPI"]["Add"][0]["Enabled"] = False
    passive["Misc"]["Boot"]["Timeout"] = 0
    passive["DeviceProperties"]["Add"] = {lab.IGPU: {}}
    passive["Kernel"]["Add"] = []
    return station, passive


class LabTests(unittest.TestCase):
    def test_preview_does_not_start_wifi_or_change_gpu_and_picker(self):
        base = lab.configuration(*config())
        new = plistlib.loads(preview.configuration(deepcopy(base)))
        self.assertEqual(new["DeviceProperties"]["Add"][lab.CIO2].pop(camera.PREVIEW_MARKER),b"\1")
        self.assertEqual(new["Kernel"]["Add"][-1]["Comment"],preview.PREVIEW.comment)
        new["Kernel"]["Add"][-1]["Comment"]=base["Kernel"]["Add"][-1]["Comment"]
        self.assertEqual(new,base)
        self.assertNotEqual(preview.PREVIEW.shortcut,lab.LAB.shortcut)
        for marker in (native.START,camera.PREVIEW_MARKER,"orchard,native-wifi-ready"):
            bad=deepcopy(base)
            bad["DeviceProperties"]["Add"][lab.IGPU][marker]=b"\1"
            with self.assertRaises(ValueError):
                preview.configuration(bad)
        with self.assertRaises(ValueError):
            preview.configuration(config()[0])

    def test_native_keeps_display_and_arms_only_the_station(self):
        station, _ = config()
        cfg = plistlib.loads(native.configuration(deepcopy(station)))
        self.assertEqual(cfg["DeviceProperties"]["Add"][lab.WLAN].pop(native.START), b"\x0c")
        self.assertIn("opt-in", cfg["Kernel"]["Add"][-2].pop("Comment"))
        self.assertEqual(cfg, station)
        self.assertEqual(native.NATIVE.shortcut, b"if chainloader /SB2/native/OpenCore.efi; then\n  boot\nfi\n")

    def test_native_rejects_lab_or_prearmed_device(self):
        for prop, values in ((lab.WLAN, {"orchard,native-wifi-ready": b"\1"}),
                             (lab.WLAN, {native.START: b"\x0c"}),
                             (lab.CIO2, {boot.LAB_MARKER: b"\1"}),
                             (lab.IGPU, {native.START: b"\x0c"}),
                             (lab.IGPU, {"disable-external-gpu": b"\0"})):
            cfg, _ = config()
            cfg["DeviceProperties"]["Add"][prop].update(values)
            with self.assertRaises(ValueError):
                native.configuration(cfg)
        cfg, _ = config()
        cfg["ACPI"]["Add"][0]["Enabled"] = False
        with self.assertRaises(ValueError):
            native.configuration(cfg)
        cfg, _ = config()
        cfg["Kernel"]["Add"].insert(0, dict(BundlePath="OrchardGP106Aperture.kext"))
        with self.assertRaises(ValueError):
            native.configuration(cfg)

    def test_limited_change(self):
        station, passive = config()
        cfg = lab.configuration(station, passive)
        self.assertEqual((station, passive), config())
        self.assertEqual(cfg["DeviceProperties"]["Add"][lab.WLAN], station["DeviceProperties"]["Add"][lab.WLAN])
        self.assertEqual(cfg["DeviceProperties"]["Add"][lab.CIO2],
                         {"orchard,front-scene-trial": b"\1", boot.LAB_MARKER: b"\1"})
        self.assertEqual(cfg["DeviceProperties"]["Add"][lab.IGPU], {})
        self.assertIs(cfg["ACPI"]["Add"][0]["Enabled"], False)
        self.assertEqual(cfg["Misc"]["Boot"]["Timeout"], 5)
        self.assertEqual(len(cfg["Kernel"]["Add"]), 2)
        self.assertEqual(lab.LAB.shortcut, b"if chainloader /SB2/lab/OpenCore.efi; then\n  boot\nfi\n")

    def test_unexpected_configuration(self):
        for keys, value in (
                (("ACPI", "Add", 0, "Enabled"), False),
                (("Misc", "Boot", "Timeout"), 0),
                (("Misc", "Security", "AllowSetDefault"), True),
                (("DeviceProperties", "Add", lab.WLAN), {"orchard,native-wifi-ready": b"\1"}),
                (("DeviceProperties", "Add", lab.IGPU), {}),
                (("Kernel", "Quirks", "DisableIoMapper"), False),
                (("Kernel", "Add", 0, "MaxKernel"), "25.0.0"),
                (("Kernel", "Add", 1, "Enabled"), False)):
            station, passive = config()
            node = station
            for k in keys[:-1]:
                node = node[k]
            node[keys[-1]] = value
            with self.subTest(keys=keys), self.assertRaises(ValueError):
                lab.configuration(station, passive)
        for name in ("Other.kext", "OrchardGP106Aperture.kext"):
            station, passive = config()
            station["Kernel"]["Add"].insert(0, {"BundlePath": name})
            with self.assertRaises(ValueError):
                lab.configuration(station, passive)

    def setUp(self):
        self.camera = dict(front_scene=boot.SCENE_ATTACHED, scene_build=boot.DUAL_VIDEO,
                           driver_status="idle", rear_capture="stream stopped", infrared_id="idle")
        self.data = dict(macos_build="24G720", ac_power=True, intel_accelerator_attached=True,
                         lab_trial=boot.LAB_PASSIVE, gtx_pci="0000:02:00.0", legacy_camera_kext_loaded=False,
                         gpu_aperture={"state":"not attached", "silicon_verified":False},
                         marvell_build="native-binding-trial", native_revision="binding-6",
                         marvell_controller_attached=False,
                         marvell_interface_published=False, front_camera_trial=self.camera, native_gate="waiting")

        self.controller = dict(IOObjectClass="MarvellW8897Controller", CFBundleIdentifier="brainworks.driver.MarvellW8897",
                    IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True, MarvellAutoStart=False,
                    MarvellBringupStage="unsupported", MarvellBringupReason="no-grounded-reset-semantic",
                    MarvellBAR0MapStatus="indexed-resource", MarvellBAR2MapStatus="indexed-resource")

    def test_interrupted_station_is_not_a_general_lab_exception(self):
        login=self.data | dict(boot_session="same", observation_status="complete",
            native_revision="binding-12",marvell_bluetooth_usb=False,
            front_camera_trial=self.camera | dict(infrared_light="idle",infrared_pattern="locked"))
        now=login | dict(marvell_controller_attached=True,native_gate="matching",
            lab_trial="GTX not confirmed under RP05",
            gtx_pci="no PCI 10de:1c20 enumerated under the Surface base bridge")
        self.assertTrue(resume.eligible(login,now))
        for change in (dict(boot_session="new"),dict(marvell_interface_published=True),
                       dict(marvell_bluetooth_usb=True),dict(native_revision="binding-11"),
                       dict(gpu_aperture={}),dict(intel_accelerator_attached=False),
                       dict(front_camera_trial=now["front_camera_trial"]|dict(infrared_light="busy"))):
            self.assertFalse(resume.eligible(login,now|change))
            self.assertFalse(resume.eligible(login|change,now))
        self.assertFalse(resume.eligible(login|dict(observation_status="incomplete"),now))
        self.assertFalse(resume.eligible(now,now))
        self.assertFalse(resume.eligible(login,login))
        for action in ("start","attach","ir-pulse","ir-standby","ir-pattern"):
            with self.assertRaises(ValueError):
                trial.request(now,action,[self.controller])

    def test_resume_requires_distinct_quiet_branches(self):
        def node(number, kind, *children, **extra):
            return dict(IORegistryEntryID=number, IOObjectClass=kind, IOServiceBusyState=0,
                        IOPowerManagement={"CurrentPowerState": 2},
                        IORegistryEntryChildren=list(children), **extra)

        def root(index, bridge, address):
            return node(index+1, "IOPCIDevice", bridge, IORegistryEntryName=f"RP0{index+1}",
                        pcidebug=address, **{"vendor-id": (0x8086).to_bytes(4,"little"),
                                            "device-id": (0x9d10+index).to_bytes(4,"little")})

        gate = node(6, "OrchardNativeGate")
        card = node(7, "MarvellW8897Controller")
        radio = node(4, "IOPCIDevice", gate, card, IOPCIExpressLinkStatus=0x1011)
        network = root(0, node(2, "IOPCI2PCIBridge", radio), "0:28:0(1:1)")
        network["IOPCIExpressLinkStatus"] = 0x7011
        graphics = node(3, "IOPCI2PCIBridge")
        base = root(4, graphics, "0:28:4(2:2)")
        with patch.object(trial, "station_phase", return_value="controller attached; firmware bands absent") as phase:
            def observe():
                return resume.identity(self.data, [network], [base], [card])
            self.assertEqual(observe(), (5, 3, 1, 2, 4, 6, 7))
            for target, changes in (
                    (card, dict(IOServiceBusyState=1)), (gate, dict(IORegistryEntryID=7)),
                    (network, dict(IOPCIExpressLinkStatus=0)), (radio, dict(IOPCIExpressLinkStatus=0)),
                    (base, dict(IOPowerManagement={"CurrentPowerState":1})),
                    (graphics, dict(IORegistryEntryChildren=[{}])),
                    (base, dict(pcidebug="0:28:4(1:1)")), (network, {"device-id": b""}),
                    (radio, dict(IORegistryEntryChildren=[card, gate, {}]))):
                with patch.dict(target, changes), self.assertRaises(ValueError):
                    observe()
            phase.return_value = None
            with self.assertRaises(ValueError):
                observe()

    def test_resume_stop_on_status_or_changed_controller(self):
        pristine="registered=0 initComplete=0 initStatus=0 hwSpecStatus=0 lastEvent=0x0 eventCount=0"
        with tempfile.TemporaryDirectory() as folder, patch.object(resume,"inspect") as inspect, \
             patch.object(resume.subprocess,"check_output") as status,patch.object(resume.subprocess,"run") as send:
            marker=Path(folder)/"attempt"
            inspect.return_value=(marker,(1,2))
            resume.complete(False)
            status.assert_not_called()
            for field in pristine.split():
                status.return_value=pristine.replace(field,field[:-1]+"1")
                with self.assertRaises(ValueError): resume.complete(True)
            status.return_value=pristine
            inspect.side_effect=[(marker,(1,2)),(marker,(1,3))]
            with self.assertRaises(ValueError): resume.complete(True)
            send.assert_not_called()
            self.assertFalse(marker.exists())
            inspect.side_effect=None
            send.side_effect=OSError("interrupted")
            with self.assertRaises(OSError): resume.complete(True)
            self.assertTrue(marker.exists())
            with self.assertRaises(FileExistsError): resume.complete(True)
            self.assertEqual(send.call_count,1)

    def test_runtime_identity(self):
        values = {"vendor-id":0x10de, "device-id":0x1c20, "subsystem-vendor-id":0x1414,
                  "subsystem-id":0x24, "revision-id":0xa1, "class-code":0x030200}
        gpu = {k:v.to_bytes(4, "little") for k,v in values.items()}
        gpu.update(IOObjectClass="IOPCIDevice", pcidebug="2:0:0")
        base = dict(nodes=[{boot.LAB_MARKER:b"\1"}], loaded="", bdf=b"0000:02:00.0",
                    ports=[{"IORegistryEntryChildren":[gpu]}], camera=self.camera, uuid=boot.BINDING_UUID)
        with patch.object(boot, "run", return_value=b"-v dart=0\n") as cmd, \
                patch.object(boot, "registry", return_value=[]) as registry:
            self.assertEqual(boot.lab_state(**base), boot.LAB_PASSIVE)
            guarded=self.camera | dict(infrared_light="idle")
            one=base|dict(camera=guarded|dict(infrared_pattern="locked",infrared_preview="locked"),
                          nodes=[{boot.LAB_MARKER:b"\1",camera.PREVIEW_MARKER:b"\1"}],
                          uuid=boot.RECOVERY_BINDING_UUID)
            self.assertEqual(boot.lab_state(**one),boot.LAB_PREVIEW)
            for change in (dict(nodes=base["nodes"]),dict(uuid=boot.SESSION_BINDING_UUID),
                           dict(camera=guarded|dict(infrared_pattern="locked")),
                           dict(nodes=[{camera.PREVIEW_MARKER:b"\1"}])):
                self.assertNotIn(boot.lab_state(**(one|change)),(None,boot.LAB_PASSIVE,boot.LAB_PREVIEW))
            self.assertEqual(boot.lab_state(**(base | dict(camera=guarded,uuid=boot.SCAN_BINDING_UUID))),
                             boot.LAB_PASSIVE)
            self.assertEqual(boot.lab_state(**(base | dict(camera=guarded,uuid=boot.JOIN_BINDING_UUID))),
                             boot.LAB_PASSIVE)
            for change in (dict(camera=guarded),dict(uuid=boot.SCAN_BINDING_UUID),dict(uuid=boot.JOIN_BINDING_UUID)):
                self.assertNotEqual(boot.lab_state(**(base|change)),boot.LAB_PASSIVE)
            self.assertIsNone(boot.lab_state(**(base | dict(nodes=[{}]))))
            for change in (dict(nodes=[{boot.LAB_MARKER:b"\0"}]), dict(ports=[]), dict(uuid=boot.NATIVE_UUID),
                           dict(bdf=None), dict(camera={}), dict(loaded="art.lazying.driver.OrchardGP106Aperture")):
                self.assertNotIn(boot.lab_state(**(base | change)), (None, boot.LAB_PASSIVE))
            for key in (*values, "orchard,gp106-manual-trial"):
                with patch.dict(gpu, {key: b"\1"}):
                    self.assertNotEqual(boot.lab_state(**base), boot.LAB_PASSIVE)
            for cmd.return_value in (b"dart=1", b"", b"dart=0 dart=1"):
                self.assertNotEqual(boot.lab_state(**base), boot.LAB_PASSIVE)
            cmd.return_value = b"dart=0"
            registry.return_value = [{}]
            self.assertNotEqual(boot.lab_state(**base), boot.LAB_PASSIVE)

    def test_binding_must_agree_across_registry_views(self):
        gate = dict(IOObjectClass="OrchardNativeGate", CFBundleIdentifier="brainworks.driver.MarvellW8897",
                    OrchardNativeRevision="binding-6", OrchardNativeState="waiting")
        root = {"IOObjectClass":"IOPCIDevice", "pcidebug":"1:0:0", "orchard,native-wifi-trial":b"\1",
                "acpi-path":"IOACPIPlane:/_SB/PCI0@0/RP01@1c0000/PXSX@0", "vendor-id":b"\xab\x11\0\0",
                "device-id":b"\x38\x2b\0\0", "subsystem-vendor-id":b"\7\0\0\0",
                "subsystem-id":b"\x5e\4\0\0", "IORegistryEntryChildren":[gate]}
        data = self.data
        self.assertIn("waiting", trial.station_phase(data, [root], []))
        revised=data|dict(native_revision="binding-7")
        self.assertIsNone(trial.station_phase(revised, [root], []))
        with patch.dict(gate,OrchardNativeRevision="binding-7"):
            self.assertIn("waiting",trial.station_phase(revised,[root],[]))
            self.assertIsNone(trial.station_phase(data,[root],[]))
        for changes in ({"device-id":b""}, {"acpi-path":""}, {"orchard,native-wifi-ready":b"\1"},
                        {"IORegistryEntryChildren":[gate,gate]}, {"IORegistryEntryChildren":[{}]}):
            self.assertIsNone(trial.station_phase(data, [root | changes], []))
        with patch.object(trial, "registry", side_effect=[[], [root]]) as read, redirect_stdout(StringIO()):
            self.assertEqual(trial.station_snapshot(data), [])
            self.assertEqual(read.call_count, 2)
        gate["OrchardNativeState"] = "matching"
        root["orchard,native-wifi-ready"] = b"\1"
        data = data | dict(native_gate="matching")
        with patch.object(trial, "registry", side_effect=[[], [root]]), self.assertRaisesRegex(ValueError,"stable"):
            trial.station_snapshot(data)
        data.update(marvell_controller_attached=True)
        card = self.controller | dict(IORegistryEntryID=21)
        root["IORegistryEntryChildren"].append(card)
        self.assertTrue(trial.completed("attach", [card]))
        self.assertIn("controller attached", trial.station_phase(data, [root], [card]))
        for changes in (dict(IORegistryEntryID=20), dict(OrchardNoticeError=0), dict(MarvellFirmwareBands=0),
                        dict(MarvellAutoStart=True), dict(OrchardStationStopped=True), dict(OrchardNativePort=True)):
            self.assertIsNone(trial.station_phase(data, [root], [card | changes]))
        port = {"IOObjectClass":"OrchardPort", "BSD Name":"en6", "OrchardStationReady":True,
                "IORegistryEntryID":22, "IOInterfaceType":6}
        sta = dict(IOObjectClass="OrchardInfra", IOInterfaceName="en6", IORegistryEntryID=23)
        card.update(OrchardNativePort=True, MarvellFirmwareBands=3, IORegistryEntryChildren=[port,sta])
        self.assertIsNone(trial.station_phase(data, [root], [card]))
        data.update(marvell_interface_published=True)
        self.assertIn("registered", trial.station_phase(data, [root], [card]))
        stale = card | dict(IORegistryEntryChildren=[port, sta | dict(IORegistryEntryID=24)])
        self.assertIsNone(trial.station_phase(data, [root], [stale]))
        self.assertIsNone(trial.station_phase(data, [root,root], [card]))

    def test_manual_steps_only(self):
        data = self.data
        old = data | dict(marvell_build="native-width-blocked")
        for action in ("infrared", "attach", "start", "start-daily"):
            with self.assertRaisesRegex(ValueError, "binding-5"):
                trial.request(old, action, [])
        self.assertEqual(trial.request(data, "infrared", []), [trial.IR, "--probe"])
        self.assertEqual(trial.request(data, "attach", []), [trial.ATTACH, "--attach"])
        checked = data | dict(front_camera_trial=self.camera | dict(infrared_id="OV7251 ID 0x7750 in standby"))
        self.assertEqual(trial.request(checked, "attach", []), [trial.ATTACH, "--attach"])
        with self.assertRaises(ValueError):
            trial.request(checked, "infrared", [])
        card = self.controller
        matching = checked | dict(native_gate="matching", marvell_controller_attached=True)
        self.assertEqual(trial.request(matching, "start", [card]), [trial.TOOL, "--start-core", trial.IMAGE])
        with self.assertRaises(ValueError):
            trial.request(matching | dict(front_camera_trial=self.camera), "infrared", [card])
        for change in (dict(lab_trial="unexpected"), dict(lab_trial=None), dict(gtx_pci="unknown"),
                       dict(marvell_build="native-attach-blocked"), dict(marvell_controller_attached=True),
                       dict(gpu_aperture={"state":"checking"}), dict(intel_accelerator_attached=False),
                       dict(native_gate="matching"), dict(front_camera_trial=self.camera | dict(infrared_id="error")),
                       dict(front_camera_trial=self.camera | dict(driver_status="streaming"))):
            for action in ("infrared", "attach"):
                with self.subTest(action=action, change=change), self.assertRaises(ValueError):
                    trial.request(data | change, action, [])

    def test_guard_identity_is_not_interchangeable(self):
        driver=dict(IOObjectClass="OrchardFrontVideo",FrontNativeField=True,FrontPackedField=True,
                    RearSceneABI=1,FrontContinuousRate=24,RearContinuousRate=24,FrontSceneWarmup=3,
                    FrontBurstCount=4,FrontField="full",FrontCaptureStatus="idle",RearCaptureStatus="idle")
        for uuid,keys in ((camera.DUAL_UUID,0),(camera.DEVICES_CAMERA_UUID,1),(camera.GUARD_CAMERA_UUID,3),
                          (camera.PATTERN_CAMERA_UUID,7)):
            loaded="art.lazying.driver.OrchardFrontVideo (1.0) "+uuid
            for mask in range(8):
                test=dict(driver)
                if mask&1:
                    test["InfraredIDStatus"]="idle"
                if mask&2:
                    test["InfraredLightStatus"]="idle"
                if mask&4:
                    test["InfraredPatternStatus"]="locked"
                status=camera.scene_build([dict(IORegistryEntryChildren=[test])],loaded)
                self.assertEqual(status["scene_build"]==boot.DUAL_VIDEO,mask==keys)
                self.assertEqual("infrared_light" in status,mask==keys and keys in (3,7))
                self.assertEqual("infrared_pattern" in status,mask==keys==7)

    def test_preview_driver_marker_abi_and_deadline(self):
        driver=dict(IOObjectClass="OrchardFrontVideo",FrontNativeField=True,FrontPackedField=True,
                    RearSceneABI=1,FrontContinuousRate=24,RearContinuousRate=24,FrontSceneWarmup=3,
                    FrontBurstCount=4,FrontField="full",FrontCaptureStatus="idle",RearCaptureStatus="idle",
                    InfraredIDStatus="idle",InfraredLightStatus="idle",InfraredPatternStatus="locked",
                    InfraredPreviewABI=1,InfraredPreviewStatus="locked")
        def build(updated,marker=b"\1",uuid=camera.PREVIEW_CAMERA_UUID):
            root={camera.PREVIEW_MARKER:marker,"IORegistryEntryChildren":[driver|updated]}
            return camera.scene_build([root],"art.lazying.driver.OrchardFrontVideo (1.0) "+uuid)
        self.assertEqual(build({})["infrared_preview"],"locked")
        self.assertEqual(build(dict(InfraredPreviewStatus="armed",InfraredPreviewDeadlineUS=300))["infrared_preview"],"armed")
        invalid=(dict(InfraredPreviewABI=True),dict(InfraredPreviewABI=2),dict(InfraredPreviewStatus=None),
                 dict(InfraredPreviewStatus="armed"),dict(InfraredPreviewDeadlineUS=2),
                 dict(InfraredPreviewStatus="armed",InfraredPreviewDeadlineUS=True))
        for result in [build({},None),build({},uuid=camera.PATTERN_CAMERA_UUID),*(build(i) for i in invalid)]:
            self.assertNotEqual(result["scene_build"],camera.DUAL_VIDEO)

    def test_preview_requires_fresh_pattern_and_excludes_radio(self):
        data = self.data | dict(native_revision="binding-12",lab_trial=boot.LAB_PREVIEW)
        idle = self.camera | dict(infrared_light="idle",infrared_pattern="locked",infrared_preview="locked")
        pulse = idle | dict(infrared_light="white indicator GPIO cycled")
        armed = pulse | dict(infrared_id="OV7251 standby; SC_REG5 zero",infrared_pattern=trial.PATTERN_ARMED)
        passed = armed | dict(infrared_pattern=trial.PATTERN_OK,infrared_preview="tested")
        done = passed | dict(infrared_preview="passive exposure stopped")
        def step(cam,action,**changes):
            return trial.request(data|dict(front_camera_trial=cam)|changes,action,[])
        self.assertEqual(step(idle,"ir-pulse"),[trial.GUARD,"--pulse"])
        self.assertEqual(step(pulse,"ir-standby"),[trial.GUARD,"--standby"])
        self.assertEqual(step(armed,"ir-pattern"),[trial.IR_PATTERN,"--bars"])
        self.assertEqual(step(passed,"ir-still"),[trial.IR_STILL,"--allow-still"])
        for cam in (idle,done):
            self.assertEqual(step(cam,"attach"),[trial.RECOVERY_ATTACH,"--attach"])
        for cam in (idle,pulse,armed,done,passed|dict(infrared_preview="armed")):
            with self.assertRaises(ValueError):
                step(cam,"ir-still")
        for state in ("armed","consumed","tested","expired","IR shutdown unconfirmed"):
            with self.assertRaises(ValueError):
                step(passed|dict(infrared_preview=state),"attach")
        for change in (dict(native_gate="matching"), dict(lab_trial=boot.LAB_PASSIVE),
                       dict(native_revision="binding-11"), dict(gtx_pci=None), dict(ac_power=False),
                       dict(marvell_controller_attached=True)):
            with self.assertRaises(ValueError):
                step(passed,"ir-still",**change)
        with self.assertRaises(ValueError):
            camera.camera_state(data|dict(front_camera_trial=idle|dict(front_field="full")),"11","11")

    def test_preview_observer_never_opens_a_camera(self):
        idle = self.camera | dict(infrared_light="idle",infrared_pattern="locked",
                                  infrared_preview="locked",front_field="full")
        data = self.data | dict(native_revision="binding-12",lab_trial=boot.LAB_PREVIEW,
                                front_camera_trial=idle,marvell_bluetooth_usb=False)
        with patch.object(preview,"report",return_value=data) as report, \
                patch.object(preview.os,"getuid",return_value=501), \
                patch.object(preview,"registry",return_value=[]) as reg, \
                patch.object(preview,"station_snapshot",return_value=[]), \
                patch.object(preview,"camera_wiring",return_value=True), \
                patch.object(preview,"route_present",return_value=True), \
                patch.object(preview,"verify_stream_release") as check, \
                patch.object(trial.subprocess,"run") as launch, redirect_stdout(StringIO()):
            self.assertEqual(main(["check-preview-boot"]),0)
            check.assert_called_once_with(("11",))
            for bad in (dict(marvell_bluetooth_usb=True),dict(lab_trial=boot.LAB_PASSIVE),
                        dict(front_camera_trial=idle|dict(front_field="standard"))):
                report.return_value=data|bad
                self.assertEqual(main(["check-preview-boot"]),77)
            report.return_value=data
            for name in (preview.START, preview.NORMAL_START):
                reg.side_effect=lambda kind, key, depth: [{}] if key==name else []
                self.assertEqual(main(["check-preview-boot"]),77)
            reg.side_effect=None
            reg.return_value=[{}]
            self.assertEqual(main(["check-preview-boot"]),77)
            launch.assert_not_called()

    def test_pattern_only_after_guarded_standby_or_skip_ir_entirely(self):
        idle=self.camera|dict(infrared_light="idle",infrared_pattern="locked")
        pulse=idle|dict(infrared_light="white indicator GPIO cycled")
        armed=pulse|dict(infrared_id="OV7251 standby; SC_REG5 zero",infrared_pattern=trial.PATTERN_ARMED)
        session=self.data|dict(native_revision="binding-11")
        def step(state,action,**changes):
            return trial.request(session|dict(front_camera_trial=state)|changes,action,[])
        self.assertEqual(step(idle,"ir-pulse"),[trial.GUARD,"--pulse"])
        self.assertEqual(step(pulse,"ir-standby"),[trial.GUARD,"--standby"])
        self.assertEqual(step(armed,"ir-pattern"),[trial.IR_PATTERN,"--bars"])
        passed=armed|dict(infrared_pattern=trial.PATTERN_OK)
        expired=armed|dict(infrared_pattern="expired")
        for state in (idle,passed,expired):
            self.assertEqual(step(state,"attach"),[trial.SESSION_ATTACH,"--attach"])
            self.assertEqual(step(state,"attach",native_revision="binding-12"),[trial.RECOVERY_ATTACH,"--attach"])
            with self.assertRaises(ValueError):
                step(state,"ir-pattern")
        for state in (idle,pulse,armed,passed):
            for action in (*trial.IR_STEPS,"attach"):
                with self.assertRaises(ValueError):
                    step(state,action,native_revision="binding-9")
                with self.assertRaises(ValueError):
                    step(state,action,lab_trial=None)
        for action in (*trial.IR_STEPS,"attach"):
            for state in (self.camera|dict(infrared_light="idle"),armed|dict(infrared_pattern="failed"),
                          armed|dict(infrared_pattern="locked"),idle|dict(infrared_pattern=trial.PATTERN_ARMED)):
                with self.assertRaises(ValueError):
                    step(state,action)
        with self.assertRaises(ValueError):
            step(armed,"attach")
        for change in (dict(native_gate="matching"),dict(ac_power=False),dict(gtx_pci=None)):
            with self.assertRaises(ValueError):
                step(armed,"ir-pattern",**change)
        with self.assertRaises(ValueError):
            step(armed|dict(rear_capture="streaming"),"ir-pattern")

    def test_guard_steps_are_optional_but_ordered(self):
        idle=self.camera|dict(infrared_light="idle")
        pulse=idle|dict(infrared_light="white indicator GPIO cycled")
        done=pulse|dict(infrared_id="OV7251 standby; SC_REG5 zero")
        def step(state,action,**changes):
            data=dict(self.data,native_revision="binding-7",front_camera_trial=state)
            return trial.request(data|changes,action,[])
        self.assertEqual(step(idle,"ir-pulse"),[trial.GUARD,"--pulse"])
        self.assertEqual(step(pulse,"ir-standby"),[trial.GUARD,"--standby"])
        for state in (idle,done):
            self.assertEqual(step(state,"attach"),[trial.SCAN_ATTACH,"--attach"])
            self.assertEqual(step(state,"attach",native_revision="binding-8"),[trial.JOIN_ATTACH,"--attach"])
            self.assertEqual(step(state,"attach",native_revision="binding-9"),[trial.PERSONAL_ATTACH,"--attach"])
            self.assertEqual(step(state,"attach",native_revision="binding-10"),[trial.CHANNEL_ATTACH,"--attach"])
        for state in (pulse,self.camera,idle|dict(infrared_id="power failed")):
            with self.assertRaises(ValueError):
                step(state,"attach",native_revision="binding-8")
            with self.assertRaises(ValueError):
                step(state,"attach",native_revision="binding-9")
            with self.assertRaises(ValueError):
                step(state,"attach",native_revision="binding-10")
        for state in (idle,pulse,done,self.camera,idle|dict(infrared_id="power failed"),
                      pulse|dict(infrared_id="IR shutdown unconfirmed")):
            for action in ("ir-pulse","ir-standby","infrared","attach"):
                if ((state==idle and action=="ir-pulse") or (state==pulse and action=="ir-standby") or
                        (state in (idle,done) and action=="attach")):
                    continue
                with self.subTest(state=state,action=action),self.assertRaises(ValueError):
                    step(state,action)
        for change in (dict(native_revision="binding-6"),dict(lab_trial=None),dict(native_gate="matching")):
            with self.assertRaises(ValueError):
                step(idle,"ir-pulse",**change)

    def test_busy_request_never_runs(self):
        with patch.object(trial.os, "getuid", return_value=501), patch.object(sys, "argv", ["trial", "attach"]), \
                patch.object(trial, "observe_or_request") as run, Path(trial.__file__).open("rb") as lock:
            trial.fcntl.flock(lock, trial.fcntl.LOCK_EX | trial.fcntl.LOCK_NB)
            with self.assertRaisesRegex(ValueError, "Another trial"):
                trial.main()
            run.assert_not_called()

    def test_radio_swap_is_bounded_and_rolls_back(self):
        with tempfile.TemporaryDirectory() as folder, patch.object(lab, "LAB") as prior, \
                patch("update_front_scene.subprocess.run") as sync:
            root = Path(folder).resolve()
            prior.profile = root/"private"
            profile = root/"media"/"lab"
            for path in (profile, prior.profile):
                (path/lab.WIFI_BIN).parent.mkdir(parents=True)
                (path/lab.WIFI_BIN).write_bytes(b"original")
                (path/"config.plist").write_bytes(b"unchanged")
            fresh = root/"candidate"
            fresh.write_bytes(b"fixed")
            pin = lab.digest(fresh)
            files = lab.inventory(profile)
            target = profile/lab.WIFI_BIN

            def check(path, expected):
                self.assertEqual(lab.inventory(path), expected)
                if expected[lab.WIFI_BIN] == pin and bad_readback:
                    raise ValueError("test readback failed")

            with patch.object(lab, "validate", side_effect=check):
                def upgrade(media=lambda: None):
                    lab.switch_radio(profile, fresh, files, pin, media)
                bad_readback = False
                with patch.object(lab, "replace", side_effect=ValueError("device removed")), \
                        self.assertRaisesRegex(ValueError,"device removed"):
                    upgrade()
                self.assertEqual(lab.inventory(profile), files)
                calls = 0
                def changed():
                    nonlocal calls
                    calls += 1
                    if calls >= 3:
                        raise ValueError("not the same media")
                with self.assertRaisesRegex(ValueError, "not the same"):
                    upgrade(changed)
                self.assertEqual(lab.inventory(profile), files)
                saved = prior.profile/lab.WIFI_BIN
                saved.write_bytes(b"unknown")
                with self.assertRaisesRegex(ValueError, "rollback"):
                    upgrade()
                saved.write_bytes(b"original")
                sync.assert_not_called()
                bad_readback = True
                with self.assertRaisesRegex(ValueError, "readback"):
                    upgrade()
                self.assertEqual(lab.inventory(profile), files)
                self.assertEqual(sync.call_count, 2)
                bad_readback = False
                upgrade()
                self.assertEqual(lab.inventory(profile), files | {lab.WIFI_BIN:pin})
                self.assertEqual(target.read_bytes(), b"fixed")
                self.assertEqual(lab.inventory(prior.profile), files)
                self.assertEqual(list(profile.parent.iterdir()), [profile])

    @unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_JOIN")=="1", "requires both private 385-file profiles")
    def test_private_join_rollback_on_scratch_only(self):
        self.rehearse_radio(lab.GUARDED,lab.JOIN,lab.RADIO_7,lab.RADIO_8)

    @unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_PERSONAL")=="1", "requires both private 385-file profiles")
    def test_private_personal_rollback_on_scratch_only(self):
        self.rehearse_radio(lab.JOIN,lab.PERSONAL,lab.RADIO_8,lab.RADIO_9)

    @unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_CHANNEL")=="1", "requires both private 385-file profiles")
    def test_private_channel_rollback_on_scratch_only(self):
        self.rehearse_radio(lab.PERSONAL,lab.CHANNEL,lab.RADIO_9,lab.RADIO_10)

    @unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_RECOVERY")=="1", "requires both private 385-file profiles")
    def test_private_recovery_radio_rollback_on_scratch_only(self):
        self.rehearse_radio(lab.SESSION,lab.RECOVERY,lab.RADIO_11,lab.RADIO_12)

    @unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_SESSION")=="1", "requires both private 385-file profiles")
    def test_private_session_pair_and_interrupted_rollback(self):
        old,new=lab.PERSONAL.profile,lab.SESSION.profile
        before,after=lab.inventory(old),lab.inventory(new)
        self.assertEqual(len(before),385)
        self.assertEqual(before[lab.WIFI_BIN],lab.RADIO_9)
        self.assertEqual(before[lab.KEY],lab.GUARD_BINARY)
        self.assertEqual(after,before|{lab.KEY:lab.PATTERN_BINARY,lab.WIFI_BIN:lab.RADIO_11})
        with tempfile.TemporaryDirectory(dir=lab.ROOT/"build") as tmp, \
                patch("normal_front.mounted") as mounted, \
                patch("usb_gpu_visibility.verify_inputs",return_value=({}, {}, None, None)):
            scratch=Path(tmp).resolve()
            self.assertEqual(scratch.parent,lab.ROOT/"build")
            profile=scratch/"SB2"/"lab"
            shutil.copytree(old,profile,symlinks=True,copy_function=shutil.copyfile)
            (scratch/"lab.cfg").write_bytes(lab.LAB.shortcut)
            def run(rollback=False,files=after):
                lab.update_pair(scratch,None,before,files,rollback,trial=lab.SESSION)
            for key in (lab.KEY,lab.WIFI_BIN,"config.plist"):
                with self.assertRaisesRegex(ValueError,"transition"):
                    run(files=after|{key:"changed"})
            real=lab.replace
            for key in (lab.KEY,lab.WIFI_BIN):
                def interrupted(target,source,*args,**kwargs):
                    self.assertEqual(target,profile)
                    real(target,source,*args,**kwargs)
                    if source==new/key:
                        raise KeyboardInterrupt
                with patch.object(lab,"replace",side_effect=interrupted),self.assertRaises(KeyboardInterrupt):
                    run()
                self.assertEqual(lab.inventory(profile),before)
                # Power lost between FAT renames: a fresh process can only go back.
                shutil.copyfile(new/key,profile/key)
                with self.assertRaisesRegex(ValueError,"profile"):
                    run()
                self.assertEqual(lab.inventory(profile),before|{key:after[key]})
                run(True)
                self.assertEqual(lab.inventory(profile),before)
            run()
            self.assertEqual(lab.inventory(profile),after)
            run(True)
            self.assertEqual(lab.inventory(profile),before)
            self.assertEqual(lab.inventory(old),before)
            self.assertEqual(lab.inventory(new),after)
            self.assertTrue(mounted.called)

    def rehearse_radio(self,previous,next_trial,old,new):
        before,after=lab.inventory(previous.profile),lab.inventory(next_trial.profile)
        self.assertEqual(len(before),385)
        self.assertEqual(after,before|{lab.WIFI_BIN:new})
        self.assertEqual(before[lab.WIFI_BIN],old)
        with tempfile.TemporaryDirectory(dir=lab.ROOT/"build") as tmp, \
                patch("normal_front.mounted") as mounted, \
                patch("usb_gpu_visibility.verify_inputs",return_value=({}, {}, None, None)):
            scratch=Path(tmp).resolve()
            profile=scratch/"SB2"/"lab"
            self.assertEqual(scratch.parent,lab.ROOT/"build")
            shutil.copytree(previous.profile,profile,symlinks=True,copy_function=shutil.copyfile)
            (scratch/"lab.cfg").write_bytes(lab.LAB.shortcut)
            def run(rollback=False,files=after):
                lab.update_pair(scratch,None,before,files,rollback,trial=next_trial)
            with self.assertRaisesRegex(ValueError,"Only the radio"):
                run(files=after|{"config.plist":"different"})
            actual=lab.replace
            def interrupt(target,source,*args,**kwargs):
                self.assertEqual(target,profile)
                actual(target,source,*args,**kwargs)
                if source==next_trial.profile/lab.WIFI_BIN:
                    raise OSError("interrupted after replacement")
            with patch.object(lab,"replace",side_effect=interrupt),self.assertRaisesRegex(OSError,"interrupted"):
                run()
            self.assertEqual(lab.inventory(profile),before)
            run()
            self.assertEqual(lab.inventory(profile),after)
            run(True)
            self.assertEqual(lab.inventory(profile),before)
            self.assertEqual(lab.inventory(previous.profile),before)
            self.assertEqual(lab.inventory(next_trial.profile),after)
            self.assertTrue(mounted.called)

    def test_pair_swap_error_after_either_rename(self):
        with tempfile.TemporaryDirectory() as tmp,patch("update_front_scene.subprocess.run"):
            old,new,profile=[Path(tmp).resolve()/k for k in ("old","new","usb/lab")]
            for root in (old,new,profile):
                for key in (lab.WIFI_BIN,lab.KEY,"config.plist"):
                    (root/key).parent.mkdir(exist_ok=True,parents=True)
                    (root/key).write_text("new" if root==new and key!="config.plist" else "old")
            before,after=lab.inventory(old),lab.inventory(new)
            def validate(folder,files):
                self.assertEqual(lab.inventory(folder),files)
            replace=lab.replace
            with patch.object(lab,"validate",side_effect=validate):
                for fail in (lab.KEY,lab.WIFI_BIN):
                    def write(target,source,*args,key):
                        replace(target,source,*args,key=key)
                        if source==new/fail:
                            raise OSError("interrupted after rename")
                    with patch.object(lab,"replace",side_effect=write),self.assertRaises(OSError):
                        lab.switch_pair(profile,old,new,before,after,lambda:None)
                    validate(profile,before)
                with self.assertRaises(ValueError):
                    lab.switch_pair(profile,old,new,before,after|{"config.plist":"bad"},lambda:None)
                lab.switch_pair(profile,old,new,before,after,lambda:None)
                validate(profile,after)
                lab.switch_pair(profile,new,old,after,before,lambda:None)
                validate(profile,before)
                self.assertEqual(list(profile.parent.iterdir()),[profile])

    def test_old_in_memory_requires_new_media(self):
        old = self.data | dict(marvell_build="native-width-blocked")
        with patch.object(lab.os, "getuid", return_value=501), patch.object(lab, "report",return_value=old), \
                patch.object(lab, "station_snapshot") as read, patch.object(lab, "review") as check, \
                redirect_stdout(StringIO()) as output:
            check.side_effect = ValueError("old USB")
            with self.assertRaisesRegex(ValueError, "old USB"):
                main(["check-lab-boot"])
            self.assertNotIn("configfile", output.getvalue())
            check.side_effect = None
            self.assertEqual(main(["check-lab-boot"]), 0)
            self.assertIn("configfile /lab.cfg", output.getvalue())
            read.assert_not_called()

    def test_running_scan_driver_never_uses_media_as_evidence(self):
        current=self.data|dict(native_revision="binding-7",front_camera_trial=self.camera|dict(infrared_light="idle"))
        with patch.object(lab.os,"getuid",return_value=501), patch.object(lab,"review") as review, \
                patch.object(lab,"route_present",return_value=True), patch.object(lab,"station_snapshot") as snapshot, \
                patch.object(lab,"report") as report:
            for data in (self.data, current, current|dict(native_gate="matching"),
                         current|dict(lab_trial=None),current|dict(lab_trial="unexpected driver set"),
                         current|dict(marvell_build="native-width-blocked"),current|dict(front_camera_trial=self.camera),
                         current|dict(native_revision=None),current|dict(native_gate=None),current|dict(ac_power=False)):
                report.return_value=data
                valid = data in (current, current | dict(native_gate="matching"))
                with self.subTest(data=data),redirect_stdout(StringIO()) as output:
                    self.assertEqual(main(["check-lab-boot","--require-scan"]),0 if valid else 77)
                    self.assertEqual("scan driver loaded" in output.getvalue(),valid)
                    self.assertNotIn("configfile", output.getvalue())
            review.assert_not_called()
            self.assertEqual(snapshot.call_count,3)

    def test_personal_and_channel_need_the_exact_live_driver(self):
        current=self.data|dict(front_camera_trial=self.camera|dict(infrared_light="idle"))
        with patch.object(lab.os,"getuid",return_value=501), patch.object(lab,"review") as review, \
                patch.object(lab,"route_present",return_value=True), patch.object(lab,"station_snapshot"), \
                patch.object(lab,"report") as report:
            for expected,option in ((9,"--require-personal"),(10,"--require-channel"),(11,"--require-session")):
                for revision in (8,9,10,11,12):
                    camera_state=current["front_camera_trial"]
                    if revision==11:
                        camera_state=camera_state|dict(infrared_pattern="locked")
                    for change in ({},{"native_gate":"matching"},{"lab_trial":None},
                                   {"front_camera_trial":self.camera},{"ac_power":False},
                                   {"front_camera_trial":current["front_camera_trial"] if revision==11 else
                                    camera_state|dict(infrared_pattern="locked")}):
                        report.return_value=current|dict(native_revision=f"binding-{revision}",
                                                         front_camera_trial=camera_state)|change
                        ok=revision==expected and (not change or change=={"native_gate":"matching"})
                        with self.subTest(option=option,revision=revision,change=change),redirect_stdout(StringIO()) as output:
                            self.assertEqual(main(["check-lab-boot",option]),0 if ok else 77)
                            self.assertNotIn("configfile",output.getvalue())
            review.assert_not_called()

    def test_require_join_is_running_only_and_never_uses_the_usb_as_proof(self):
        current=self.data|dict(native_revision="binding-8",front_camera_trial=self.camera|dict(infrared_light="idle"))
        with patch.object(lab.os,"getuid",return_value=501), patch.object(lab,"review") as review, \
                patch.object(lab,"route_present",return_value=True), patch.object(lab,"station_snapshot"), \
                patch.object(lab,"report") as report:
            for change in ({},{"native_gate":"matching"},{"lab_trial":None},{"native_revision":"binding-7"},
                           {"front_camera_trial":self.camera},{"ac_power":False},{"native_revision":"binding-9"}):
                report.return_value=current|change
                with self.subTest(change=change),redirect_stdout(StringIO()) as output:
                    self.assertEqual(main(["check-lab-boot","--require-join"]),
                                     0 if not change or change=={"native_gate":"matching"} else 77)
                    self.assertNotIn("configfile",output.getvalue())
            review.assert_not_called()

    def test_read_only_guide(self):
        def advice(code, show=False):
            with redirect_stdout(StringIO()) as output:
                self.assertEqual(main(["check-lab-boot"]), code)
            self.assertEqual("configfile /lab.cfg" in output.getvalue(), show)
        with patch.object(lab.os, "getuid", return_value=501), patch.object(lab, "review") as review, \
                patch.object(lab, "route_present", return_value=True) as route, \
                patch.object(lab, "station_snapshot") as snapshot, \
                patch.object(lab, "report", return_value=self.data) as report:
            advice(0)
            snapshot.assert_called_once_with(self.data)
            route.return_value = False
            advice(77)
            report.return_value = self.data | dict(lab_trial="invalid")
            advice(77)
            report.return_value = self.data | dict(lab_trial=None)
            advice(77)
            review.assert_not_called()
            report.return_value["marvell_build"] = "native-attach-blocked"
            route.return_value = True
            advice(0, True)
            review.assert_called_once_with("check")
