from copy import deepcopy
import plistlib
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import native_wifi_abi as gen
import orchard_postboot as boot
import stage_devices as stage
import trial_devices as trial
from verify_native_imports import check_symbols


class NativeTests(unittest.TestCase):
    def test_one_request_per_attended_step(self):
        camera=dict(front_scene=boot.SCENE_ATTACHED,scene_build=boot.DUAL_VIDEO,infrared_id="idle",
                    driver_status="stream stopped",rear_capture="idle")
        data=dict(macos_build="24G720",ac_power=True,legacy_camera_kext_loaded=False,
                  front_camera_trial=camera,marvell_build="native-station-trial",
                  marvell_interface_published=False,native_gate="waiting")
        self.assertEqual(trial.request(data,"infrared",[]),[trial.IR,"--probe"])
        self.assertEqual(trial.request(data,"attach",[]),[trial.ATTACH,"--attach"])
        for changes in (dict(macos_build="future"),dict(ac_power=False),dict(marvell_interface_published=True),
                        dict(native_gate="matching"),dict(marvell_build="normal-count-only"),
                        dict(front_camera_trial=camera|dict(rear_capture="streaming"))):
            with self.assertRaises(ValueError): trial.request(data|changes,"attach",[])
        card=dict(IOObjectClass="MarvellW8897Controller",CFBundleIdentifier="brainworks.driver.MarvellW8897",
                  IOPCIPrimaryMatch="0x2b3811ab",OrchardNativeController=True,MarvellAutoStart=False,
                  MarvellBringupStage="unsupported",MarvellBringupReason="no-grounded-reset-semantic",
                  MarvellBAR0MapStatus="indexed-resource",MarvellBAR2MapStatus="indexed-resource")
        matching=data|dict(native_gate="matching")
        self.assertEqual(trial.request(matching,"start",[card]),[trial.TOOL,"--start-core",trial.IMAGE])
        for nodes in ([],[card,card],[card|dict(MarvellFirmwareBands=1)],[card|dict(MarvellAutoStart=True)],
                      [card|dict(OrchardNativeController=1)],[card|dict(MarvellBringupStage="failed")]):
            with self.assertRaises(ValueError): trial.request(matching,"start",nodes)

    def test_reject_incomplete_abi_or_bad_signature(self):
        names=sorted(gen.HANDLERS)+[f"getENTRY{i}" for i in range(190-len(gen.HANDLERS))]
        methods=[dict(kind="CXXMethodDecl",name=name,virtual=True,pure=True,
                      type={"qualType":"IOReturn (void *)"}) for name in names]
        ast=dict(kind="CXXRecordDecl",name="IO80211InfraProtocol",completeDefinition=True,inner=methods)
        output=gen.declarations(ast)
        self.assertEqual(len(output.splitlines()),190)
        self.assertEqual(output.count("kIOReturnUnsupported"),190-len(gen.HANDLERS))
        for bad in (ast|dict(inner=methods[:-1]),ast|dict(inner=[*methods,methods[0]]),
                    ast|dict(completeDefinition=False),ast|dict(inner=[methods[0]|dict(type={"qualType":"void ()"}),*methods[1:]])):
            with self.assertRaises(ValueError): gen.declarations(bad)

    def test_gate_is_separate_from_controller(self):
        card=dict(IOPCIPrimaryMatch="0x2b3811ab",IOProviderClass="IOPCIDevice",
                  CFBundleIdentifier="brainworks.driver.MarvellW8897",MarvellAutoStart=False)
        def build(**changes):
            return gen.native_plist(dict(IOKitPersonalities={"MarvellW8897-PCIe":card|changes},
                                         OSBundleLibraries={}))["IOKitPersonalities"]
        drivers=build()
        self.assertNotIn("orchard,native-wifi-ready",drivers["OrchardNativeGate"]["IOPropertyMatch"])
        self.assertEqual(drivers["MarvellW8897-PCIe"]["IOPropertyMatch"]["orchard,native-wifi-ready"],b"\1")
        with self.assertRaises(ValueError): build(MarvellAutoStart=True)
        with self.assertRaises(ValueError): build(IOPCIPrimaryMatch="0xffffffff")
        gate=dict(IOObjectClass="OrchardNativeGate",CFBundleIdentifier=card["CFBundleIdentifier"],
                  OrchardNativeState="waiting")
        self.assertEqual(boot.gate_state([gate]),"waiting")
        for bad in ([],[gate,gate],[{}],[gate|dict(OrchardClassMismatch="IO80211Controller")]):
            self.assertNotEqual(boot.gate_state(bad),"waiting")

    def test_missing_private_or_duplicate_symbols_block_qualification(self):
        libs=["com.apple.iokit.IO80211Family","com.apple.iokit.IOSkywalkFamily","com.apple.driver.corecapture"]
        def row(n,lib):
            return f"  _sym{n} in /System/Library/KernelCollections/BootKernelExtensions.kc: {lib} (1200.13.1)"
        text="\n".join(row(i,lib) for i,lib in enumerate(libs))
        required={"_sym0","_sym1","_sym2"}
        self.assertEqual(check_symbols(required,text,libs),3)
        for req,report in ((required|{"_missing"},text),(required,text+"\n"+row(2,libs[2])),
                           (required,text.replace(libs[0],"com.apple.kpi.private")),
                           (required,text.replace("1200.13.1","1200.14.2"))):
            with self.assertRaises(ValueError): check_symbols(req,report,libs)

    def test_only_fixed_files_and_unchanged_display(self):
        entry=dict(Enabled=True,Arch="x86_64",MinKernel="24.6.0",MaxKernel="24.6.0")
        cfg={"Misc":{"Boot":dict(ShowPicker=True,Timeout=5,LauncherOption="Disabled"),
                    "Security":dict(AllowSetDefault=False)},
             "UEFI":{"Quirks":dict(RequestBootVarRouting=True)},"DeviceProperties":{"Add":{}},
             "ACPI":{"Add":[dict(Path="SSDT-RMDGPU.aml",Enabled=True)]},
             "Kernel":{"Add":[entry|dict(BundlePath=name) for name in
                              ("MarvellW8897Kext.kext","OrchardFrontVideo.kext")]}}
        original=deepcopy(cfg)
        target=plistlib.loads(stage.settings(cfg))
        self.assertEqual(cfg,original)
        for key in ("Misc","UEFI","ACPI"): self.assertEqual(target[key],cfg[key])
        self.assertEqual(target["DeviceProperties"]["Add"],{stage.WLAN:{"orchard,native-wifi-trial":b"\1"}})
        with self.assertRaises(ValueError): stage.settings(target)
        cfg["ACPI"]["Add"][0]["Enabled"]=False
        with self.assertRaises(ValueError): stage.settings(cfg)
        files={str(i):"original" for i in range(381)}|stage.BASE_PINS
        updated=stage.expected(files,b"new config")
        self.assertEqual({k for k,v in updated.items() if files[k]!=v},set(stage.BASE_PINS))
        for k in stage.BASE_PINS:
            with self.assertRaises(ValueError): stage.expected(files|{k:"different"},b"x")
