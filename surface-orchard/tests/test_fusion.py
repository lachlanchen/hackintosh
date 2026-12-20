import contextlib
import io
from pathlib import Path
import plistlib
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_state as f
import orchard_postboot as post
import trial_fusion as request
import stage_fusion as stage
from native_wifi_abi import native_plist
from verify_native_imports import check_personalities


def pci(number,addr,ids,keys,service):
    root = dict(IOObjectClass="IOPCIDevice", IORegistryEntryID=number, pcidebug=addr,
                IORegistryEntryChildren=[service])
    root["iommu-selection"] = bytes(4)
    root.update(f.marks(keys))
    root.update({k:v.to_bytes(4,"little") for k,v in zip(f.IDS,ids)})
    return root


class CombinedTrial(unittest.TestCase):
    def test_old_audit_selector_consumed_before_attach(self):
        retained = {"iommu-parent": "AppleVTDDeviceMapper is not serializable"}
        request.check_audit_selection([{"iommu-selection": bytes(4)}])
        for nodes in ([], [retained], [retained, retained], [{"iommu-selection": bytes(3)}],
                      [{"iommu-selection": b"\x01\0\0\0"}]):
            with self.assertRaisesRegex(ValueError, "Do not attach"):
                request.check_audit_selection(nodes)

    def setUp(self):
        self.gpu = dict(IOObjectClass=post.MANUAL,CFBundleIdentifier=f.GPU,IORegistryEntryID=103,
                        OrchardAperturePolicy="inventory-v1",OrchardApertureState=f.WAIT,
                        OrchardTrainingMemoryState="awaiting-identity",OrchardCapacityState="awaiting-memory")
        self.camera = dict(IOObjectClass="OrchardFrontVideo",CFBundleIdentifier=f.CAMERA,IORegistryEntryID=105,
                           IOPCIUseDeviceMapper=True,FrontSceneABI=1,RearSceneABI=1,InfraredPreviewABI=1,
                           RearContinuousRate=24,FrontContinuousRate=24,FrontSceneWarmup=3,FrontBurstCount=4,
                           FrontNativeField=True,FrontPackedField=True,FrontField="full",
                           FrontCaptureStatus="idle",RearCaptureStatus="idle",InfraredLightStatus="idle",
                           InfraredIDStatus="idle",InfraredPatternStatus="locked",InfraredPreviewStatus="locked",
                           OrchardCameraMapState=f.WAIT)
        self.radio = dict(IOObjectClass="OrchardNativeGate",CFBundleIdentifier=f.WIFI,IORegistryEntryID=107,
                          IOPCIUseDeviceMapper=True,OrchardNativeRevision="binding-18",OrchardNativeState="waiting",
                          OrchardRadioMapState=f.WAIT)
        self.g = pci(102,"2:0:0",(0x10de,0x1c20,0x1414,0x24,0xa1,0x030200),f.GPU_KEYS,self.gpu)
        self.c = pci(104,"0:20:3",(0x8086,0x9d32,0x8086,0x7270,1,0x048000),f.CAMERA_KEYS,self.camera)
        self.w = pci(106,"1:0:0",(0x11ab,0x2b38,7,0x045e,0,0x020000),f.RADIO_KEYS,self.radio)
        self.port = {"IOObjectClass":"IOPCIDevice","IORegistryEntryName":"RP05","IORegistryEntryID":101,
                     "vendor-id":b"\x86\x80\0\0","pcidebug":"0:28:4","IORegistryEntryChildren":[self.g]}
        self.loaded = (f"{f.GPU} (0.1.0) {post.INVENTORY_UUID}\n{f.CAMERA} (0.1.0) {f.CAMERA_UUID}\n"
                       f"{f.WIFI} (1.0.0) {f.WIFI_UUID}\n")
        self.cards = []
        self.bdf = b"0000:02:00.0"

    def snapshot(self):
        return f.trial(self.loaded,[self.port],self.bdf,[self.c],[self.w])

    def next(self):
        return f.next_steps(self.snapshot(),self.cards)

    def inventory(self, state="init-needed-and-released"):
        initial=("identify","station-only") if "orchard,gp106-audit-trial" in self.g else ("identify",)
        self.assertEqual(self.next(),initial)
        self.gpu.update(OrchardApertureState="GP106-identified",OrchardBAR0Check="physical-confirmed",
                        OrchardPCICommand=0,OrchardPCIDState=0,OrchardBoot0=0x136000a1,
                        OrchardDecodeEnableIssued=True,OrchardDecodeRestored=True,
                        OrchardTrainingMemoryState=f.WAIT)
        self.assertEqual(self.next(),("map-and-release",))
        self.gpu.update(OrchardTrainingMemoryState="training-memory-prepared-and-released",
                        OrchardTrainingMemoryStatus=0,OrchardCapacityState=f.WAIT)
        if "orchard,gp106-lease-trial" in self.g:
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardMapperCheck"]="private"
        if "orchard,gp106-pmu-trial" in self.g:
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardHostMapping"]="twelve-direct-and-released"
        self.assertEqual(self.next(),("inspect-engines",))
        self.gpu["OrchardCapacityState"] = state

    def board(self):
        self.c.update(f.marks(f.STATION_KEYS))
        self.g.update(f.marks(f.BOARD_KEYS))
        self.gpu.update(OrchardAperturePolicy="board-v1",OrchardBoardState="awaiting-inventory")
        for prior,revision in ((f.CAMERA_UUID,f.BOARD_CAMERA_UUID),(f.WIFI_UUID,f.BOARD_WIFI_UUID),
                               (post.INVENTORY_UUID,f.BOARD_GPU_UUID)):
            self.loaded=self.loaded.replace(prior,revision)

    def test_board_requires_three_specific_companions(self):
        self.board()
        self.assertEqual(self.next(),("identify",))
        self.assertIsNone(post.compute_owner([self.port],self.bdf,self.loaded))
        self.assertNotIn(f.BOARD_WIFI_UUID,post.STATION_REVISIONS)
        self.assertNotIn(f.BOARD_GPU_UUID,post.COMPUTE_REVISIONS)
        for rev,old in ((f.BOARD_CAMERA_UUID,f.STATION_VIDEO_UUID),(f.BOARD_WIFI_UUID,f.WIFI_UUID),
                        (f.BOARD_GPU_UUID,post.INVENTORY_UUID)):
            with patch.object(self,"loaded",self.loaded.replace(rev,old)):
                self.assertRaises(ValueError,self.next)
        for key in f.marks(f.GPU_KEYS+f.BOARD_KEYS):
            with patch.dict(self.g,{key:b"\0"}):
                self.assertRaises(ValueError,self.next)
        for key in f.marks(f.STATION_KEYS):
            with patch.dict(self.c):
                del self.c[key]
                self.assertRaises(ValueError,self.next)
        for key,val in (("OrchardAperturePolicy","inventory-v1"),("OrchardBoardState",f.WAIT),
                        ("OrchardBoardState","not-applicable"),*((key,0) for key in f.BOARD_FIELDS)):
            with patch.dict(self.gpu,{key:val}):
                self.assertRaises(ValueError,self.next)

    def test_board_only_after_clear_initialization_bit(self):
        import check_gpu as gpu
        self.board()
        self.inventory()
        status=post.aperture_state([self.port],self.bdf)
        self.assertNotEqual(gpu.memory_state([self.port],self.bdf,status),gpu.SUCCESS)
        self.assertEqual(gpu.memory_state([self.port],self.bdf,status,board=True),gpu.SUCCESS)
        with patch.dict(self.g,{"orchard,gp106-board-trial":b"\0"}):
            self.assertNotEqual(gpu.memory_state([self.port],self.bdf,status,board=True),gpu.SUCCESS)
        self.assertRaises(ValueError,self.next)
        self.gpu["OrchardBoardState"]=f.WAIT
        pending=self.snapshot()
        before=dict(gpu="inspect-engines",board="awaiting-inventory")
        self.assertEqual(self.next(),("inspect-board",))
        self.assertEqual(request.inventory_transition("inspect-engines",0,before,pending),"inspect-board")
        self.assertRaises(ValueError,request.inventory_transition,"inspect-engines",77,before,pending)
        with patch.dict(self.camera,OrchardCameraMapState=f.MAPPED):
            self.assertRaises(ValueError,self.next)
        for state in ("checking","blocked","read-not-confirmed","allocation-failed","not-applicable"):
            with patch.dict(self.gpu,OrchardBoardState=state):
                self.assertRaises(ValueError,self.next)
        for state in f.BOARD_UNAVAILABLE:
            with patch.dict(self.gpu,OrchardBoardState=state):
                self.assertEqual(self.next(),("map-camera",))
                self.assertEqual(request.inventory_transition("inspect-board",77,pending,self.snapshot()),"map-camera")
                self.assertRaises(ValueError,request.inventory_transition,"inspect-board",0,pending,self.snapshot())
                for key in f.BOARD_FIELDS:
                    with patch.dict(self.gpu,{key:0}):
                        self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardBoardState="layout-checked-and-released",OrchardBoardVersion=0xff001122,
                        OrchardBoardImages=8,OrchardBoardPreOS=False)
        row=self.snapshot()
        self.assertEqual(row["layout"],(0xff001122,8,False))
        self.assertEqual(self.next(),("map-camera",))
        self.assertEqual(request.inventory_transition("inspect-board",0,pending,row),"map-camera")
        self.assertRaises(ValueError,request.inventory_transition,"inspect-board",77,pending,row)
        for key,values in zip(f.BOARD_FIELDS,((None,0,True,-1,0xffffffff,1.0),(None,0,True,9,1.0),(None,1,0,"0"))):
            for value in values:
                with patch.dict(self.gpu,{key:value}):
                    self.assertRaises(ValueError,self.next)

    def test_posted_board_skips_reader(self):
        self.board()
        self.inventory("unknown-table-and-released")
        before=dict(gpu="inspect-engines",board="awaiting-inventory")
        for state in ("unknown-table-and-released","size-confirmed-and-released"):
            rc=77 if state.startswith("unknown") else 0
            self.gpu["OrchardCapacityState"]=state
            if not rc:
                self.gpu.update(OrchardCopyMask=2,OrchardUnsharedMask=2,
                                OrchardVRAMMiB=6144,OrchardAddressableMiB=5760)
            for invalid in (f.WAIT,"awaiting-inventory",*f.BOARD_UNAVAILABLE):
                with patch.dict(self.gpu,OrchardBoardState=invalid):
                    self.assertRaises(ValueError,self.next)
            self.gpu["OrchardBoardState"]="not-applicable"
            self.assertEqual(self.next(),("map-camera",))
            self.assertEqual(request.inventory_transition("inspect-engines",rc,before,self.snapshot()),"map-camera")
            self.assertRaises(ValueError,request.inventory_transition,"inspect-engines",77-rc,before,self.snapshot())

    def test_all_devices_require_exact_pair_and_live_radio_for_color(self):
        self.c.update(f.marks(f.STATION_KEYS))
        self.assertRaises(ValueError,self.next)
        self.loaded=self.loaded.replace(f.CAMERA_UUID,f.STATION_VIDEO_UUID)
        for key in f.marks(f.STATION_KEYS):
            with patch.dict(self.c,{key:b"\0"}):
                self.assertRaises(ValueError,self.next)
        self.assertTrue(self.snapshot()["station_video"])
        self.manual_chain(station=True)

    def test_manual_chain(self):
        self.manual_chain(station=False)

    def test_combined_role_survey(self):
        self.board_login(True,paths=True,roles=True)
        self.manual_chain(station=True,roles=True)

    def manual_chain(self,*,station,roles=False,unused=False,owner=False,mirror=False):
        tag = self.snapshot()["generation"]
        if unused:
            self.assertEqual(self.next(),("identify","station-only"))
            self.gpu["OrchardApertureState"]="unused-and-retired"
            self.assertEqual(self.snapshot()["gpu"],"retired")
            self.assertNotIn("inventory_result",self.snapshot())
        else:
            self.inventory()
            if owner:
                self.gpu["OrchardBoardState"]="unrecognized-and-released"
                self.assertRaises(ValueError,self.next)
                with patch.dict(self.gpu,OrchardLayoutRefusal="arbitrary"):
                    self.assertRaises(ValueError,self.next)
                self.gpu["OrchardLayoutRefusal"]="interface"
                self.assertIn("interface",request.board_note(self.snapshot()))
                if mirror:
                    with patch.dict(self.gpu,OrchardLayoutRefusal="duplicate-image"):
                        self.assertRaises(ValueError,self.next)
                    with patch.dict(self.gpu,OrchardLayoutRefusal="extension-unverified"):
                        self.assertRaises(ValueError,self.next)
                        with patch.dict(self.gpu,OrchardExtensionKind=0x91):
                            if self.radio.get("OrchardStationRoles") in ("readback-v2","readback-v3","readback-v4","local-v1","peer-home-v1"):
                                self.assertIn("NPDS, vendor NVIDIA, device zero",request.board_note(self.snapshot()))
                            else:
                                self.assertRaises(ValueError,self.next)
                        for invalid in (-1,None,True,0x95,0x93,0x10,0x100):
                            with patch.dict(self.gpu,OrchardExtensionKind=invalid):
                                self.assertRaises(ValueError,self.next)
                    with patch.dict(self.gpu,OrchardExtensionKind=0x9c,OrchardLayoutRefusal="extension-version-match"):
                        if self.radio.get("OrchardStationRoles") in ("readback-v3","readback-v4","local-v1","peer-home-v1"):
                            self.assertIn("extension-version-match",request.board_note(self.snapshot()))
                            with patch.dict(self.gpu,OrchardExtensionReview=0x1a94):
                                # Only complete paired builds may report the bank comparison.
                                if self.radio.get("OrchardStationRoles") in ("readback-v4","local-v1","peer-home-v1"):
                                    row=self.snapshot()
                                    self.assertEqual(row["extension_review"],0x1a94)
                                    self.assertEqual(row["board"],"unrecognized-and-released")
                                else:
                                    self.assertRaises(ValueError,self.next)
                            if self.gpu.get("OrchardLayoutPolicy")=="one-v9":
                                with patch.dict(self.gpu,OrchardExtensionReview=0x1b90):
                                    self.assertRaises(ValueError,self.next)
                                self.gpu.update(OrchardBoardFootprint=0x10000002,OrchardBankProduct=0x1c60,
                                                OrchardInfoDevice=0x11c20,OrchardBoardFingerprint=bytes(range(32)))
                                for invalid in (None, True, bytes(32), bytes(range(31)), "f"*32):
                                    with patch.dict(self.gpu,OrchardExtensionReview=0x1b90,OrchardPmuGeometry=0x50040004,
                                                    OrchardBoardFingerprint=invalid):
                                        self.assertRaises(ValueError,self.next)
                                with patch.dict(self.gpu,OrchardExtensionReview=0x1b90,
                                                OrchardBoardFootprint=0x11000002,OrchardPmuGeometry=0x50040004):
                                    note=request.board_note(self.snapshot())
                                    self.assertIn("rounded overlap rejected",note)
                                    self.assertIn("no comparison",note)
                            with patch.dict(self.gpu,OrchardExtensionReview=0x1b90,OrchardTrailerInit=0x30002,
                                            OrchardTrailerCombined=0,OrchardTrailerPower=0x40040004):
                                if self.radio.get("OrchardStationRoles") in ("local-v1","peer-home-v1"):
                                    row=self.snapshot()
                                    self.assertEqual(row["trailer_status"],"fits")
                                    self.assertNotIn("layout",row)
                                    self.assertNotIn("pmu_result",row)
                                    for key in f.TRAILER_FIELDS:
                                        with patch.dict(self.gpu,{key:True}):
                                            self.assertRaises(ValueError,self.next)
                                else:
                                    self.assertRaises(ValueError,self.next)
                            with patch.dict(self.gpu,OrchardExtensionReview=0xa94):
                                self.assertRaises(ValueError,self.next)
                            with patch.dict(self.gpu,OrchardExtensionKind=0x91):
                                self.assertRaises(ValueError,self.next)
                        else:
                            self.assertRaises(ValueError,self.next)
                    if self.snapshot().get("span"):
                        with patch.dict(self.gpu,OrchardLayoutRefusal="pci-identity"):
                            self.assertRaises(ValueError,self.next)
                        for refusal in ("efi-list","efi-device","primary-class","extension-device","aux-class"):
                            with patch.dict(self.gpu,OrchardLayoutRefusal=refusal):
                                self.assertIn(refusal,request.board_note(self.snapshot()))
                    for refusal in ("conflicting-primary","conflicting-extension"):
                        with patch.dict(self.gpu,OrchardLayoutRefusal=refusal):
                            self.assertIn(refusal,request.board_note(self.snapshot()))
            elif roles:
                self.gpu["OrchardBoardState"]="no-header-and-released"
            self.assertEqual(self.snapshot()["inventory_result"],("init-needed-and-released",0,0,0))
        self.assertEqual(self.next(),("map-camera",))
        self.camera["OrchardCameraMapState"]=f.MAPPED
        self.assertEqual(self.next(),("ir-pulse","seal-camera"))
        self.camera["InfraredLightStatus"]=f.WHITE
        self.assertEqual(self.next(),("ir-standby",))
        self.camera.update(InfraredIDStatus=f.STANDBY,InfraredPatternStatus="awaiting local request")
        self.assertEqual(self.next(),("ir-pattern",))
        self.camera.update(InfraredPatternStatus=f.BARS,InfraredPreviewStatus="tested")
        self.assertEqual(self.next(),("ir-still","seal-camera"))
        self.camera["InfraredPreviewStatus"]="armed"
        self.assertRaises(ValueError,self.next)
        self.camera["InfraredPreviewStatus"]=f.EXPOSED
        self.assertEqual(self.next(),("seal-camera",))
        self.camera["OrchardCameraMapState"]="sealed"
        self.assertEqual(self.next(),("map-radio",))
        self.radio["OrchardRadioMapState"]=f.RELEASED
        self.assertEqual(self.next(),("attach",))
        self.w["orchard,native-wifi-ready"]=b"\1"
        self.radio["OrchardNativeState"]="matching"
        self.assertRaises(ValueError,self.next)
        card = dict(IOObjectClass="MarvellW8897Controller",CFBundleIdentifier=f.WIFI,IORegistryEntryID=108,
                    IOPCIPrimaryMatch="0x2b3811ab",OrchardNativeController=True,MarvellAutoStart=False,
                    IOPCIUseDeviceMapper=True,OrchardStationMapper="device-v1",MarvellBringupStage="unsupported",
                    MarvellBringupReason="no-grounded-reset-semantic",MarvellBAR0MapStatus="indexed-resource",
                    MarvellBAR2MapStatus="indexed-resource")
        self.cards.append(card)
        self.w["IORegistryEntryChildren"].append(card)
        if owner:
            self.assertRaises(ValueError,self.next)
            self.w["IOPCIUseDeviceMapper"]=True
            self.assertRaises(ValueError,self.next)
            self.w["iommu-parent"]="AppleVTDDeviceMapper is not serializable"
            if mirror:
                for invalid in (0x11, None, bytes([17]), bytes([1,0,0,0]), bytes([17,1,0,0])):
                    with patch.dict(self.w,{"iommu-selection":invalid}):
                        self.assertRaises(ValueError,self.next)
                self.w["iommu-selection"]=bytes([17,0,0,0])
            with patch.dict(self.w,IOPCIUseDeviceMapper=1):
                self.assertRaises(ValueError,self.next)
        self.assertEqual(self.next(),("start",))
        with patch.dict(card,{f.ROLE_RESULT:1}):
            self.assertRaises(ValueError,self.next)
        if self.snapshot().get("span"):
            args=(self.loaded,[self.port],self.bdf,[self.c],[self.w])
            self.assertRaises(ValueError,f.rejected_station,*args)
            with patch.dict(card,{f.ROLE_RESULT:3}):
                self.assertRaises(ValueError,self.next)
                report=f.rejected_station(*args)
                self.assertEqual(report["controller"],108)
                self.assertNotIn("gpu",report)
                self.assertNotIn("role_result",report)
                for bad in ({"OrchardNativePort":True},{"OrchardStationMapper":"other"},
                            {f.ROLE_RESULT:True},{f.ROLE_RESULT:1}):
                    with patch.dict(card,bad):
                        self.assertRaises(ValueError,f.rejected_station,*args)
        with patch.dict(self.camera,OrchardCameraMapState="rgb-ready"):
            self.assertRaises(ValueError,self.next)
        for bad in (109,True,None):
            self.assertRaises(ValueError,f.next_steps,self.snapshot(),[dict(card,IORegistryEntryID=bad)])
        with patch.dict(card,IORegistryEntryID=self.radio["IORegistryEntryID"]):
            self.assertRaises(ValueError,self.next)
        card.update(OrchardNativePort=True,MarvellFirmwareBands=7,IORegistryEntryChildren=[
            {"IOObjectClass":"OrchardPort","IOInterfaceType":6,"BSD Name":"en4","OrchardStationReady":True},
            dict(IOObjectClass="OrchardInfra",IOInterfaceName="en4")])
        clock=("measure-clock","clock-status")
        if roles:
            self.assertRaises(ValueError,self.next)
            for invalid in (True,None,0,3,1.0,b"\1"):
                with patch.dict(card,{f.ROLE_RESULT:invalid}):
                    self.assertRaises(ValueError,self.next)
                self.assertRaises(ValueError,f.role_note,invalid)
            outcomes=((1,"distinct"),(2,"shared"))
            if self.radio.get("OrchardStationRoles") in ("local-v1","peer-home-v1"):
                card[f.ROLE_RESULT]=1
                self.assertRaises(ValueError,self.next)
                if self.radio["OrchardStationRoles"]=="peer-home-v1":
                    with patch.dict(card,OrchardInitialRoles=2):
                        self.assertRaises(ValueError,self.next)
                        for invalid in (True,None,-1,3,1.0):
                            with patch.dict(card,OrchardPeerFirmwareBit15=invalid):
                                self.assertRaises(ValueError,self.next)
                    card["OrchardPeerFirmwareBit15"]=1
                for initial in (True,0,3,1.0,None):
                    with patch.dict(card,OrchardInitialRoles=initial):
                        self.assertRaises(ValueError,self.next)
                for initial in (1,2):
                    card["OrchardInitialRoles"]=initial
                    self.assertEqual(self.snapshot()["initial_roles"],initial)
                    with patch.dict(card,{f.ROLE_RESULT:2}):
                        self.assertRaises(ValueError,self.next)
                outcomes=outcomes[:1]
            for result,label in outcomes:
                card[f.ROLE_RESULT]=result
                row=self.snapshot()
                self.assertEqual(self.next(),clock+("resume-color",))
                from fusion_power import eligible, target
                self.assertEqual(eligible(row,self.next()),row.get("audit",False))
                if row.get("audit"):
                    port,infra=card["IORegistryEntryChildren"]
                    with patch.dict(port,IORegistryEntryID=109),patch.dict(infra,IORegistryEntryID=110):
                        self.assertEqual(target(row,self.cards),("en4",(108,109,110)))
                self.assertIn(label,f.role_note(row["role_result"]))
                self.assertIn("No AWDL",f.role_note(row["role_result"]))
                data=dict(fusion_trial="manual",fusion_next="measure-clock",fusion_station=108,
                          marvell_interface_published=True,fusion_roles=True,fusion_role_result=result)
                if row.get("dock"):
                    self.assertFalse(f.station_matches(data,[card]))
                    data.update(fusion_dock=True,fusion_initial_roles=row["initial_roles"])
                    for old in (True,0,3-row["initial_roles"],None):
                        self.assertFalse(f.station_matches(data,[card|{"OrchardInitialRoles":old}]))
                self.assertTrue(f.station_matches(data,[card]))
                for bad in (None,True,3-result):
                    other=card|{f.ROLE_RESULT:bad}
                    self.assertFalse(f.station_matches(data,[other]))
                    self.assertRaises(ValueError,f.next_steps,row,[other])
        else:
            with patch.dict(card,{f.ROLE_RESULT:1}):
                self.assertRaises(ValueError,self.next)
        self.assertEqual(self.next(),clock+("resume-color",) if station else clock)
        with patch.dict(self.camera,OrchardCameraMapState="rgb-ready"):
            if station:
                self.assertEqual(self.next(),clock)
                for fault in ({"OrchardStationStopped":True},{"OrchardNoticeError":1},
                              {"OrchardStationMapper":"wrong"},{"OrchardNativeController":False}):
                    with patch.dict(card,fault):
                        self.assertRaises(ValueError,self.next)
                with patch.dict(self.camera,InfraredPreviewDeadlineUS=100):
                    self.assertRaises(ValueError,self.next)
            else:
                self.assertRaises(ValueError,self.next)
        self.assertEqual(tag,self.snapshot()["generation"])
        card["OrchardStationStopped"]=True
        self.assertRaises(ValueError,self.next)

    def test_missing_or_changed_evidence(self):
        self.assertIsNone(post.compute_owner([self.port],self.bdf,self.loaded))
        for key in (f.CAMERA_UUID,f.WIFI_UUID,post.INVENTORY_UUID):
            with patch.object(self,"loaded",self.loaded.replace(key,"00000000-0000-0000-0000-000000000000")):
                self.assertRaises(ValueError,self.next)
        for extra in (self.loaded,"art.lazying.driver.OrchardCamera (0.1.0)"):
            with patch.object(self,"loaded",self.loaded+extra):
                self.assertRaises(ValueError,self.next)
        for obj,key,val in (
                (self.gpu,"OrchardTrainingMemoryStatus",0),(self.gpu,"OrchardAperturePolicy","physical-v2"),
                (self.c,"orchard,lab-trial",b"\1"), (self.camera,"FrontSceneABI",True),
                (self.camera,"RearCaptureStatus","streaming"), (self.camera,"IOPCIUseDeviceMapper",1),
                (self.camera,"InfraredLightStatus",f.WHITE), (self.w,"orchard,station-start",b"\x0c"),
                (self.w,"iommu-parent",1), (self.radio,"OrchardClassMismatch",None),
                (self.radio,"OrchardRadioMapState",f.RELEASED), (self.port,"IORegistryEntryID",102),
                (self.radio,"OrchardNativeRevision","binding-17")):
            with self.subTest(key=key),patch.dict(obj,{key:val}):
                self.assertRaises(ValueError,self.next)
        for obj in (self.gpu,self.g,self.port,self.c,self.w,self.camera,self.radio):
            tag = self.snapshot()["generation"]
            with patch.dict(obj,IORegistryEntryID=234):
                self.assertNotEqual(tag,self.snapshot()["generation"])
        with patch.dict(self.camera,OrchardCameraMapState=f.MAPPED):
            self.assertRaises(ValueError,self.next)
        self.inventory("unknown-table-and-released")
        self.assertEqual(self.next(),("map-camera",))
        for k,v in (("OrchardDecodeRestored",False),("OrchardVRAMMiB",6144),
                    ("OrchardCapacityState","checking"),("OrchardTrainingMemoryStatus",False)):
            with patch.dict(self.gpu,{k:v}):
                self.assertRaises(ValueError,self.next)

    def test_stop_veto_is_per_boot_and_never_runs_a_helper(self):
        login={"boot_session":"00000000-0000-0000-0000-00000000000a"}
        with (tempfile.TemporaryDirectory() as temp, patch.object(request,"ROOT",Path(temp).resolve()),
              patch.object(request,"login_snapshot",return_value=login), patch.object(request,"baseline"),
              patch.object(request,"run") as read, patch.object(request.subprocess,"run") as invoke,
              patch.object(request.os,"getuid",return_value=501), patch.object(request.sys.stdin,"isatty",return_value=True),
              contextlib.redirect_stdout(io.StringIO())):
            (Path(temp)/"private").mkdir()
            self.assertFalse(request.stopped(login))
            self.assertRaises(ValueError,request.check,"identify",stop=True)
            self.assertEqual(request.check(stop=True),0)
            self.assertEqual(request.check(stop=True),0)
            login["boot_session"]=login["boot_session"].upper()
            self.assertEqual(request.check(),77)
            import check_gpu
            with patch.object(request,"observe") as observe:
                self.assertEqual(check_gpu.fusion_report(login,check_gpu.SUCCESS),77)
                observe.assert_not_called()
            for action in request.ACTIONS:
                self.assertEqual(request.check(action),77)
            read.assert_not_called()
            invoke.assert_not_called()
            login["boot_session"]="00000000-0000-0000-0000-00000000000b"
            self.assertFalse(request.stopped(login))

    def test_interrupted_gpu_turn_vetoes_every_other_action_on_that_boot(self):
        login={"boot_session":str(request.UUID(int=3))}
        with (tempfile.TemporaryDirectory() as tmp, patch.object(request,"ROOT",Path(tmp).resolve()),
              patch.object(request,"login_snapshot",return_value=login), patch.object(request,"baseline"),
              patch.object(request,"observe") as observe, patch.object(request.subprocess,"run") as invoke,
              contextlib.redirect_stdout(io.StringIO())):
            (Path(tmp)/"private").mkdir(mode=0o700)
            with self.assertRaises(KeyboardInterrupt):
                with request.gpu_pending(login):
                    self.assertTrue(request.stopped(login))
                    with self.assertRaises(FileExistsError), request.gpu_pending(login):
                        self.fail("Two helpers admitted")
                    raise KeyboardInterrupt
            for action in request.ACTIONS:
                self.assertEqual(request.check(action),77)
            observe.assert_not_called()
            invoke.assert_not_called()
            self.assertFalse(request.stopped({"boot_session":str(request.UUID(int=4))}))

    def test_authorization_is_checked_before_an_inflight_marker(self):
        login={"boot_session":str(request.UUID(int=9))}
        before=({"gpu":"identify"},("identify","station-only"))
        with (tempfile.TemporaryDirectory() as tmp, patch.object(request,"ROOT",Path(tmp).resolve()),
              patch.object(request.sys.stdin,"isatty",return_value=True) as terminal,
              patch.object(request,"login_snapshot",return_value=login) as snapshot,
              patch.object(request,"observe",return_value=before) as observe,
              patch.object(request.subprocess,"run") as invoke):
            (Path(tmp)/"private").mkdir(mode=0o700)
            invoke.return_value.returncode=1
            with self.assertRaisesRegex(ValueError,"Missing authorization"):
                request.authorized_before_submit(login,before)
            invoke.assert_called_once_with(["/usr/bin/sudo","-n","-v"],
                                          stdin=request.subprocess.DEVNULL,timeout=5)
            observe.assert_not_called()
            invoke.return_value.returncode=0
            request.authorized_before_submit(login,before)
            observe.return_value=None
            self.assertRaises(ValueError,request.authorized_before_submit,login,before)
            observe.return_value=before
            snapshot.return_value=None
            self.assertRaises(ValueError,request.authorized_before_submit,login,before)
            snapshot.return_value=login
            terminal.side_effect=[True,False]
            self.assertRaises(ValueError,request.authorized_before_submit,login,before)
            terminal.side_effect=None
            invoke.side_effect=request.subprocess.TimeoutExpired("sudo",5)
            self.assertRaises(request.subprocess.TimeoutExpired,request.authorized_before_submit,login,before)
            self.assertFalse(request.stopped(login))
            self.assertTrue(request.stopped(login,record=True))
            invoke.reset_mock()
            self.assertRaises(ValueError,request.authorized_before_submit,login,before)
            invoke.assert_not_called()

    def test_verified_gpu_turn_cannot_clear_another_owners_veto(self):
        for fault in ("success","stop","login","replaced","timeout","ambiguous","helper"):
            login={"boot_session":str(request.UUID(int=5))}
            with (self.subTest(fault=fault), tempfile.TemporaryDirectory() as tmp,
                  patch.object(request,"ROOT",Path(tmp).resolve()),
                  patch.object(request,"login_snapshot",return_value=login) as snapshot,
                  patch.object(request,"observe") as observe, patch.object(request.subprocess,"run") as invoke,
                  contextlib.redirect_stdout(io.StringIO())):
                (Path(tmp)/"private").mkdir(mode=0o700)
                stop,pending=request.markers(login)
                def run(args,timeout):
                    self.assertTrue(request.stopped(login))
                    if fault=="stop":
                        request.stopped(login,record=True)
                    elif fault=="login":
                        snapshot.return_value=None
                    elif fault=="replaced":
                        pending.rename(pending.with_suffix(".old"))
                        pending.mkdir()
                    elif fault=="timeout":
                        raise request.subprocess.TimeoutExpired(args,timeout)
                    return SimpleNamespace(returncode=1 if fault=="helper" else 0)
                invoke.side_effect=run
                after=("map-and-release",)
                observe.return_value=({},after+("station-only",) if fault=="ambiguous" else after)
                expected=contextlib.nullcontext() if fault=="success" else self.assertRaises(
                    request.subprocess.TimeoutExpired if fault=="timeout" else ValueError)
                with expected, request.gpu_pending(login):
                    self.assertEqual(request._submit("identify",["never-run"],login,{},True),0)
                self.assertEqual(invoke.call_count,1)
                self.assertEqual(stop.is_dir(),fault=="stop")
                self.assertEqual(pending.is_dir(),fault!="success")
                self.assertEqual(request.stopped(login),fault!="success")

    def test_unavailable_board_must_still_have_released_before_handoff(self):
        before=dict(gpu="inspect-board",board=f.WAIT,inventory="init-needed-and-released",
                    pmu=True,audit=True)
        login={"boot_session":str(request.UUID(int=6))}
        with (tempfile.TemporaryDirectory() as tmp, patch.object(request,"ROOT",Path(tmp).resolve()),
              patch.object(request,"login_snapshot",return_value=login),
              patch.object(request,"observe") as observe,patch.object(request.subprocess,"run") as invoke,
              contextlib.redirect_stdout(io.StringIO())):
            (Path(tmp)/"private").mkdir(mode=0o700)
            invoke.return_value.returncode=77
            for status in f.BOARD_UNAVAILABLE:
                observe.return_value=(before|dict(board=status,gpu="released"),("map-camera",))
                with request.gpu_pending(login):
                    self.assertEqual(request._submit("inspect-board",["never-run"],login,before,True),77)
                self.assertFalse(request.stopped(login))
            observe.return_value=(before|dict(board="read-not-confirmed",gpu="released"),("map-camera",))
            with self.assertRaisesRegex(ValueError,"Unconfirmed board"), request.gpu_pending(login):
                request._submit("inspect-board",["never-run"],login,before,True)
            self.assertTrue(request.stopped(login))

    def test_no_permission_by_default(self):
        with patch.object(request,"login_snapshot",return_value=None),patch.object(request.subprocess,"run") as run:
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(request.check(),77)
                self.assertEqual(request.check("identify"),77)
            run.assert_not_called()
        self.assertRaises(ValueError,request.arguments,"start-all")
        self.assertRaises(ValueError,request.arguments,"inspect-board")
        import stage_board_all as board
        for action in request.ACTIONS:
            if action in ("station-only","power-on","seal-expired"):
                self.assertRaises(ValueError,request.arguments,action)
                self.assertRaises(ValueError,request.arguments,action,board=True)
                continue
            if action!="inspect-board":
                self.assertTrue(request.arguments(action)[0].is_absolute())
            args=request.arguments(action,board=True)
            if action in request.GPU+request.HANDOFF:
                tool="request-qualification" if action in request.GPU else "request-board"
                self.assertEqual(args,[board.HELPERS/tool,"--"+action])
            else:
                self.assertEqual(args,request.arguments(action))

    def test_auxiliary_must_be_unreferenced_and_unattached(self):
        line=f"  180  0 0x100 0x3000 0x3000 {f.LEGACY} (0.1.0) {f.LEGACY_UUID} <18 7 6 3>"
        def checked(extra, absent=True):
            return f.trial(self.loaded+extra,[self.port],self.bdf,[self.c],[self.w],legacy_absent=absent)
        self.assertTrue(checked(line)["passive_legacy"])
        self.assertFalse(checked("")["passive_legacy"])
        for value in (False, None, 1):
            self.assertRaises(ValueError,checked,line,value)
        for bad in (line.replace("180  0","180  1"),line.replace(f.LEGACY_UUID,post.INVENTORY_UUID),
                    line.replace("0.1.0","0.2.0"),line+"\n"+line):
            self.assertRaises(ValueError,checked,bad)
        for occupied in ("OrchardCamera","OrchardCameraUserClient"):
            self.assertFalse(f.no_legacy_service(lambda _,key,d: [{}] if key==occupied else []))
        self.c["IORegistryEntryChildren"].append({"IOObjectClass":"OrchardCamera"})
        self.assertRaises(ValueError,checked,line)

    def test_gpio_fault_is_explanatory_only(self):
        self.c.update(f.marks(f.STATION_KEYS))
        self.camera["FrontCaptureStatus"]="GPIO not idle"
        self.assertIsNone(f.camera_gpio_fault([self.c]))
        self.camera["OrchardCameraMapState"]="rgb-ready"
        for side,reason in (("front","GPIO not idle"),("rear","rear GPIO not idle"),
                            ("front","GPIO page mismatch"),("rear","rear indicator not idle")):
            self.camera.update(FrontCaptureStatus="idle",RearCaptureStatus="idle")
            key=side.capitalize()+"CaptureStatus"
            self.camera[key]=reason
            fault=f.camera_gpio_fault([self.c])
            self.assertEqual(fault,side)
            self.assertRaises(ValueError,f.check_camera,self.camera)
            data=dict(fusion_trial="unconfirmed",fusion_gpio_fault=fault,marvell_interface_published=True)
            self.assertIn(side.capitalize(),f.camera_status(data))
            self.assertIn("port published",f.wifi_status(data))
            self.assertNotIn("published",f.wifi_status(dict(data,marvell_interface_published=False)))
            self.assertNotIn("published",f.wifi_status(dict(data,fusion_trial="stopped")))
            self.assertIsNone(f.camera_gpio_fault([self.c,self.c]))
            self.camera[key]="other"
            self.assertIsNone(f.camera_gpio_fault([self.c]))

    def test_wifi_status_is_not_an_automatic_station(self):
        self.assertNotIn(f.WIFI_UUID,post.STATION_REVISIONS)
        self.assertNotIn("binding-18",post.STATION_REVISIONS.values())
        for phase,word in [("identify","GTX"),("inspect-engines","GTX"),("map-camera","camera"),
                           ("ir-standby","camera"),("seal-camera","camera"),("attach","not started"),
                           ("start","not started"),("measure-clock","published")]:
            data=dict(fusion_trial="manual",fusion_next=phase)
            self.assertIn(word,f.wifi_status(data))
            self.assertIn("unconfirmed",f.wifi_status(data | {"fusion_trial":"unconfirmed"}))

    def test_combined_profiles_never_guess_on_bad_observations(self):
        data=dict(macos_build="24G720",fusion_trial="waiting",fusion_next="identify")
        for flag,filename in [({}, "fusion.cfg"), ({"station_video":True}, "all.cfg")]:
            for status in (f.wifi_status,f.camera_status):
                self.assertTrue(status(data | flag).startswith(filename+": "))
        for bad in ({"station_video":1},{"station_video":"false"},{"fusion_trial":None},
                    {"fusion_next":"measure-clock"},{"fusion_next":[]},{"fusion_trial":"stopped"}):
            for status in (f.wifi_status,f.camera_status):
                report=status(data | bad)
                self.assertNotIn(".cfg",report)
                self.assertNotIn("published",report)
        data.update(fusion_trial="manual",station_video=True,fusion_next="measure-clock")
        self.assertIn("handoff not confirmed",f.camera_status(data))
        self.assertIn("Color stream access",f.camera_status(data | {"color_ready":True}))
        self.assertIn("unknown phase",f.wifi_status(data | {"fusion_next":"ir-unknown"}))

    def test_camera_skipped_and_no_airdrop_claim(self):
        self.inventory("size-confirmed-and-released")
        self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardCopyMask=3,OrchardUnsharedMask=2,OrchardVRAMMiB=6144,OrchardAddressableMiB=5760)
        self.camera["OrchardCameraMapState"]="sealed"
        self.assertEqual(self.next(),("map-radio",))
        self.assertNotIn("airdrop",request.ACTIONS)

    def test_no_fallback_to_older_radio(self):
        info = {"CFBundleIdentifier":f.WIFI,"OSBundleLibraries":{},"IOKitPersonalities":{"MarvellW8897-PCIe":{
            "IOPCIPrimaryMatch":"0x2b3811ab","MarvellAutoStart":False,"IOProviderClass":"IOPCIDevice",
            "CFBundleIdentifier":f.WIFI,"IOClass":"MarvellW8897Controller"}}}
        native_plist(info,mapped=True,clock=True,fusion=True)
        check_personalities(info,mapped=True,clock=True,fusion=True)
        self.assertRaises(ValueError,check_personalities,info,mapped=True,clock=True)
        for owner in info["IOKitPersonalities"].values():
            for bad in (1,False,None):
                with patch.dict(owner,IOPCIUseDeviceMapper=bad):
                    self.assertRaises(ValueError,check_personalities,info,mapped=True,clock=True,fusion=True)

    def test_login_report_and_observer_veto(self):
        busy = set()
        def registry(kind,key,*args):
            if key in busy:
                return [{}]
            return {"RP05":[self.port],"orchard,front-scene-trial":[self.c],"orchard,fusion":[self.w],
                    "IntelAccelerator":[{}],"IOMapper":[{}]}.get(key,[])

        def read(path,*args):
            return {"kmutil":self.loaded.encode(),"pmset":b"AC Power","sw_vers":b"24G720",
                    "sysctl":b""}[Path(path).name]

        with (patch.object(post,"registry",side_effect=registry),
              patch.object(post,"run",side_effect=read), patch.object(post.subprocess,"run") as runner):
            runner.return_value.returncode=1
            login=post.report(only_trial=True)
            request.baseline(login)
            for bad in ({"legacy_camera_kext_loaded":True},{"fusion_passive_legacy":True},
                        {"fusion_trial":"unconfirmed"},{"fusion_generation":None}):
                self.assertRaises(ValueError,request.baseline,login | bad)
            self.assertEqual(login["fusion_generation"],self.snapshot()["generation"])
            self.assertIsNone(login["compute_trial"])
            aux=f" 180  0 0x100 0x3000 0x3000 {f.LEGACY} (0.1.0) {f.LEGACY_UUID} <18 7 6 3>"
            with patch.object(self,"loaded",self.loaded+aux):
                passive=post.report(only_trial=True)
                request.baseline(passive)
                self.assertTrue(passive["fusion_passive_legacy"])
                for kind in ("OrchardCamera","OrchardCameraUserClient","OrchardFrontVideoClient"):
                    busy.add(kind)
                    self.assertRaises(ValueError,request.baseline,post.report(only_trial=True))
                    busy.remove(kind)
            with patch.dict(self.radio,OrchardNativeState="matching"):
                self.assertRaises(ValueError,request.baseline,post.report(only_trial=True))
        with (patch.object(request,"registry",side_effect=registry),patch.object(request,"run",side_effect=read),
              patch.object(request,"camera_clients_present",return_value=False),
              patch.object(request,"route_present",return_value=True)):
            self.assertEqual(request.observe(login)[1],("identify",))
            self.assertRaises(ValueError,request.observe,login | {"fusion_board":True})
            self.assertRaises(ValueError,request.observe,passive)
            with patch.object(self,"loaded",self.loaded+aux):
                self.assertRaises(ValueError,request.observe,login)
                self.assertEqual(request.observe(passive)[1],("identify",))
                busy.add("OrchardCamera")
                self.assertRaises(ValueError,request.observe,passive)
                busy.clear()
            with patch.dict(self.radio,IORegistryEntryID=999):
                self.assertRaises(ValueError,request.observe,login)
            with patch.dict(self.camera,IORegistryEntryID=998):
                self.assertRaises(ValueError,request.observe,login)

    def test_board_login_cannot_cross_profile(self):
        self.board_login(False)

    def test_receipt_profile_cannot_assume_the_original_controller_or_keyboard(self):
        self.board_login(True)

    def test_path_reader_matches_login_and_requires_a_complete_release_report(self):
        self.board_login(True,paths=True)
        with patch.dict(self.gpu,OrchardEnginePaths=0xa12fa000):
            self.assertRaises(ValueError,self.next)
        self.inventory("unknown-table-and-released")
        self.gpu.update(OrchardBoardState="not-applicable")
        self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardEnginePaths=0xa12fa000)
        self.assertEqual(self.next(),("map-camera",))
        self.assertEqual(self.snapshot()["engine_paths"],(0,0,0,10,47,0))
        self.gpu.update(OrchardCapacityState="size-confirmed-and-released",
                        OrchardCopyMask=4,OrchardUnsharedMask=4,OrchardVRAMMiB=6144,
                        OrchardAddressableMiB=5760)
        self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardEnginePaths=0xa1ffa444)
        self.assertEqual(self.snapshot()["engine_paths"],(4,4,4,10,63,3))
        self.assertEqual(self.next(),("map-camera",))

    def test_power_window_required_through_camera_handoff(self):
        self.board_login(True,paths=True,roles=True,drain=True)
        self.inventory("unknown-table-and-released")
        self.gpu.update(OrchardBoardState="not-applicable",OrchardEnginePaths=0xa12fa000)
        self.assertEqual(self.next(),("map-camera",))
        for field in ("OrchardAperturePolicy","OrchardPowerWindow","OrchardPathPolicy"):
            with patch.dict(self.gpu):
                del self.gpu[field]
                self.assertRaises(ValueError,self.next)
        with patch.dict(self.gpu,OrchardPowerWindow=True):
            self.assertRaises(ValueError,self.next)
        with patch.dict(self.gpu,OrchardPathPolicy="domains-v1"):
            self.assertRaises(ValueError,self.next)
        with patch.dict(self.w),patch.dict(self.radio),patch.object(
                self,"loaded",self.loaded.replace(f.ROLE_UUID,f.RECEIPT_UUID)):
            del self.w["orchard,station-roles"]
            del self.radio["OrchardStationRoles"]
            self.assertRaises(ValueError,self.next)

    def test_retained_mapper_report_and_service_set(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True)
        for key in ("private","registered","not-requested",None):
            with patch.dict(self.gpu,OrchardMapperCheck=key):
                self.assertRaises(ValueError,self.next)
        self.inventory("unknown-table-and-released")
        self.gpu.update(OrchardBoardState="not-applicable",OrchardEnginePaths=0xa12fa000)
        for value in ("private","registered"):
            with patch.dict(self.gpu,OrchardMapperCheck=value):
                self.assertEqual(self.next(),("map-camera",))
                self.assertEqual(self.snapshot()["mapper_check"],value)
        for bad in (1,True,None,"absent","wrong-class","shared","not-pinned","inactive","unresolved"):
            with patch.dict(self.gpu,OrchardMapperCheck=bad):
                self.assertRaises(ValueError,self.next)
        for field in ("OrchardMapperCheck","OrchardDomainPolicy","OrchardPowerWindow"):
            with patch.dict(self.gpu):
                del self.gpu[field]
                self.assertRaises(ValueError,self.next)

    def test_pmu_profile_and_release(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True)
        for field in ("OrchardHostMapping","OrchardInitBlocks","OrchardCombinedBlocks","OrchardPmuResult"):
            with patch.dict(self.gpu, {field:None}):
                self.assertRaises(ValueError,self.next)
        self.inventory()
        self.gpu["OrchardBoardState"]=f.WAIT
        pending=self.snapshot()
        self.assertEqual(pending["gpu"],"inspect-board")
        self.assertIs(pending["pmu"],True)
        self.assertNotIn("pmu_result",pending)
        for bad in (1,"private","released","twelve-direct",False):
            with patch.dict(self.gpu,OrchardHostMapping=bad):
                self.assertRaises(ValueError,self.next)
        for state in f.BOARD_UNAVAILABLE:
            with patch.dict(self.gpu,OrchardBoardState=state):
                self.assertEqual(request.inventory_transition("inspect-board",77,pending,self.snapshot()),"map-camera")
                with patch.dict(self.gpu,OrchardPmuResult=0x10000000):
                    self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardBoardState="layout-checked-and-released",OrchardBoardVersion=42,
                        OrchardBoardImages=2,OrchardBoardPreOS=True,OrchardInitBlocks=0x30002,
                        OrchardCombinedBlocks=0x40003,OrchardPmuResult=0x40040003)
        for code,label,rc in ((0x10000000,"reset",77),(0x20000000,"occupied",77),
                             (0x30030002,"insufficient",77),(0x40040003,"fits",0)):
            with patch.dict(self.gpu,OrchardPmuResult=code):
                now=self.snapshot()
                self.assertEqual(now["pmu_result"],label)
                self.assertEqual(request.inventory_transition("inspect-board",rc,pending,now),"map-camera")
                self.assertRaises(ValueError,request.inventory_transition,"inspect-board",77-rc,pending,now)
                self.assertRaises(ValueError,request.inventory_transition,"inspect-board",rc,pending,now | {"pmu":False})
        for key in ("OrchardInitBlocks","OrchardCombinedBlocks","OrchardPmuResult"):
            with patch.dict(self.gpu):
                del self.gpu[key]
                self.assertRaises(ValueError,self.next)
            for value in (-1,True,None,0,1<<32,1.,b""):
                with patch.dict(self.gpu,{key:value}):
                    self.assertRaises(ValueError,self.next)
        for word in (0x10000001,0x20010000,0x30040003,0x40030003,0x40040002,0x50040003):
            with patch.dict(self.gpu,OrchardPmuResult=word):
                self.assertRaises(ValueError,self.next)
        for bit in (*range(9,16),*range(25,28)):
            with patch.dict(self.gpu,OrchardPmuResult=0x40040003 | 1<<bit):
                self.assertRaises(ValueError,self.next)
        for bad in (0x20002,0x40001,0x1010003,0x40101):
            with patch.dict(self.gpu,OrchardCombinedBlocks=bad):
                self.assertRaises(ValueError,self.next)
        self.gpu.update(OrchardBoardPreOS=False,OrchardPmuResult=0x40030002)
        self.assertRaises(ValueError,self.next)
        del self.gpu["OrchardCombinedBlocks"]
        self.assertEqual(self.snapshot()["pmu_result"],"fits")

    def test_pmu_profile_on_initialized_endpoint(self):
        from check_gpu import verified_inventory, path_summary, memory_state, SUCCESS
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True)
        self.inventory("unknown-table-and-released")
        self.gpu.update(OrchardBoardState="not-applicable",OrchardEnginePaths=0xa12fa000)
        self.assertEqual(self.next(),("map-camera",))
        self.assertIsNone(verified_inventory(self.gpu,board=True))
        self.assertRaises(ValueError,path_summary,self.gpu,paths=True,drain=True)
        bdf=b"0000:02:00.0"
        args=([self.port],bdf,post.aperture_state([self.port],bdf))
        self.assertEqual(memory_state(*args,board=True,pmu=True),SUCCESS)
        self.assertNotEqual(memory_state(*args,board=True),SUCCESS)
        with patch.dict(self.gpu,OrchardHostMapping="incomplete"):
            self.assertNotEqual(memory_state(*args,board=True,pmu=True),SUCCESS)
        with patch.dict(self.gpu,OrchardPmuResult=0x20000000):
            self.assertRaises(ValueError,self.next)

    def test_station_branch_is_exclusive_and_never_claims_hardware(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,audit=True)
        with patch.dict(self.gpu,OrchardApertureState="unused-and-retired"):
            self.assertEqual(self.next(),("map-camera",))
            untouched=self.snapshot()
            self.assertEqual(untouched["gpu"],"retired")
            for name in (*f.AUDIT_FAULT,*f.PMU_FIELDS,*f.BOARD_FIELDS,"OrchardMapperCheck",
                         "OrchardHostMapping","OrchardBoot0","OrchardBAR0Check","OrchardPCIDState",
                         "OrchardDecodeRestored","OrchardTrainingMemoryStatus","OrchardPCICommand",
                         "OrchardDecodeEnableIssued","OrchardEnginePaths","OrchardVRAMMiB",
                         "OrchardAddressableMiB","OrchardCopyMask","OrchardUnsharedMask"):
                with patch.dict(self.gpu,{name:0}):
                    self.assertRaises(ValueError,self.next)
            for name in ("audit","pmu","inventory","board"):
                self.assertRaises(ValueError,f.next_steps,untouched|{name:None},[])
            self.assertRaises(ValueError,f.next_steps,untouched|{"inventory_result":None},[])
        self.manual_chain(station=True,roles=True,unused=True)

    def test_unused_ir_approval_only_closes_after_the_same_raw_deadline(self):
        policy=dict(receipt=True,paths=True,drain=True,lease=True,pmu=True,audit=True)
        self.board_login(roles=True,**policy)
        self.gpu.update(OrchardApertureState="unused-and-retired")
        self.camera.update(OrchardCameraMapState=f.MAPPED, InfraredLightStatus=f.WHITE,
                           InfraredIDStatus=f.STANDBY, InfraredPatternStatus=f.BARS,
                           InfraredPreviewStatus="armed", InfraredPreviewDeadlineUS=40000000)
        with (patch.object(f.time,"CLOCK_UPTIME_RAW",123,create=True),
              patch.object(f.time,"clock_gettime_ns") as clock):
            clock.return_value=39999999999
            self.assertRaises(ValueError,self.next)
            clock.assert_called_once_with(123)
            for instant in (40000000000,40000001000):
                clock.return_value=instant
                self.assertEqual(self.next(),("seal-expired",))
            clock.side_effect=OSError
            self.assertRaises(ValueError,self.next)
        with patch.object(f,"uptime_us",return_value=40000000):
            row=self.snapshot()
            with patch.dict(self.camera,InfraredPreviewDeadlineUS=39999999):
                self.assertNotEqual(row,self.snapshot())
            for value in (0,-1,None,True,False,"40000000",4e7,40000001,1<<64):
                with patch.dict(self.camera,InfraredPreviewDeadlineUS=value):
                    self.assertRaises(ValueError,self.next)
            for key in ("InfraredPreviewDeadlineUS","InfraredLightStatus","InfraredIDStatus",
                        "InfraredPatternStatus","InfraredPreviewStatus","OrchardCameraMapState",
                        "RearCaptureStatus","FrontCaptureStatus"):
                with patch.dict(self.camera,{key:"busy"}):
                    self.assertRaises(ValueError,self.next)
            with patch.dict(self.camera):
                del self.camera["InfraredPreviewDeadlineUS"]
                self.assertRaises(ValueError,self.next)
            self.assertRaises(ValueError,f.check_camera,self.camera)
            for bad in (dict(gpu="inspect-board"),dict(radio=f.RELEASED),dict(station_video=False),
                        dict(audit=False),dict(camera="sealed"),dict(ir=f.IDLE),dict(ir_deadline=None)):
                self.assertRaises(ValueError,f.next_steps,row|bad,[])
        with patch("stage_audit.checked_helpers",return_value=Path("checked")):
            args=request.arguments("seal-expired",board=True,**policy)
            self.assertEqual(args,[Path("checked/request-audit"),"--seal-camera"])
        self.camera.update(InfraredPreviewStatus="expired",OrchardCameraMapState="sealed")
        self.assertRaises(ValueError,self.next)
        del self.camera["InfraredPreviewDeadlineUS"]
        closed=self.snapshot()
        with (patch.object(request,"observe") as read,patch.object(request.subprocess,"run") as run,
              contextlib.redirect_stdout(io.StringIO())):
            run.return_value.returncode=0
            def submit():
                return request._submit("seal-expired",args,{},row,True)
            read.return_value=(closed,self.next())
            self.assertEqual(submit(),0)
            run.assert_called_once_with(args,timeout=90)
            for bad in (dict(generation="new"),dict(ir=f.IDLE),dict(camera=f.MAPPED),
                        dict(ir_deadline=40000000),dict(radio=f.RELEASED)):
                read.return_value=(closed|bad,("map-radio",))
                self.assertRaises(ValueError,submit)
            read.return_value=(closed,("map-radio","attach"))
            self.assertRaises(ValueError,submit)

    def test_audit_release_still_needs_all_checks_after_identity(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,audit=True)
        self.inventory()
        self.gpu["OrchardBoardState"]=f.WAIT
        self.assertEqual(self.next(),("inspect-board",))
        for bad in ("read-not-confirmed","checking","unused-and-retired"):
            with patch.dict(self.gpu,OrchardBoardState=bad):
                self.assertRaises(ValueError,self.next)
        self.gpu["OrchardBoardState"]="shadowed-and-released"
        self.assertEqual(self.next(),("map-camera",))
        for key in f.AUDIT_FAULT:
            with patch.dict(self.gpu,{key:"postconditions-observed"}):
                self.assertRaises(ValueError,self.next)
        with patch.dict(self.gpu,OrchardApertureState="unused-and-retired"):
            self.assertRaises(ValueError,self.next)

    def test_handoff_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,audit=True,handoff=True)

    def test_pace_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,audit=True,handoff=True,pace=True)

    def test_owner_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True)
        self.manual_chain(station=True,roles=True,owner=True)

    def test_proof_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,proof=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_step_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,proof=True,step=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_one_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,
                         proof=True,step=True,bridge=True,dock=True,one=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_one_station_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,
                         proof=True,step=True,bridge=True,dock=True,one=True,private_station=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_dock_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,
                         proof=True,step=True,bridge=True,dock=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_bridge_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True,
                         proof=True,step=True,bridge=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_proof_startup_rejection(self):
        row={"proof":True,"controller":81}
        card={"IOObjectClass":"MarvellW8897Controller","CFBundleIdentifier":"brainworks.driver.MarvellW8897",
              "IORegistryEntryID":81,"OrchardStationRoleResult":3,"OrchardStartupBoundary":0x05000242}
        self.assertIn("port or tag",request.startup_boundary(row,[card]))
        for code in (None,True,-1,0x10000,1,0x01230000,0xa000001):
            self.assertRaises(ValueError,request.startup_boundary,row,[card|{"OrchardStartupBoundary":code}])
        for other in ([],[card,card],[card|{"IORegistryEntryID":80}],[card|{"OrchardStationRoleResult":1}]):
            self.assertRaises(ValueError,request.startup_boundary,row,other)
        with (patch.object(request,"stopped",return_value=True) as stop,
              patch.object(request,"login_snapshot",return_value={}),
              patch.object(request,"check_helpers"),
              patch.object(request,"registry",return_value=[card]),
              patch.object(request.subprocess,"run") as run):
            request.failed_start({},row)
            stop.assert_called_once_with({},record=True)
            run.assert_called_once_with([*request.ADMIN,request.TOOL,"--status"],check=True,
                                        timeout=10,stdout=request.subprocess.DEVNULL)
            stop.return_value=False
            self.assertRaises(ValueError,request.failed_start,{},row)
            self.assertEqual(run.call_count,1)

    def test_span_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True,span=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_mirror_login(self):
        self.board_login(True,paths=True,roles=True,drain=True,lease=True,pmu=True,
                         audit=True,handoff=True,pace=True,owner=True,mirror=True)
        self.manual_chain(station=True,roles=True,owner=True,mirror=True)

    def test_retained_selection(self):
        parent={"iommu-parent":"AppleVTDDeviceMapper is not serializable"}
        request.check_audit_selection([parent],handoff=True)
        request.check_audit_selection([parent|{"iommu-selection":bytes(4)}],handoff=True)
        for nodes in ([], [parent,parent], [{"iommu-selection":bytes(4)}],
                      [parent|{"iommu-selection":bytes(3)}], [parent|{"IOPCIUseDeviceMapper":True}],
                      [parent|{"iommu-selection":b"\1\0\0\0"}]):
            self.assertRaises(ValueError,request.check_audit_selection,nodes,handoff=True)

    def board_login(self, receipt, *, paths=False,roles=False,drain=False,lease=False,pmu=False,audit=False,
                    handoff=False,pace=False,owner=False,mirror=False,span=False,proof=False,step=False,bridge=False,
                    dock=False,one=False,private_station=False):
        import typing_status
        from test_typing_status import surface
        self.board()
        keyboard=surface()
        if receipt:
            self.radio["OrchardStationReceipt"]="rx-v1"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.BOARD_WIFI_UUID,f.RECEIPT_UUID)
            self.assertRaises(ValueError,self.next)
            driver="com.xavier.BigSurfaceHIDDriver (1.0.0) "+f.TYPING_UUID+"\n"
            self.loaded+=driver
            self.assertNotIn(f.RECEIPT_UUID,post.STATION_REVISIONS)
            self.assertEqual(self.next(),("identify",))
            for fake in (self.loaded+driver,self.loaded.replace(f.TYPING_UUID,f.RECEIPT_UUID),
                         self.loaded.replace(f.RECEIPT_UUID,f.BOARD_WIFI_UUID)):
                with patch.object(self,"loaded",fake):
                    self.assertRaises(ValueError,self.next)
            for stamp in (1,None,"rx-v2",b"rx-v1"):
                with patch.dict(self.radio,OrchardStationReceipt=stamp):
                    self.assertRaises(ValueError,self.next)
        if paths:
            self.g.update(f.marks(f.PATH_KEYS))
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.BOARD_GPU_UUID,f.PATH_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.gpu.update(OrchardPathPolicy="domains-v1")
            self.assertEqual(self.next(),("identify",))
            with patch.dict(self.g,{"orchard,gp106-path-trial":b"\0"}):
                self.assertRaises(ValueError,self.next)
            with patch.object(self,"loaded",self.loaded.replace(f.PATH_GPU_UUID,f.BOARD_GPU_UUID)):
                self.assertRaises(ValueError,self.next)
            with patch.dict(self.radio):
                del self.radio["OrchardStationReceipt"]
                with patch.object(self,"loaded",self.loaded.replace(f.RECEIPT_UUID,f.BOARD_WIFI_UUID)):
                    self.assertRaises(ValueError,self.next)
        if roles:
            self.w.update(f.marks(f.ROLE_KEYS))
            self.assertRaises(ValueError,self.next)
            self.radio.update(OrchardStationRoles="readback-v1")
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.RECEIPT_UUID,f.ROLE_UUID)
            self.assertEqual(self.next(),("identify",))
            with patch.dict(self.w,{"orchard,station-roles":b"\0"}):
                self.assertRaises(ValueError,self.next)
            for invalid in ({f.ROLE_RESULT:1},{"OrchardStationRoles":"wrong"}):
                with patch.dict(self.radio,invalid):
                    self.assertRaises(ValueError,self.next)
            with patch.dict(self.g),patch.dict(self.gpu),patch.object(
                    self,"loaded",self.loaded.replace(f.PATH_GPU_UUID,f.BOARD_GPU_UUID)):
                del self.g["orchard,gp106-path-trial"]
                del self.gpu["OrchardPathPolicy"]
                self.assertRaises(ValueError,self.next)
        if drain:
            self.g.update(f.marks(f.DRAIN_KEYS))
            self.assertRaises(ValueError,self.next)
            self.gpu.update(OrchardPathPolicy="domains-v2",OrchardPowerWindow="drain-v1")
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.PATH_GPU_UUID,f.DRAIN_GPU_UUID)
            self.assertEqual(self.next(),("identify",))
            with patch.dict(self.g,{"orchard,gp106-drain-trial":b"\0"}):
                self.assertRaises(ValueError,self.next)
        if lease:
            self.assertNotIn(f.LEASE_WIFI_UUID,post.STATION_REVISIONS)
            with patch.dict(self.gpu,OrchardDomainPolicy="direct-retain-v1"):
                self.assertRaises(ValueError,self.next)
            self.g.update(f.marks(f.LEASE_KEYS))
            self.assertRaises(ValueError,self.next)
            for original,update in ((f.DRAIN_GPU_UUID,f.LEASE_GPU_UUID),(f.BOARD_CAMERA_UUID,f.LEASE_CAMERA_UUID),
                                    (f.ROLE_UUID,f.LEASE_WIFI_UUID)):
                self.loaded=self.loaded.replace(original,update)
                self.assertRaises(ValueError,self.next)
            self.gpu["OrchardDomainPolicy"]="direct-retain-v1"
            self.assertEqual(self.next(),("identify",))
            for before,after in ((f.LEASE_GPU_UUID,f.DRAIN_GPU_UUID),(f.LEASE_CAMERA_UUID,f.BOARD_CAMERA_UUID),
                                 (f.LEASE_WIFI_UUID,f.ROLE_UUID)):
                with patch.object(self,"loaded",self.loaded.replace(before,after)):
                    self.assertRaises(ValueError,self.next)
            with patch.dict(self.g,{"orchard,gp106-lease-trial":b"\0"}):
                self.assertRaises(ValueError,self.next)
        if pmu:
            self.assertNotIn(f.PMU_WIFI_UUID,post.STATION_REVISIONS)
            for k in ("OrchardHostMapping","OrchardPmuResult","OrchardInitBlocks","OrchardCombinedBlocks"):
                with patch.dict(self.gpu,{k:0}):
                    self.assertRaises(ValueError,self.next)
            self.g.update(f.marks(f.PMU_KEYS))
            self.gpu.update(OrchardAperturePolicy="board-pmu-v1",OrchardDomainPolicy="direct-survey-v1")
            pairs=((f.LEASE_GPU_UUID,f.PMU_GPU_UUID),(f.LEASE_CAMERA_UUID,f.PMU_CAMERA_UUID),
                   (f.LEASE_WIFI_UUID,f.PMU_WIFI_UUID))
            for original,update in pairs:
                self.assertRaises(ValueError,self.next)
                self.loaded=self.loaded.replace(original,update)
            self.assertEqual(self.next(),("identify",))
            for original,update in pairs:
                with patch.object(self,"loaded",self.loaded.replace(update,original)):
                    self.assertRaises(ValueError,self.next)
            for k in f.marks(f.PMU_KEYS + f.LEASE_KEYS):
                with patch.dict(self.g):
                    del self.g[k]
                    self.assertRaises(ValueError,self.next)
            for k,v in (("OrchardAperturePolicy","board-v1"),("OrchardDomainPolicy","direct-retain-v1")):
                with patch.dict(self.gpu,{k:v}):
                    self.assertRaises(ValueError,self.next)
        initial=("identify",)
        if audit:
            self.assertTrue(pmu)
            self.g.update(f.marks(f.AUDIT_KEYS))
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardAperturePolicy"]="board-audit-v1"
            pairs=((f.PMU_GPU_UUID,f.AUDIT_GPU_UUID),(f.PMU_CAMERA_UUID,f.AUDIT_CAMERA_UUID),
                   (f.PMU_WIFI_UUID,f.AUDIT_WIFI_UUID))
            for before,after in pairs:
                self.assertRaises(ValueError,self.next)
                self.loaded=self.loaded.replace(before,after)
            initial=("identify","station-only")
            self.assertEqual(self.next(),initial)
            self.assertNotIn(f.AUDIT_WIFI_UUID,post.STATION_REVISIONS)
            for before,after in pairs:
                with patch.object(self,"loaded",self.loaded.replace(after,before)):
                    self.assertRaises(ValueError,self.next)
            for key in f.marks(f.AUDIT_KEYS+f.PMU_KEYS):
                with patch.dict(self.g):
                    del self.g[key]
                    self.assertRaises(ValueError,self.next)
        if handoff:
            self.assertTrue(audit)
            with patch.dict(self.radio,OrchardRadioHandoff="lease-v1"):
                self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.AUDIT_WIFI_UUID,f.HANDOFF_WIFI_UUID)
            self.assertRaises(ValueError,self.next)
            for marker in ("", True, "lease-v2"):
                with patch.dict(self.radio,OrchardRadioHandoff=marker):
                    self.assertRaises(ValueError,self.next)
            self.radio["OrchardRadioHandoff"]="lease-v1"
            self.assertEqual(self.next(),initial)
        if pace:
            with patch.dict(self.gpu,OrchardBoardBudget="two-passes-v1"):
                self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.AUDIT_GPU_UUID,f.PACE_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            for marker in ("",True,"two-passes-v2"):
                with patch.dict(self.gpu,OrchardBoardBudget=marker):
                    self.assertRaises(ValueError,self.next)
            self.gpu["OrchardBoardBudget"]="two-passes-v1"
            self.assertEqual(self.next(),initial)
        if owner:
            self.radio["OrchardRadioHandoff"]="owner-v2"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="directory-v2"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.PACE_GPU_UUID,f.OWNER_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.HANDOFF_WIFI_UUID,f.OWNER_WIFI_UUID)
            self.assertEqual(self.next(),initial)
            with patch.dict(self.gpu,OrchardLayoutRefusal="interface"):
                self.assertRaises(ValueError,self.next)
            with patch.dict(self.radio,OrchardRadioHandoff="lease-v1"):
                self.assertRaises(ValueError,self.next)
        if mirror:
            self.radio["OrchardRadioHandoff"]="selection-v3"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="mirror-v3"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.OWNER_GPU_UUID,f.MIRROR_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.OWNER_WIFI_UUID,f.MIRROR_WIFI_UUID)
            self.assertEqual(self.next(),initial)
        if span:
            self.radio["OrchardRadioHandoff"]="span-v4"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="span-v4"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.MIRROR_GPU_UUID,f.SPAN_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.MIRROR_WIFI_UUID,f.SPAN_WIFI_UUID)
            self.assertEqual(self.next(),initial)
        if proof:
            self.radio["OrchardStationRoles"]="readback-v2"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="proof-v5"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.SPAN_GPU_UUID,f.PROOF_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.SPAN_WIFI_UUID,f.PROOF_WIFI_UUID)
            self.assertEqual(self.next(),initial)
        if step:
            self.radio["OrchardStationRoles"]="readback-v3"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="step-v6"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.PROOF_GPU_UUID,f.STEP_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.PROOF_WIFI_UUID,f.STEP_WIFI_UUID)
            self.assertEqual(self.next(),initial)
        if bridge:
            self.radio["OrchardStationRoles"]="readback-v4"
            self.assertRaises(ValueError,self.next)
            self.gpu["OrchardLayoutPolicy"]="bridge-v7"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.STEP_GPU_UUID,f.BRIDGE_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.STEP_WIFI_UUID,f.BRIDGE_WIFI_UUID)
            self.assertEqual(self.next(),initial)
            with patch.dict(self.gpu,OrchardExtensionReview=0x1a94):
                self.assertRaises(ValueError,self.next)
        if dock:
            self.radio["OrchardStationRoles"]="local-v1"
            self.gpu["OrchardLayoutPolicy"]="dock-v8"
            for a,b in ((f.BRIDGE_GPU_UUID,f.DOCK_GPU_UUID),(f.BRIDGE_WIFI_UUID,f.DOCK_WIFI_UUID),
                        (f.AUDIT_CAMERA_UUID,f.DOCK_CAMERA_UUID)):
                self.assertRaises(ValueError,self.next)
                self.loaded=self.loaded.replace(a,b)
            self.assertEqual(self.next(),initial)
        if one:
            self.gpu["OrchardLayoutPolicy"]="one-v9"
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.DOCK_GPU_UUID,f.ONE_GPU_UUID)
            self.assertRaises(ValueError,self.next)
            self.loaded=self.loaded.replace(f.DOCK_WIFI_UUID,f.ONE_STATION_UUID if private_station else f.ONE_WIFI_UUID)
            self.assertRaises(ValueError,self.next)
            self.w.update(f.marks(("peer-home",)))
            self.assertRaises(ValueError,self.next)
            self.radio["OrchardStationRoles"]="peer-home-v1"
            self.assertRaises(ValueError,self.next)
            del self.radio["OrchardStationReceipt"]
            self.assertEqual(self.next(),initial)
            with patch.dict(self.gpu,OrchardBoardFootprint=0x10000001):
                self.assertRaises(ValueError,self.next)
        def registry(kind,key,*args):
            if key==typing_status.CLASS:
                return [keyboard]
            return {"RP05":[self.port],"orchard,front-scene-trial":[self.c],"orchard,fusion":[self.w],
                    "IntelAccelerator":[{}],"IOMapper":[{}]}.get(key,[])
        def read(path,*args):
            return {"kmutil":self.loaded.encode(),"pmset":b"AC Power","sw_vers":b"24G720",
                    "sysctl":b""}[Path(path).name]
        with (patch.object(post,"registry",side_effect=registry),patch.object(post,"run",side_effect=read),
              patch.object(post.subprocess,"run") as runner):
            runner.return_value.returncode=1
            login=post.report(only_trial=True)
            if receipt:
                self.assertIs(login.get("fusion_receipt",False),not one)
                with patch.dict(keyboard,OrchardTypingGuard=False):
                    denied=post.report(only_trial=True)
                    self.assertEqual(denied["fusion_trial"],"unconfirmed")
                    self.assertNotIn("fusion_next",denied)
                    self.assertRaises(ValueError,request.baseline,denied)
        request.baseline(login)
        self.assertIs(login["fusion_board"],True)
        self.assertIs(login.get("fusion_paths",False),paths)
        self.assertIs(login.get("fusion_roles",False),roles)
        self.assertIs(login.get("fusion_drain",False),drain)
        self.assertIs(login.get("fusion_lease",False),lease)
        self.assertIs(login.get("fusion_pmu",False),pmu)
        self.assertIs(login.get("fusion_audit",False),audit)
        self.assertIs(login.get("fusion_handoff",False),handoff)
        self.assertIs(login.get("fusion_pace",False),pace)
        self.assertIs(login.get("fusion_owner",False),owner)
        self.assertIs(login.get("fusion_mirror",False),mirror)
        self.assertIs(login.get("fusion_span",False),span)
        self.assertIs(login.get("fusion_proof",False),proof)
        self.assertIs(login.get("fusion_step",False),step)
        self.assertIs(login.get("fusion_bridge",False),bridge)
        self.assertIs(login.get("fusion_dock",False),dock)
        self.assertIs(login.get("fusion_one",False),one)
        self.assertIs(login.get("fusion_private_station",False),private_station)
        self.assertEqual(f.profile_name(dict(login,fusion_private_station=1)),f.UNKNOWN_PROFILE)
        self.assertIs(login.get("fusion_peer",False),one)
        self.assertEqual(f.profile_name(dict(login,fusion_peer=not one)),f.UNKNOWN_PROFILE)
        self.assertEqual(f.profile_name(login),"one.cfg" if one else "dock.cfg" if dock else "bridge.cfg" if bridge else "step.cfg" if step else "proof.cfg" if proof else "span.cfg" if span else "mirror.cfg" if mirror else "owner.cfg" if owner else "pace.cfg" if pace else
                         "link.cfg" if handoff else "audit.cfg" if audit else
                         "next.cfg" if pmu else "go.cfg" if lease else "all.cfg")
        with (patch.object(request,"registry",side_effect=registry),patch.object(request,"run",side_effect=read),
              patch.object(request,"camera_clients_present",return_value=False),
              patch.object(request,"route_present",return_value=True)):
            self.assertEqual(request.observe(login)[1],initial)
            for marker in (not audit,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_audit":marker})
            for marker in (not handoff,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_handoff":marker})
            for marker in (not pace,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_pace":marker})
            for marker in (not owner,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_owner":marker})
            for marker in (not mirror,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_mirror":marker})
            for marker in (not one,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_one":marker})
            for marker in (not private_station,1):
                self.assertRaises(ValueError,request.observe,login | {"fusion_private_station":marker})
            for marker in (not dock,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_dock":marker})
            for marker in (not bridge,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_bridge":marker})
            for marker in (not step,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_step":marker})
            for marker in (not proof,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_proof":marker})
            for marker in (not span,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_span":marker})
            self.assertRaises(ValueError,request.observe,login | {"fusion_station_only":True})
            if receipt:
                with patch.dict(keyboard,OrchardTypingGuard=False):
                    self.assertRaises(ValueError,request.observe,login)
            for marker in (not (receipt and not one),1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_receipt":marker})
            for marker in (not paths,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_paths":marker})
            for marker in (not roles,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_roles":marker})
            for marker in (not drain,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_drain":marker})
            for marker in (not lease,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_lease":marker})
            for marker in (not pmu,1,None):
                self.assertRaises(ValueError,request.observe,login | {"fusion_pmu":marker})
            for bad in (False,None,1):
                self.assertRaises(ValueError,request.observe,login | {"fusion_board":bad})
            del login["fusion_board"]
            self.assertRaises(ValueError,request.observe,login)

    def test_path_helper_is_only_for_new_gpu_operations(self):
        import stage_paths_all as candidate
        self.assertEqual(candidate.ALL.shortcut,candidate.receipt.ALL.shortcut)
        self.assertNotEqual(candidate.ALL.profile,candidate.receipt.ALL.profile)
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            self.assertRaises(ValueError,candidate.path_helper,root)
            self.assertRaises(ValueError,candidate.check,root,{"config.plist":"wrong"})
            with patch.object(candidate,"path_helper",return_value=root/"gpu") as validate:
                for op in request.GPU:
                    self.assertRaises(ValueError,request.arguments,op,board=True,paths=True)
                    self.assertNotEqual(request.arguments(op,board=True,receipt=True)[0],root/"gpu")
                    self.assertEqual(request.arguments(op,board=True,receipt=True,paths=True),
                                     [root/"gpu","--"+op])
                for op in request.HANDOFF:
                    self.assertEqual(request.arguments(op,board=True,receipt=True,paths=True),
                                     request.arguments(op,board=True,receipt=True))
                self.assertEqual(validate.call_count,len(request.GPU))

    def test_power_helper_never_falls_back_to_original_reader(self):
        import stage_paths_all as candidate
        self.assertEqual(candidate.GUARD.shortcut,candidate.ALL.shortcut)
        self.assertNotEqual(candidate.GUARD.profile,candidate.ROLES.profile)
        self.assertRaises(ValueError,candidate.selection,False,True)
        self.assertRaises(ValueError,candidate.manifest,drain=True)
        with patch.object(candidate,"path_helper",return_value=Path("drain")) as reader:
            for op in request.GPU:
                self.assertRaises(ValueError,request.arguments,op,board=True,receipt=True,drain=True)
                args=request.arguments(op,board=True,receipt=True,paths=True,drain=True)
                self.assertEqual(args,[Path("drain"),"--"+op])
                reader.assert_called_with(drain=True)
            for op in request.HANDOFF:
                self.assertEqual(request.arguments(op,board=True,receipt=True,paths=True,drain=True),
                                 request.arguments(op,board=True,receipt=True))
            self.assertEqual(reader.call_count,len(request.GPU))
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            self.assertRaises(ValueError,candidate.path_helper,root,drain=True)

    def test_domain_helpers_require_the_complete_pair(self):
        import stage_lease_all as candidate
        with tempfile.TemporaryDirectory() as work:
            self.assertRaises(ValueError,candidate.lease_helpers,Path(work).resolve())
        with patch.object(candidate,"lease_helpers",return_value=Path("lease")) as checked:
            for op in request.GPU+request.HANDOFF:
                self.assertRaises(ValueError,request.arguments,op,board=True,receipt=True,paths=True,lease=True)
                args=request.arguments(op,board=True,receipt=True,paths=True,drain=True,lease=True)
                tool="request-qualification" if op in request.GPU else "request-lease"
                self.assertEqual(args,[Path("lease")/tool,"--"+op])
            self.assertEqual(checked.call_count,len(request.GPU+request.HANDOFF))

    def test_survey_selects_only_its_own_reviewed_helper_pair(self):
        import stage_lease_all as candidate
        policy=dict(board=True,receipt=True,paths=True,drain=True,lease=True,pmu=True)
        self.assertNotEqual(candidate.HELPERS,candidate.PMU_HELPERS)
        self.assertFalse(set(candidate.TOOLS.values()) & set(candidate.PMU_TOOLS.values()))
        with patch.object(candidate,"lease_helpers",return_value=Path("survey")) as checked:
            for op in request.GPU+request.HANDOFF:
                for flag in ("lease","drain","paths","receipt","board"):
                    self.assertRaises(ValueError,request.arguments,op,**(policy | {flag:False}))
                args=request.arguments(op,**policy)
                tool="request-qualification" if op in request.GPU else "request-pmu"
                self.assertEqual(args,[Path("survey")/tool,"--"+op])
                checked.assert_called_with(pmu=True)
            self.assertEqual(checked.call_count,len(request.GPU+request.HANDOFF))
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            with patch.object(candidate,"inventory",return_value=candidate.TOOLS):
                self.assertRaises(ValueError,candidate.lease_helpers,root,pmu=True)

    def test_read_only_companion_cannot_masquerade_as_lease(self):
        from verify_marvell_build import check_board_variant
        old=b"board-v1\0direct-retain-v1\0"
        new=(b"board-pmu-v1\0direct-survey-v1\0twelve-direct-and-released\0"
             b"OrchardPmuResult\0orchard,gp106-pmu-trial\0")
        for data,pmu in ((old,False),(new,True)):
            check_board_variant(data,pmu)
            for other in (old+new,b"",data[:-1],old if pmu else new):
                self.assertRaises(RuntimeError,check_board_variant,other,pmu)
        audit = (new.replace(b"board-pmu-v1",b"board-audit-v1") +
                 b"orchard,gp106-audit-trial\0unused-and-retired\0OrchardBoardStep\0" +
                 b"OrchardBoardTransaction\0OrchardBoardFault\0OrchardBoardCleanup\0")
        check_board_variant(audit,True,audit=True)
        handoff=audit+b"OrchardRadioHandoff\0lease-v1\0"
        check_board_variant(handoff,True,audit=True,handoff=True)
        owner=handoff.replace(b"lease-v1",b"owner-v2")
        check_board_variant(owner,True,audit=True,handoff=True,owner=True)
        mirror=owner.replace(b"owner-v2",b"selection-v3")
        check_board_variant(mirror,True,audit=True,handoff=True,owner=True,mirror=True)
        span=mirror.replace(b"selection-v3",b"span-v4")
        selection=dict(audit=True,handoff=True,owner=True,mirror=True)
        check_board_variant(span,True,**selection,span=True)
        proof=span+b"readback-v2\0OrchardStartupBoundary\0"
        check_board_variant(proof,True,**selection,span=True,proof=True)
        step=proof.replace(b"readback-v2",b"readback-v3")
        check_board_variant(step,True,**selection,span=True,proof=True,step=True)
        for bad in (proof,step+b"readback-v2\0"):
            self.assertRaises(RuntimeError,check_board_variant,bad,True,**selection,span=True,proof=True,step=True)
        self.assertRaises(RuntimeError,check_board_variant,step,True,**selection,span=True,proof=True)
        bridge=step.replace(b"readback-v3",b"readback-v4")
        check_board_variant(bridge,True,**selection,span=True,proof=True,step=True,bridge=True)
        self.assertRaises(RuntimeError,check_board_variant,bridge,True,**selection,span=True,proof=True,step=True)
        self.assertRaises(RuntimeError,check_board_variant,step,True,**selection,span=True,proof=True,step=True,bridge=True)
        self.assertRaises(RuntimeError,check_board_variant,proof,True,**selection,span=True)
        for bad in (span,proof+b"readback-v1\0",proof[:-1]):
            self.assertRaises(RuntimeError,check_board_variant,bad,True,**selection,span=True,proof=True)
        self.assertRaises(RuntimeError,check_board_variant,span,True,**selection)
        for other in (mirror, span+b"register-descriptor\0", span+b"selection-v3\0"):
            self.assertRaises(RuntimeError,check_board_variant,other,True,**selection,span=True)
        self.assertRaises(RuntimeError,check_board_variant,mirror,True,audit=True,handoff=True,owner=True)
        self.assertRaises(RuntimeError,check_board_variant,owner,True,audit=True,handoff=True,owner=True,mirror=True)
        self.assertRaises(RuntimeError,check_board_variant,owner,True,audit=True,handoff=True)
        self.assertRaises(RuntimeError,check_board_variant,handoff,True,audit=True,handoff=True,owner=True)
        self.assertRaises(RuntimeError,check_board_variant,owner+handoff,True,audit=True,handoff=True,owner=True)
        self.assertRaises(RuntimeError,check_board_variant,handoff,True,audit=True)
        self.assertRaises(RuntimeError,check_board_variant,audit,True,audit=True,handoff=True)
        self.assertRaises(RuntimeError,check_board_variant,audit,False,audit=True)
        for missing in audit.split(b"\0")[:-1]:
            self.assertRaises(RuntimeError,check_board_variant,
                              audit.replace(missing+b"\0",b""),True,audit=True)
        for other in (old,new,old+audit,new+audit):
            self.assertRaises(RuntimeError,check_board_variant,other,True,audit=True)

    def test_temporary_profiles_do_not_accept_mixed_inputs(self):
        import stage_lease_all as candidate
        before=candidate.paths.GUARD.profile
        go=candidate.GO.profile
        tools={"request-pmu":"a","request-qualification":"b"}
        files={"config.plist":candidate.sha256(b"config").hexdigest()}
        with patch.object(candidate,"exchange") as publish,patch.object(candidate,"check_build") as inspect:
            for profile,mode,t,f in ((go,"lease",candidate.TOOLS,files),(before,"pmu",tools,files),
                                      (go,"pmu",candidate.TOOLS,files),(go,"pmu",tools,{}),
                                      (go,"pmu",tools,{"config.plist":"changed"}),
                                      (go,"other",tools,files)):
                with self.assertRaisesRegex(ValueError,"candidate"):
                    with candidate.candidate((),f,b"config",prior=profile,tools=t,mode=mode):
                        self.fail("Mismatched profile accepted")
            for name in ("",".","/EFI","Kexts//controller","../elsewhere","Kexts/../config.plist"):
                with self.assertRaisesRegex(ValueError,"manifest"):
                    with candidate.candidate((),files|{name:"a"},b"config",prior=go,tools=tools,mode="pmu"):
                        self.fail("Invalid path accepted")
            inspect.assert_not_called()
            publish.assert_not_called()
        with patch.object(stage,"signature") as sign:
            self.assertRaises(ValueError,stage.libraries,None,pmu=True)
            sign.assert_not_called()

    def test_pmu_rehearsal_has_no_publication_path(self):
        import stage_lease_all as candidate
        self.assertEqual(set(candidate.PMU_CHANGES),set(candidate.CHANGES))
        self.assertNotEqual(candidate.PMU_TREE,candidate.TREE)
        self.assertTrue(all(pin!=candidate.CHANGES[k] for k,pin in candidate.PMU_CHANGES.items()))
        self.assertRaises(ValueError,candidate.pmu_manifest,{},b"")
        original,proposed={"config.plist":"prior"},{"config.plist":"new"}
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            tools=root/"tools"
            @contextlib.contextmanager
            def fixture(*args,**kwargs):
                self.assertEqual(kwargs,dict(prior=candidate.GO.profile,tools=candidate.PMU_TOOLS,mode="pmu"))
                yield root,tools
            with patch.object(candidate,"exchange") as publish,patch.object(candidate,"media") as media, \
                    patch.object(candidate,"check") as check,patch.object(candidate,"candidate",fixture), \
                    patch.object(candidate,"pmu_manifest",return_value=(proposed,b"updated")), \
                    patch.object(candidate.subprocess,"run"),patch.object(stage,"libraries") as libraries, \
                    patch.object(stage,"validation"),patch.object(candidate,"inventory") as items, \
                    contextlib.redirect_stdout(io.StringIO()):
                items.side_effect=[proposed,candidate.PMU_TOOLS]
                candidate.rehearse_pmu((),original,b"old")
                libraries.assert_called_once_with(root,paths=True,roles=True,drain=True,lease=True,pmu=True)
                self.assertEqual(check.call_count,2)
                items.side_effect=[proposed,candidate.TOOLS]
                self.assertRaises(ValueError,candidate.rehearse_pmu,(),original,b"old")
                publish.assert_not_called()
                media.assert_not_called()

    def test_timed_menu_defaults_to_existing_daily_not_experimental(self):
        import stage_lease_all as candidate
        menu=candidate.GO.shortcut
        self.assertTrue(menu.startswith(b"set default=0\nunset fallback\nset timeout_style=menu\nset timeout=5\n"))
        self.assertEqual(menu.count(b"menuentry "),2)
        self.assertNotIn(b"save_env",menu)
        self.assertLess(menu.index(b"/SB2/native/OpenCore.efi"),menu.index(b"--hotkey=a"))
        self.assertLess(menu.index(b"--hotkey=a"),menu.index(b"/SB2/go/OpenCore.efi"))
        self.assertNotIn(b"EFI/OC",menu)
        self.assertNotEqual(candidate.GO.slug,candidate.old.ALL.slug)
        self.assertNotEqual(candidate.GO.profile,candidate.paths.GUARD.profile)
        with self.assertRaises(ValueError):
            candidate.Choice("go","","","-1").shortcut
        self.assertEqual(candidate.NEXT.shortcut,menu.replace(b"/SB2/go/",b"/SB2/next/"))
        self.assertNotEqual(candidate.NEXT.profile,candidate.GO.profile)
        for slug,revision in (("next","-2"),("go/../next","-1"),("Next","-1")):
            with self.assertRaises(ValueError):
                candidate.Choice(slug,"","",revision).shortcut

    def test_pmu_publication_preserves_the_prior_menu(self):
        import stage_lease_all as candidate
        old,new={"old":"one"},{"new":"two"}
        with patch("check_defaults.check",return_value=0),patch.object(candidate,"add_profile") as add, \
                patch.object(candidate.base,"mounted_identity",return_value=(1,2)), \
                patch.object(candidate,"verify_inputs") as recovery,patch.object(candidate,"existing") as daily, \
                patch.object(candidate,"lease_helpers") as helpers,patch.object(candidate,"checked_entry") as entry, \
                contextlib.redirect_stdout(io.StringIO()):
            entry.side_effect=ValueError("old profile changed")
            self.assertRaises(ValueError,candidate.media,old,True,extended=new)
            add.assert_not_called()
            entry.reset_mock()
            daily.reset_mock()
            entry.side_effect=None
            candidate.media(old,True,extended=new)
            expected=(Path("/Volumes/ubuntu"),Path("/Volumes/Surface-Installed-Ubuntu"))
            add.assert_called_once_with(*expected,candidate.NEXT,new,candidate.check_pmu)
            recovery.assert_called_once_with(*expected)
            helpers.assert_called_once_with(pmu=True)
            self.assertEqual(daily.call_count,2)
            self.assertEqual([c.args[1] for c in entry.call_args_list],
                             [candidate.GO,candidate.GO,candidate.NEXT])
            add.reset_mock()
            with patch.object(candidate.old,"detected_paths",return_value=expected):
                candidate.media(old,False,extended=new)
            add.assert_not_called()

    def test_timed_menu_publication_needs_daily_jobs_and_unchanged_mounts(self):
        import stage_lease_all as candidate
        with patch("check_defaults.check",return_value=77),patch.object(candidate,"add_profile") as add:
            self.assertRaises(ValueError,candidate.media,{},True)
            add.assert_not_called()
        with patch("check_defaults.check",return_value=0),patch.object(candidate,"add_profile") as add, \
                patch.object(candidate.base,"mounted_identity",side_effect=[(1,2),(1,3)]), \
                patch.object(candidate,"existing"):
            self.assertRaises(ValueError,candidate.media,{},True)
            add.assert_not_called()

    def test_receipt_helper_is_only_for_new_clock_operations(self):
        import stage_receipt_all as candidate
        self.assertEqual(candidate.ALL.shortcut,candidate.board.ALL.shortcut)
        self.assertNotEqual(candidate.ALL.profile,candidate.board.ALL.profile)
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            self.assertRaises(ValueError,candidate.clock_helper,root)
            self.assertRaises(ValueError,candidate.check,root,{"config.plist":"wrong"})
            with patch.object(candidate,"clock_helper",return_value=root/"clock") as validate:
                for op in ("measure-clock","clock-status"):
                    self.assertRaises(ValueError,request.arguments,op,receipt=True)
                    self.assertNotEqual(request.arguments(op,board=True)[0],root/"clock")
                    self.assertEqual(request.arguments(op,board=True,receipt=True)[0],root/"clock")
                for op in request.GPU+request.HANDOFF:
                    self.assertEqual(request.arguments(op,board=True),
                                     request.arguments(op,board=True,receipt=True))
                self.assertEqual(validate.call_count,2)

    def test_read_only_gpu_report_requires_stable_complete_inventory(self):
        import check_gpu as gpu
        login = dict(fusion_trial="waiting",boot_session="00000000-0000-0000-0000-00000000000b")
        def check(row, after=None, memory=gpu.SUCCESS):
            def status(data):
                return data, f.next_steps(data, [])
            with (patch.object(request, "baseline") as guard, patch.object(gpu, "login_snapshot", return_value=login),
                  patch.object(request, "observe", side_effect=[status(row), status(after or row)]),
                  patch.object(request, "stopped",return_value=False),
                  patch.object(request, "check") as issue, contextlib.redirect_stdout(io.StringIO()) as text):
                result = gpu.fusion_report(login, memory)
                guard.assert_called_once_with(login)
                issue.assert_not_called()
                return result, text.getvalue()
        before = self.snapshot()
        self.assertIn("pending GTX phase: identify", check(before)[1])
        self.inventory()
        self.assertIn("Firmware marker clear", check(self.snapshot())[1])
        self.assertEqual(check(self.snapshot())[0],77)
        self.gpu.update(OrchardCapacityState="size-confirmed-and-released", OrchardCopyMask=7,
                        OrchardUnsharedMask=4, OrchardVRAMMiB=6144, OrchardAddressableMiB=5760)
        ready = self.snapshot()
        self.assertEqual(check(ready)[0],0)
        self.assertIn("5760 MiB", check(ready)[1])
        self.assertEqual(check(ready, memory="pending")[0],77)
        self.gpu.update(OrchardAddressableMiB=6144)
        self.assertEqual(check(ready, self.snapshot())[0],77)

    def test_board_label_compares_only_the_verified_prefix(self):
        import check_gpu as gpu
        from uuid import UUID
        self.assertEqual(gpu.board_note({"board":True}),"Board reader: no observation.")
        self.board()
        self.inventory()
        self.gpu["OrchardBoardState"]=f.WAIT
        self.assertNotIn("BIOS word",gpu.board_note(self.snapshot()))
        self.gpu.update(OrchardBoardState="layout-checked-and-released",OrchardBoardVersion=0x86066200,
                        OrchardBoardImages=2,OrchardBoardPreOS=False)
        row=self.snapshot()
        note=gpu.board_note(row)
        self.assertIn("86066200 agrees with",note)
        self.assertIn("OEM byte not reported",note)
        self.assertNotIn(".01",note)
        before=self.next()
        self.gpu["OrchardBoardVersion"]+=1
        change=self.snapshot()
        self.assertIn("86066201 differs from",gpu.board_note(change))
        self.assertEqual(before,self.next())
        login=dict(fusion_trial="waiting",boot_session=str(UUID(int=11)))
        with (patch.object(request,"baseline"),patch.object(request,"stopped",return_value=False),
              patch.object(request,"observe",side_effect=[(row,before),(change,before)]),
              patch.object(request,"check") as issue,contextlib.redirect_stdout(io.StringIO()) as text):
            self.assertEqual(gpu.fusion_report(login,gpu.SUCCESS),77)
            self.assertNotIn("BIOS word",text.getvalue())
            issue.assert_not_called()

    def test_additive_configuration(self):
        original = {"Kernel":{"Add":[{"Enabled":True,"Arch":"x86_64","MinKernel":"24.6.0",
                                       "MaxKernel":"24.6.0","BundlePath":"OrchardGP106Qualification.kext"}]},
                    "DeviceProperties":{"Add":{},"Delete":{}}}
        with patch.object(stage,"policy") as policy:
            cfg = plistlib.loads(stage.configuration(original))
            policy.assert_called_once_with(original)
            self.assertEqual(cfg["Kernel"]["Add"][:1],original["Kernel"]["Add"])
            self.assertEqual(cfg["DeviceProperties"]["Add"],
                             {stage.CIO2:f.marks(f.CAMERA_KEYS),stage.WLAN:f.marks(f.RADIO_KEYS)})
            self.assertRaises(ValueError,stage.configuration,cfg)
            original["DeviceProperties"]["Delete"][stage.WLAN.upper()]=[]
            self.assertRaises(ValueError,stage.configuration,original)
        self.assertEqual(stage.FUSION.shortcut,b"if chainloader /SB2/fusion/OpenCore.efi; then\n  boot\nfi\n")

    def test_board_rehearsal_preserves_the_existing_profile(self):
        import stage_all as old
        import stage_board_all as candidate
        self.assertEqual(candidate.ALL.shortcut,old.ALL.shortcut)
        self.assertNotEqual(candidate.ALL.profile,old.ALL.profile)
        prior={candidate.GPU:f.marks(f.GPU_KEYS),stage.CIO2:f.marks(f.CAMERA_KEYS+f.STATION_KEYS),
               stage.WLAN:f.marks(f.RADIO_KEYS)}
        cfg={"DeviceProperties":{"Add":prior,"Delete":{}},"Kernel":{"Add":[{"Enabled":True}]}}
        raw=plistlib.dumps(cfg)
        data=candidate.configuration(raw)
        expected=plistlib.loads(raw)
        expected["DeviceProperties"]["Add"][candidate.GPU].update(f.marks(f.BOARD_KEYS))
        self.assertEqual(plistlib.loads(data),expected)
        self.assertRaises(ValueError,candidate.configuration,data)
        def extended(original):
            return candidate.extend_gpu(original,f.GPU_KEYS+f.BOARD_KEYS,f.PATH_KEYS)
        revised=extended(data)
        expected["DeviceProperties"]["Add"][candidate.GPU].update(f.marks(f.PATH_KEYS))
        self.assertEqual(plistlib.loads(revised),expected)
        for bad in (raw,revised):
            self.assertRaises(ValueError,extended,bad)
        def roles(original):
            return candidate.extend_endpoint(original,stage.WLAN,f.RADIO_KEYS,f.ROLE_KEYS)
        survey=roles(revised)
        expected["DeviceProperties"]["Add"][stage.WLAN].update(f.marks(f.ROLE_KEYS))
        self.assertEqual(plistlib.loads(survey),expected)
        self.assertRaises(ValueError,roles,survey)
        props=plistlib.loads(revised)["DeviceProperties"]
        for node,bad in ((props["Add"][stage.CIO2],f.marks(f.ROLE_KEYS)),
                         (props["Add"][stage.WLAN],{"orchard,station-clock":False}),
                         (props["Delete"],{stage.WLAN.upper():[]})):
            with patch.dict(node,bad):
                self.assertRaises(ValueError,roles,plistlib.dumps({"DeviceProperties":props}))
        for node,bad in ((prior[stage.WLAN],f.marks(f.BOARD_KEYS)),
                         (prior[candidate.GPU],{"orchard,gp106-manual-trial":True}),
                         (cfg["DeviceProperties"]["Delete"],{candidate.GPU.upper():[]})):
            with patch.dict(node,bad):
                self.assertRaises(ValueError,candidate.configuration,plistlib.dumps(cfg))
        with tempfile.TemporaryDirectory() as folder:
            location=Path(folder).resolve()
            self.assertRaises(ValueError,candidate.check_helpers,location)
            self.assertRaises(ValueError,candidate.check,location,{"config.plist":"wrong"})

    def test_all_profile_only_adds_camera_markers_and_reviewed_files(self):
        import stage_all as all_profile
        cfg={"DeviceProperties":{"Add":{stage.CIO2:f.marks(f.CAMERA_KEYS),stage.WLAN:f.marks(f.RADIO_KEYS)}}}
        raw=plistlib.dumps(cfg)
        original={"config.plist":"old","gpu":"fixed","wifi":"fixed"}
        with (patch.object(stage,"manifest",return_value=(original,raw)),
              patch.object(all_profile,"fingerprint",return_value=all_profile.TREE),
              patch.object(all_profile,"CHANGES", {str(i):"fixed" for i in range(385)})):
            files,data=all_profile.manifest()
            self.assertEqual(files["gpu"],"fixed")
            self.assertEqual(files["wifi"],"fixed")
            cfg["DeviceProperties"]["Add"][stage.CIO2].update(f.marks(f.STATION_KEYS))
            self.assertEqual(plistlib.loads(data),cfg)
        self.assertEqual(all_profile.ALL.shortcut,b"if chainloader /SB2/all/OpenCore.efi; then\n  boot\nfi\n")


class RecoveryReadback(unittest.TestCase):
    roots = (Path("/Volumes/ubuntu"),Path("/Volumes/Surface-Installed-Ubuntu"))

    def test_all_readback_finds_numbered_mounts_and_refuses_ambiguity(self):
        import stage_all as profile
        usb, installed = Path("/Volumes/ubuntu 1"),Path("/Volumes/Ubuntu")
        other = Path("/Volumes/ubuntu 2")
        found = [Path("/Volumes/Unrelated"),installed,usb]
        def info(path):
            self.assertIn(path,(usb,installed,other))
            return dict(Internal=path==installed,MountPoint=str(path))
        with (patch.object(Path,"iterdir",return_value=found),patch.object(Path,"is_symlink",return_value=False),
              patch.object(Path,"is_mount",return_value=True),patch.object(stage,"disk",side_effect=info),
              patch.object(Path,"stat",return_value=SimpleNamespace(st_dev=1))):
            self.assertEqual(profile.detected_paths(),(usb,installed))
            found.append(other)
            self.assertRaisesRegex(ValueError,"Ambiguous",profile.detected_paths)
            found[:]=[installed]
            self.assertRaisesRegex(ValueError,"two separate",profile.detected_paths)
            found.append(usb)
            with patch.object(Path,"is_symlink",return_value=True):
                self.assertRaises(ValueError,profile.detected_paths)

    def test_all_alternate_mounts_read_only_and_partial_is_not_a_pass(self):
        import stage_all as profile
        usb,installed=self.roots
        with (patch.object(profile,"add_profile") as write,
              patch.object(profile,"verify_inputs") as recovery,
              patch.object(profile,"existing"),patch.object(profile,"check") as check,
              patch.object(stage,"volume_identity") as inspect,
              patch.object(stage,"mounted_identity") as both,
              patch.object(stage,"plain",return_value=True),
              patch.object(Path,"read_bytes",return_value=profile.ALL.shortcut),
              contextlib.redirect_stdout(io.StringIO())):
            self.assertRaises(ValueError,profile.media,{},True,self.roots)
            write.assert_not_called()
            inspect.return_value=(1,None)
            self.assertEqual(profile.profile_only({},usb),77)
            inspect.side_effect=[(1,None),(2,None)]
            self.assertRaisesRegex(ValueError,"USB changed",profile.profile_only,{},usb)
            recovery.assert_not_called()
            both.assert_not_called()
            check.reset_mock()
            both.return_value=((1,None),(2,"local"))
            profile.media({},False,self.roots)
            recovery.assert_called_once_with(usb,installed)
            check.assert_called_once_with(usb/"SB2"/profile.ALL.slug,{})
            for index in (1,2,3):
                both.side_effect=["same"]*index+["changed"]
                self.assertRaises(ValueError,profile.media,{},False,self.roots)
            write.assert_not_called()

    def test_separate_device_checks(self):
        usb, installed = self.roots
        media = {
            usb: dict(MountPoint=str(usb),VolumeName="ubuntu",DeviceNode="usb",Internal=False,
                      BusProtocol="USB",FilesystemType="msdos",ParentWholeDisk="whole"),
            "whole": dict(Removable=True,MediaName="DataTraveler 3.0"),
            installed: dict(MountPoint=str(installed),VolumeName="Ubuntu",DeviceNode="ssd",
                            Internal=True,BusProtocol="PCI-Express",FilesystemType="ufsd_ExtFS",
                            VolumeUUID="local"),
        }
        numbers = {usb:1,installed:2,"usb":1,"ssd":2}
        def stat(path,**kwargs):
            return SimpleNamespace(st_dev=numbers[path],st_rdev=numbers[path])
        with (patch.object(stage,"disk",side_effect=media.__getitem__),
              patch.object(Path,"is_mount",return_value=True),
              patch.object(Path,"resolve",autospec=True,side_effect=lambda path,strict:path),
              patch.object(Path,"stat",autospec=True,side_effect=stat),
              patch.object(stage.os,"stat",side_effect=stat),
              patch.object(stage.os,"statvfs",return_value=SimpleNamespace(f_flag=stage.os.ST_RDONLY)) as fs):
            self.assertEqual(stage.mounted_identity(self.roots),((1,None),(2,"local")))
            for name,change in ((usb,dict(Internal=True)),(installed,dict(VolumeUUID="")),
                                ("whole",dict(Removable=False)),(usb,dict(MountPoint=str(installed))),
                                (installed,dict(BusProtocol="USB")),(usb,dict(FilesystemType="hfs"))):
                with patch.dict(media[name],change):
                    self.assertRaises(ValueError,stage.mounted_identity,self.roots)
            for altered in ({usb:2},{usb:2,"usb":2}):
                with patch.dict(numbers,altered):
                    self.assertRaises(ValueError,stage.mounted_identity,self.roots)
            fs.return_value.f_flag=0
            self.assertRaises(ValueError,stage.mounted_identity,self.roots)

    def test_explicit_mounts_can_never_publish(self):
        with (patch.object(stage,"volumes") as enumerate_all,
              patch.object(stage,"verify_inputs") as verify,
              patch.object(stage,"protected"),patch.object(stage,"add_profile") as write,
              patch.object(stage,"check") as check,patch.object(stage,"plain",return_value=True),
              patch.object(Path,"read_bytes",return_value=stage.FUSION.shortcut),
              patch.object(stage,"mounted_identity") as inspect,
              contextlib.redirect_stdout(io.StringIO())):
            for mode in ("publish","prepare","review"):
                self.assertRaises(ValueError,stage.run,mode,[],self.roots)
                self.assertRaises(ValueError,stage.readback,mode,{},self.roots)
            verify.assert_not_called()
            inspect.return_value="same"
            stage.readback("check",{},self.roots)
            self.assertEqual(verify.call_count,2)
            check.assert_called_once()
            for index in (1,2,3):
                inspect.side_effect=["same"]*index+["other"]
                self.assertRaises(ValueError,stage.readback,"check",{},self.roots)
            write.assert_not_called()
            enumerate_all.assert_not_called()
