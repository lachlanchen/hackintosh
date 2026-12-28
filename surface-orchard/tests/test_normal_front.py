from copy import deepcopy
from contextlib import ExitStack
from hashlib import sha256
import json
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import orchard_postboot as observer
import normal_front as normal
import undo_front as undo


class NormalFrontTests(unittest.TestCase):
    def test_longer_second_read_only_for_timed_out_kext_inventory(self):
        current = "20260000-0000-4000-8000-000000000002"
        for cmd, extend in ((["/usr/bin/kmutil", "showloaded", "--list-only"], True),
                            (["/usr/sbin/ioreg"], False), (["/usr/bin/kmutil"], False)):
            with tempfile.TemporaryDirectory() as d, patch.object(observer,"run",return_value=current.encode()), \
                 patch.object(observer, "report", side_effect=[subprocess.TimeoutExpired(cmd, 18),
                              {"boot_session":current}]) as probe, patch.object(observer.time,"sleep"):
                self.assertEqual(observer.login_check(Path(d)/"absent"), 0)
                self.assertEqual([c.kwargs["retry_inventory"] for c in probe.call_args_list], [False, extend])

    def test_unarmed_login_replaces_stale_success_even_if_enumeration_is_empty(self):
        current="20260000-0000-4000-8000-000000000002"
        other="20260000-0000-4000-8000-000000000001"
        for last,status,rc in ((None,"no-trial",0),({"boot_session":current},"complete",0),
                               ({"boot_session":other},"incomplete",1), ({}, "incomplete", 1),
                               ({"boot_session":None}, "incomplete", 1)):
            with tempfile.TemporaryDirectory() as tmp, patch.object(observer,"run",return_value=current.encode()), \
                 patch.object(observer,"report",side_effect=[None,last]) as probe, \
                 patch.object(observer.time,"sleep") as pause,patch.object(observer,"open_when_ready") as viewer:
                folder=Path(tmp)
                observer.save_report(folder,dict(boot_session=other,observation_status="complete"))
                self.assertEqual(observer.login_check(folder/"unused"),rc)
                data=json.loads((folder/"last-trial-login.json").read_bytes())
                self.assertEqual((data["boot_session"],data["observation_status"]),(current,status))
                self.assertEqual(probe.call_count,2)
                pause.assert_called_once_with(3)
                if status!="complete": viewer.assert_not_called()

    def test_login_timeout_does_not_leave_a_stale_success_or_open_camera(self):
        current="20260000-0000-4000-8000-000000000002"
        with tempfile.TemporaryDirectory() as d, patch.object(observer,"run",return_value=current.encode()), \
             patch.object(observer,"report",side_effect=subprocess.TimeoutExpired(["/usr/bin/kmutil"],18)) as probe, \
             patch.object(observer.time,"sleep"),patch.object(observer,"open_when_ready") as launch:
            folder=Path(d);request=folder/"request";request.write_text("20260000-0000-4000-8000-000000000001")
            observer.save_report(folder,{"observation_status":"complete","boot_session":"old"})
            self.assertEqual(observer.login_check(request),1)
            data=json.loads((folder/"last-trial-login.json").read_bytes())
            self.assertEqual((data["boot_session"],data["observation_status"],data["failed_tool"]),
                             (current,"incomplete","kmutil"))
            self.assertEqual(probe.call_count,2)
            self.assertFalse(request.exists()); launch.assert_not_called()

    def test_login_recovers_from_a_transient_failure(self):
        current="20260000-0000-4000-8000-000000000002"
        with tempfile.TemporaryDirectory() as d, patch.object(observer,"run",return_value=current.encode()), \
             patch.object(observer,"report",side_effect=[subprocess.CalledProcessError(1,["kmutil"]),
                              {"boot_session":current,"front_camera_trial":{}}]),patch.object(observer.time,"sleep"):
            self.assertEqual(observer.login_check(Path(d)/"request"),0)
            data=json.loads((Path(d)/"last-trial-login.json").read_bytes())
            self.assertEqual((data["observation_attempts"],data["observation_status"]),(2,"complete"))

    def test_frame_build_is_not_a_guessed_boot_path(self):
        row="art.lazying.driver.OrchardFrontFrame (0.1.0) "
        old=row+"A04018C9-C20F-337D-80CC-E8EFC03A7F55"
        burst=row+"EFCC9F2E-005A-3B75-8601-D2AA4EE22126"
        self.assertEqual(observer.frame_build(old),"front-frame.cfg")
        self.assertIn("same camera binary",observer.frame_build(burst))
        self.assertIn("ambiguous",observer.frame_build(old+"\n"+burst))

    def test_next_boot_opens_only_ready_viewer_once(self):
        before="20260000-0000-4000-8000-000000000001"
        after="20260000-0000-4000-8000-000000000002"
        ready={"front_scene":observer.SCENE_ATTACHED}
        with tempfile.TemporaryDirectory() as d, patch("front_camera_identity.verify",return_value="TEAM"), \
             patch("front_camera_identity.verify_release"), patch.object(observer,"run") as call:
            marker=Path(d)/"request"; marker.write_text(before)
            def observe(session,state):
                r={"boot_session":session,"front_camera_trial":state}
                observer.open_when_ready(marker,r);return r.get("viewer_handoff")
            self.assertIsNone(observe(before,ready)); self.assertTrue(marker.exists())
            self.assertIn("not opened",observe(after,{"test_frame":"idle"}));call.assert_not_called()
            marker.write_text(before)
            call.return_value=b"* * TEAM art.lazying.orchard-camera-viewer.front (0.1/1) Camera [activated enabled]"
            self.assertIn("opened Orchard Camera",observe(after,ready))
            call.assert_called_with("/usr/bin/open",str(observer.VIEWER))
            call.reset_mock(); self.assertIsNone(observe(after,ready));call.assert_not_called()
            marker.write_text(before);call.return_value=b""
            self.assertIn("not enabled",observe(after,ready));self.assertEqual(call.call_count,1)

    def test_only_camera_added_and_unknown_config_rejected(self):
        cfg = {"Kernel":{"Add":[{"BundlePath":"normal-radio"}]}, "DeviceProperties":{"Add":{"display":1}},
               "Misc":{"Boot":{"Timeout":5}}, "ACPI":{"Add":["normal-display"]}, "NVRAM":{"Add":{"keep":True}}}
        before = plistlib.dumps(cfg,sort_keys=False)
        with patch.object(undo,"NORMAL",sha256(before).hexdigest()):
            after = undo.candidate(before)
            result = plistlib.loads(after)
            driver = result["Kernel"]["Add"].pop()
            self.assertEqual((driver["BundlePath"],driver["MinKernel"],driver["MaxKernel"]),
                             (undo.BUNDLE,"24.6.0","24.6.0"))
            self.assertEqual(result["DeviceProperties"]["Add"].pop(undo.CIO2),{"orchard,front-scene-trial":b"\1"})
            self.assertEqual(result,cfg)
            with self.assertRaises(ValueError): undo.candidate(after)
            with tempfile.TemporaryDirectory() as d:
                root=Path(d); rescue=root/"rescue"; rescue.mkdir()
                (rescue/"config.plist").write_bytes(before)
                loaders={}
                for n in ("EFI/OC/OpenCore.efi","EFI/BOOT/bootx64.efi"):
                    f=root/n; f.parent.mkdir(parents=True); f.write_bytes(n.encode())
                    loaders[n]=sha256(n.encode()).hexdigest()
                pin={"after":undo.NORMAL,"loaders":loaders}
                f=root/"EFI/OC/config.plist"
                self.assertEqual(undo.state(root,rescue,pin),"missing")
                for data,status in ((before,"normal"),(after,"camera")):
                    f.write_bytes(data);self.assertEqual(undo.state(root,rescue,pin),status)
                f.write_bytes(b"independent update")
                with self.assertRaises(ValueError): undo.state(root,rescue,pin)
                f.write_bytes(after); (root/"EFI/OC/OpenCore.efi").write_bytes(b"changed")
                with self.assertRaises(ValueError): undo.state(root,rescue,pin)

    def test_observer_distinguishes_attachment_from_capture(self):
        pci={"IOObjectClass":"IOPCIDevice","pcidebug":"0:20:3","orchard,front-scene-trial":b"\1",
             "vendor-id":(0x8086).to_bytes(4,"little"),"device-id":(0x9d32).to_bytes(4,"little"),
             "IORegistryEntryChildren":[{"IOObjectClass":"OrchardFrontVideo","FrontSceneABI":1,
                "CFBundleIdentifier":"art.lazying.driver.OrchardFrontVideo"}]}
        self.assertIsNone(observer.front_scene([],False))
        attached = "attached; capture not tested"
        self.assertEqual(observer.front_scene([pci],True),attached)
        prefix = "art.lazying.driver.OrchardFrontVideo (1.0) "
        original = prefix+"73AB5213-A3DB-3931-8F28-66DDE59188FB"
        warm = prefix+"3B31F4E4-9879-3DA1-B5D3-3ADE2E6E1D24"
        self.assertIn("original",observer.scene_build([pci],original)["scene_build"])
        self.assertIn("unknown",observer.scene_build([pci],warm)["scene_build"])
        trial = deepcopy(pci)
        trial["IORegistryEntryChildren"][0].update(FrontSceneWarmup=3, FrontCaptureStatus="empty raw payload")
        self.assertEqual(observer.scene_build([trial],warm)["driver_status"],"empty raw payload")
        rear = prefix+"0EFA643C-8C92-3226-891F-C54C6B94619C"
        self.assertIn("unknown",observer.scene_build([trial],rear)["scene_build"])
        trial["IORegistryEntryChildren"][0]["RearIDStatus"]="idle"
        self.assertEqual(observer.scene_build([trial],rear)["rear_id"],"idle")
        video = prefix+"EF9F4FB6-88D6-3B60-B832-8ECC5CA1B730"
        self.assertIn("unknown",observer.scene_build([trial],video)["scene_build"])
        trial["IORegistryEntryChildren"][0].update(FrontBurstCount=4, FrontField="standard")
        self.assertEqual(observer.scene_build([trial],video)["front_field"],"standard")
        live=prefix+"4989D642-1E83-37B3-AF6D-7C3FF1922B4C"
        self.assertIn("unknown",observer.scene_build([trial],live)["scene_build"])
        trial["IORegistryEntryChildren"][0].update(FrontContinuousRate=24, FrontField="full")
        self.assertEqual(observer.scene_build([trial],live)["scene_build"],"continuous video trial")
        self.assertIn("unknown",observer.scene_build([trial],video)["scene_build"])
        native=prefix+"C14EA850-1C34-3AC5-942A-0D1E05895ACD"
        self.assertIn("unknown",observer.scene_build([trial],native)["scene_build"])
        trial["IORegistryEntryChildren"][0].update(FrontNativeField=True, FrontField="wide")
        self.assertEqual(observer.scene_build([trial],native)["scene_build"],"unbinned video trial")
        packed=prefix+"2A54B276-7D3B-3659-9E05-35F0C3D373B1"
        self.assertIn("unknown",observer.scene_build([trial],packed)["scene_build"])
        combo=deepcopy(trial)
        combo["IORegistryEntryChildren"][0].update(FrontPackedField=True,RearPatternStatus="idle")
        self.assertEqual(observer.scene_build([combo],packed)["rear_pattern"],"idle")
        self.assertIn("unknown",observer.scene_build([combo],native)["scene_build"])
        self.assertIn("unknown",observer.scene_build([combo],live)["scene_build"])
        self.assertIn("unknown",observer.scene_build([trial],live)["scene_build"])
        self.assertIn("unknown",observer.scene_build([trial],warm)["scene_build"])
        for line in (original,warm+"\n"+original,""):
            self.assertIn("unknown",observer.scene_build([trial],line)["scene_build"])
        for inp,loaded in (([],True),([pci],False),([pci,pci],True),([pci|{"pcidebug":"0:20:0"}],True),
                           ([pci|{"IORegistryEntryChildren":[]}],True)):
            self.assertNotEqual(observer.front_scene(inp,loaded),attached)
        invalid=deepcopy(pci);invalid["IORegistryEntryChildren"][0]["FrontSceneABI"]=True
        self.assertNotEqual(observer.front_scene([invalid],True),attached)

    def test_prepare_install_and_refuse_damaged_rescue(self):
        with tempfile.TemporaryDirectory() as tmp, ExitStack() as st:
            root=Path(tmp); esp=root/"disk"; usb=root/"usb"; kit=usb/"SB2"; installed=root/"ubuntu"
            pinpath=root/"private/normal-radio-verified/normal-radio-bounded.plist"
            pinpath.parent.mkdir(parents=True); installed.mkdir()
            orig=plistlib.dumps({"Kernel":{"Add":[]},"DeviceProperties":{"Add":{}},
                                 "Misc":{"Boot":{"Timeout":5}}},sort_keys=False)
            pinpath.write_bytes(orig)
            h=sha256(orig).hexdigest()
            st.enter_context(patch.object(undo,"NORMAL",h)); st.enter_context(patch.object(normal,"NORMAL",h))
            st.enter_context(patch.object(normal,"ROOT",root))
            scene=SimpleNamespace(slug="front-scene",shortcut=b"boot-test",profile=kit/"front-scene")
            st.enter_context(patch.object(normal,"SCENE",scene))
            oc=esp/"EFI/OC"; (oc/"Kexts").mkdir(parents=True)
            (esp/"EFI/BOOT").mkdir()
            loaders={}
            for n in ("EFI/OC/OpenCore.efi","EFI/BOOT/bootx64.efi"):
                (esp/n).write_bytes(n.encode());loaders[n]=sha256(n.encode()).hexdigest()
            cfg=oc/"config.plist";cfg.write_bytes(orig)
            bundle=scene.profile/"Kexts"/undo.BUNDLE;bundle.mkdir(parents=True)
            (bundle/"file").write_bytes(b"tested")
            (scene.profile/"OpenCore.efi").write_bytes((oc/"OpenCore.efi").read_bytes())
            (scene.profile/"config.plist").write_bytes(undo.candidate(orig))
            (usb/"front-scene.cfg").write_bytes(scene.shortcut)
            pin={"partuuid":"part","loaders":loaders,"after":h}
            (kit/"radio-rollback.json").write_text(json.dumps(pin))
            dev={"Content":"EFI","DiskUUID":"part","WritableVolume":False}
            for name,value in (("disk",dev),("mounted",dev),("verify_inputs",({}, {}, None, None)),
                               ("verify","TEAM"),("verify_release",None),
                               ("stage_scene",normal.inventory(scene.profile)),
                               ("validate_pair",{"no_additional_validation_errors":True})):
                st.enter_context(patch.object(normal,name,return_value=value))
            st.enter_context(patch.object(normal.subprocess,"check_output",side_effect=lambda args,**kw:
                "24G720" if args[0]=="sw_vers" else "* * TEAM "+normal.IDENTIFIER+" (1/1) Camera [activated enabled]"))
            st.enter_context(patch.object(normal.subprocess,"run"))
            normal.run(esp,usb,installed,False)
            self.assertEqual(cfg.read_bytes(),orig)
            self.assertFalse((oc/"Kexts"/undo.BUNDLE).exists())
            dev["WritableVolume"]=True
            shortcut=usb/"normal.cfg";shortcut.write_bytes(b"wrong")
            with self.assertRaisesRegex(ValueError,"Rescue readback"): normal.run(esp,usb,installed,True)
            self.assertEqual(cfg.read_bytes(),orig)
            self.assertFalse((oc/"Kexts"/undo.BUNDLE).exists())
            shortcut.write_bytes(normal.RESCUE_ENTRY)
            normal.run(esp,usb,installed,True)
            self.assertEqual(cfg.read_bytes(),undo.candidate(orig))
            self.assertEqual((oc/"Kexts"/undo.BUNDLE/"file").read_bytes(),b"tested")
            self.assertEqual(undo.state(esp,kit/"normal-rescue",pin),"camera")
