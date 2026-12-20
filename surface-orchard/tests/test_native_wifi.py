from copy import deepcopy
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
import plistlib
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import native_wifi_abi as gen
import orchard_postboot as boot
import stage_devices as stage
import stage_station as station
import trial_devices as trial
from verify_native_imports import check_personalities, check_symbols


class NativeTests(unittest.TestCase):
    def test_station_boot_advice_is_read_only(self):
        from orchard_setup import main
        data = dict(macos_build="24G720", boot_session="a", marvell_build="native-attach-blocked",
                    ac_power=True, intel_accelerator_attached=True)
        media = (Path("/example/usb"), Path("/example/internal"))
        def check(code, command=False):
            with redirect_stdout(StringIO()) as output:
                self.assertEqual(main(["check-station-boot"]), code)
            self.assertEqual("configfile /station.cfg" in output.getvalue(), command)
        with patch.object(station.os, "getuid", return_value=501), \
                patch.object(station, "report", return_value=data), \
                patch("front_frame_on_mount.volumes", return_value=None) as mounts, \
                patch.object(station, "stage") as verify, \
                patch.object(station, "station_snapshot") as snapshot, \
                patch.object(station, "route_present", return_value=True) as route, \
                patch.object(station, "digest", side_effect=station.PINS.__getitem__) as digest, \
                patch.object(station.os, "access", return_value=True), \
                patch.object(Path, "is_symlink", return_value=False), \
                patch.object(Path, "is_file", return_value=True):
            check(77)
            verify.assert_not_called()
            mounts.return_value = media
            check(77)
            verify.assert_called_once_with((station.STATION.profile/station.WIFI_INFO).parents[1],
                                           *media, check=True)
            route.return_value = False
            check(77)
            route.return_value = True
            data["ac_power"] = False
            check(77)
            data["ac_power"] = True
            mounts.side_effect = [media, None]
            check(77)
            mounts.side_effect = None
            digest.side_effect = lambda p: "other" if p == trial.IMAGE else station.PINS[p]
            with self.assertRaisesRegex(ValueError, "firmware"):
                check(77)
            mounts.reset_mock()
            data.update(marvell_build="native-binding-trial", native_gate="waiting")
            check(0)
            snapshot.assert_called_once_with(data)
            data["native_gate"] = "incompatible"
            check(77)
            mounts.assert_not_called()

    def test_shared_camera_bus_before_infrared_request(self):
        def controller(nubs):
            children = nubs
            for layer in ("VoodooI2CControllerDriver", "VoodooI2CControllerNub", "VoodooI2CPCIController"):
                children = [dict(IOObjectClass=layer, IORegistryEntryChildren=children)]
            return {"IOObjectClass":"IOPCIDevice", "IORegistryEntryName":"I2C3",
                    "acpi-path":"IOACPIPlane:/_SB/PCI0@0/I2C3@150003",
                    "vendor-id":bytes.fromhex("86800000"), "device-id":bytes.fromhex("639d0000"),
                    "IORegistryEntryChildren":children}
        line = dict(IOObjectClass="VoodooI2CDeviceNub", _STA=15)
        io = line | dict(compatible=b"INT3472\0")
        sensor = line | dict(addrWidth=7, sclHz=400000)
        rear = sensor | dict(IORegistryEntryName="CAMR", compatible=b"INT347A\0", i2cAddress=0x10)
        ir = sensor | dict(IORegistryEntryName="CAM3", compatible=b"INT347E\0", i2cAddress=0x60)
        good = controller([rear, io, ir, io])
        self.assertTrue(trial.camera_bus(3, [good]))
        self.assertFalse(trial.camera_bus(2, [good]))
        for bad in (None, [], [None], [good, good], [good | {"device-id":bytes.fromhex("629d0000")}],
                    [good | {"acpi-path":"different"}], [controller([rear, io, ir])],
                    [controller([rear, ir, io, ir])], [controller([ir, io, ir, io])],
                    [controller([rear, io, ir, io | dict(i2cAddress=0x60)])]):
            self.assertFalse(trial.camera_bus(3, bad))
        for change in (dict(addrWidth=10), dict(_STA=15.0), dict(sclHz=100000),
                       dict(i2cAddress=0x10), dict(compatible=b"INT347A\0"), dict(IORegistryEntryName="CAMF")):
            self.assertFalse(trial.camera_bus(3, [controller([rear, io, ir | change, io])]))

    def test_one_request_per_attended_step(self):
        camera=dict(front_scene=boot.SCENE_ATTACHED,scene_build=boot.DUAL_VIDEO,
                    driver_status="stream stopped",rear_capture="idle")
        data=dict(macos_build="24G720",ac_power=True,legacy_camera_kext_loaded=False,
                  front_camera_trial=camera,marvell_build="native-binding-trial",
                  marvell_interface_published=False,native_gate="waiting")
        ir=data|dict(marvell_build="native-attach-blocked",front_camera_trial=camera|dict(infrared_id="idle"))
        self.assertEqual(trial.request(ir,"infrared",[]),[trial.IR,"--probe"])
        with self.assertRaises(ValueError): trial.request(data,"infrared",[])
        self.assertEqual(trial.request(data,"attach",[]),[trial.ATTACH,"--attach"])
        for changes in (dict(macos_build="future"),dict(ac_power=False),dict(marvell_interface_published=True),
                        dict(native_gate="matching"),dict(marvell_build="normal-count-only"),
                        dict(marvell_build="native-threaded-trial"),dict(marvell_build="native-threaded-superseded"),
                        dict(marvell_build="native-binding-superseded"),
                        dict(front_camera_trial=ir["front_camera_trial"]),
                        dict(front_camera_trial=camera|dict(rear_capture="streaming"))):
            with self.assertRaises(ValueError): trial.request(data|changes,"attach",[])
        card=dict(IOObjectClass="MarvellW8897Controller",CFBundleIdentifier="brainworks.driver.MarvellW8897",
                  IOPCIPrimaryMatch="0x2b3811ab",OrchardNativeController=True,MarvellAutoStart=False,
                  MarvellBringupStage="unsupported",MarvellBringupReason="no-grounded-reset-semantic",
                  MarvellBAR0MapStatus="indexed-resource",MarvellBAR2MapStatus="indexed-resource")
        matching=data|dict(native_gate="matching")
        for retired in ("native-station-trial","native-attach-blocked"):
            with self.assertRaisesRegex(ValueError,"Retired"):
                trial.request(data|dict(marvell_build=retired),"attach",[])
            with self.assertRaisesRegex(ValueError,"Retired"):
                trial.request(matching|dict(marvell_build=retired),"start",[card])
        self.assertEqual(trial.request(matching,"start",[card]),[trial.TOOL,"--start-core",trial.IMAGE])
        daily = data | dict(marvell_build="scan-list-trial",native_gate=None,marvell_controller_attached=True,
                            front_camera_trial=camera|dict(front_field="full"))
        scan = {k:v for k,v in card.items() if k!="OrchardNativeController"}
        self.assertEqual(trial.request(daily,"start-daily",[scan]),[trial.TOOL,"--start-core",trial.IMAGE])
        for state,action,node in ((matching,"start-daily",card),(daily,"start",scan),(daily,"attach",scan),
                                  (daily,"start-daily",card),(daily,"start-daily",scan|dict(MarvellFirmwareBands=1)),
                                  (daily|dict(marvell_build="normal-count-only"),"start-daily",scan),
                                  (daily|dict(front_camera_trial=camera),"start-daily",scan)):
            with self.assertRaises(ValueError): trial.request(state,action,[node])
        child = {"IOObjectClass":"IOEthernetInterface","IOInterfaceType":6,"BSD Name":"en6"}
        ready = scan | dict(MarvellFirmwareBands=3,IORegistryEntryChildren=[child])
        self.assertTrue(trial.completed("start-daily",[ready]))
        self.assertFalse(trial.completed("start",[ready]))
        self.assertFalse(trial.completed("start-daily",[scan]))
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

    @staticmethod
    def station_source():
        bundle = "brainworks.driver.MarvellW8897"
        card = dict(IOPCIPrimaryMatch="0x2b3811ab", IOProviderClass="IOPCIDevice",
                    IOClass="MarvellW8897Controller", CFBundleIdentifier=bundle, MarvellAutoStart=False)
        return dict(CFBundleIdentifier=bundle, IOKitPersonalities={"MarvellW8897-PCIe": card},
                    OSBundleLibraries={})

    def test_mapper_needs_a_separate_manual_station(self):
        source=self.station_source
        selection = "IOPCIUseDeviceMapper"
        for mapped in (False, True):
            info = gen.native_plist(source(), mapped=mapped)
            check_personalities(info, mapped=mapped)
            with self.assertRaises(ValueError):
                check_personalities(info, mapped=not mapped)
            with self.assertRaises(ValueError):
                gen.native_plist(info, mapped=mapped)
            for key in ("MarvellW8897-PCIe", "OrchardNativeGate"):
                for wrong in (False, 1, None):
                    other = gen.native_plist(source(), mapped=mapped)
                    other["IOKitPersonalities"][key][selection] = wrong
                    with self.assertRaises(ValueError):
                        check_personalities(other, mapped=mapped)
                tag = info["IOKitPersonalities"][key]["IOPropertyMatch"]
                self.assertEqual("orchard,station-mapped" in tag, mapped)
                modified = gen.native_plist(source(), mapped=mapped)
                modified["IOKitPersonalities"][key]["IOPropertyMatch"]["orchard,normal-station"] = b"\x0c"
                with self.assertRaises(ValueError):
                    check_personalities(modified, mapped=mapped)
            with self.assertRaises(ValueError):
                check_personalities(info, mapped=mapped, clock=True)
        with self.assertRaises(ValueError):
            gen.native_plist(source(), clock=True)
        trial = gen.native_plist(source(), mapped=True, clock=True)
        check_personalities(trial, mapped=True, clock=True)
        for mode in ({}, {"mapped":True}, {"clock":True}):
            with self.assertRaises(ValueError):
                check_personalities(trial, **mode)
        for driver in ("MarvellW8897-PCIe","OrchardNativeGate"):
            changed = gen.native_plist(source(), mapped=True, clock=True)
            tag = changed["IOKitPersonalities"][driver]["IOPropertyMatch"]
            self.assertEqual(tag.pop("orchard,station-clock"), b"\1")
            with self.assertRaises(ValueError):
                check_personalities(changed, mapped=True, clock=True)
        legacy = source()
        legacy["IOKitPersonalities"]["MarvellW8897-PCIe"][selection] = False
        with self.assertRaises(ValueError):
            gen.native_plist(legacy)

    def test_peer_needs_both_private_markers_and_all_existing_guards(self):
        mode=dict(mapped=True,clock=True,fusion=True)
        trial=gen.native_plist(self.station_source(),**mode)
        mode.update(roles=True,peer=True)
        for item in trial["IOKitPersonalities"].values():
            item["IOPropertyMatch"]["orchard,station-roles"]=b"\1"
            self.assertRaises(ValueError,check_personalities,trial,**mode)
            item["IOPropertyMatch"]["orchard,peer-home"]=b"\1"
        check_personalities(trial,**mode)
        for key in mode:
            self.assertRaises(ValueError,check_personalities,trial,**(mode|{key:False}))
        for item in trial["IOKitPersonalities"].values():
            for bad in (True,1,b"\0",None,b"\1\0"):
                item["IOPropertyMatch"]["orchard,peer-home"]=bad
                self.assertRaises(ValueError,check_personalities,trial,**mode)
            item["IOPropertyMatch"]["orchard,peer-home"]=b"\1"

    def test_role_survey_needs_matching_manual_gate_and_station(self):
        mode=dict(mapped=True,clock=True,fusion=True)
        trial=gen.native_plist(self.station_source(),**mode)
        check_personalities(trial,**mode)
        self.assertRaises(ValueError,check_personalities,trial,**mode,roles=True)
        for item in trial["IOKitPersonalities"].values():
            item["IOPropertyMatch"]["orchard,station-roles"]=b"\1"
        check_personalities(trial,**mode,roles=True)
        self.assertRaises(ValueError,check_personalities,trial,**mode)
        for key in mode:
            self.assertRaises(ValueError,check_personalities,trial,**(mode|{key:False}),roles=True)
        for item in trial["IOKitPersonalities"].values():
            markers=item["IOPropertyMatch"]
            for wrong in (True,1,b"\0",None,b"\1\0"):
                markers["orchard,station-roles"]=wrong
                self.assertRaises(ValueError,check_personalities,trial,**mode,roles=True)
            del markers["orchard,station-roles"]
            self.assertRaises(ValueError,check_personalities,trial,**mode,roles=True)
            markers["orchard,station-roles"]=b"\1"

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
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="threaded-1"
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="binding-2"
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="binding-3"
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="binding-4"
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="binding-5"
        self.assertEqual(boot.gate_state([gate]),"unverified")
        gate["OrchardNativeRevision"]="binding-6"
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
        station_target=plistlib.loads(stage.settings(cfg,include_ir=False))
        self.assertEqual(station_target["Kernel"]["Add"][-1],original["Kernel"]["Add"][-1])
        self.assertEqual(station_target["DeviceProperties"],target["DeviceProperties"])
        encoded=plistlib.dumps(original)
        pins=stage.BASE_PINS|{"config.plist":sha256(encoded).hexdigest()}
        items={str(i):"original" for i in range(381)}|pins
        with patch.object(station,"VIDEO_TREE",station.fingerprint(items)), patch.object(station,"BASE_PINS",pins):
            result, manifest=station.expected(items,encoded)
            self.assertEqual(plistlib.loads(result),station_target)
            self.assertEqual({k for k in manifest if manifest[k]!=items[k]},
                             {stage.WIFI_BIN,stage.WIFI_INFO,"config.plist"})
            for change in ({"0":"unknown"},stage.REPLACE,{"extra":"entry"}):
                with self.assertRaises(ValueError): station.expected(items|change,encoded)
            with self.assertRaises(ValueError): station.expected(items,encoded+b"\n")
        with self.assertRaises(ValueError): stage.settings(target)
        cfg["ACPI"]["Add"][0]["Enabled"]=False
        with self.assertRaises(ValueError): stage.settings(cfg)
        files={str(i):"original" for i in range(381)}|stage.BASE_PINS
        updated=stage.expected(files,b"new config")
        self.assertEqual({k for k,v in updated.items() if files[k]!=v},set(stage.BASE_PINS))
        for k in stage.BASE_PINS:
            with self.assertRaises(ValueError): stage.expected(files|{k:"different"},b"x")
