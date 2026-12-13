from contextlib import redirect_stdout
from copy import deepcopy
from io import StringIO
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_postboot as boot
from orchard_setup import main
import stage_lab as lab
import trial_devices as trial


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
                         marvell_build="native-binding-trial", marvell_controller_attached=False,
                         marvell_interface_published=False, front_camera_trial=self.camera, native_gate="waiting")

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

    def test_manual_steps_only(self):
        data = self.data
        self.assertEqual(trial.request(data, "infrared", []), [trial.IR, "--probe"])
        self.assertEqual(trial.request(data, "attach", []), [trial.ATTACH, "--attach"])
        checked = data | dict(front_camera_trial=self.camera | dict(infrared_id="OV7251 ID 0x7750 in standby"))
        self.assertEqual(trial.request(checked, "attach", []), [trial.ATTACH, "--attach"])
        with self.assertRaises(ValueError):
            trial.request(checked, "infrared", [])
        card = dict(IOObjectClass="MarvellW8897Controller", CFBundleIdentifier="brainworks.driver.MarvellW8897",
                    IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True, MarvellAutoStart=False,
                    MarvellBringupStage="unsupported", MarvellBringupReason="no-grounded-reset-semantic",
                    MarvellBAR0MapStatus="indexed-resource", MarvellBAR2MapStatus="indexed-resource")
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

    def test_busy_request_never_runs(self):
        with patch.object(trial.os, "getuid", return_value=501), patch.object(sys, "argv", ["trial", "attach"]), \
                patch.object(trial, "observe_or_request") as run, Path(trial.__file__).open("rb") as lock:
            trial.fcntl.flock(lock, trial.fcntl.LOCK_EX | trial.fcntl.LOCK_NB)
            with self.assertRaisesRegex(ValueError, "Another trial"):
                trial.main()
            run.assert_not_called()

    def test_read_only_guide(self):
        def advice(code, show=False):
            with redirect_stdout(StringIO()) as output:
                self.assertEqual(main(["check-lab-boot"]), code)
            self.assertEqual("configfile /lab.cfg" in output.getvalue(), show)
        with patch.object(lab.os, "getuid", return_value=501), patch.object(lab, "review") as review, \
                patch.object(lab, "route_present", return_value=True) as route, \
                patch.object(lab, "report", return_value=self.data) as report:
            advice(0)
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
