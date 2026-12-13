from contextlib import ExitStack
import hashlib
import json
from pathlib import Path
import plistlib
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/"tools"))
import normal_camera_warmup as normal
import update_front_scene as update


class BootFieldTests(unittest.TestCase):
    def test_job_is_single_run_with_no_camera_app_or_user_path(self):
        cfg=plistlib.loads((ROOT/"camera"/normal.FIELD_JOB.name).read_bytes())
        self.assertEqual(cfg,{"RunAtLoad":True, "Label":normal.FIELD_LABEL,
            "ProgramArguments":["/bin/sh",str(normal.FIELD_DIR/"start-standard.sh")]})

    def test_script_accepts_just_one_matching_stream_build(self):
        script=(ROOT/"camera/start-standard.sh").read_text()
        with tempfile.TemporaryDirectory() as folder:
            field=Path(folder)/"front-field"
            field.write_text('#!/bin/sh\nif [ "$#" = 0 ]; then echo "$MODE"; else echo "set:$*"; fi\n')
            field.chmod(0o700)
            script=script.replace(str(normal.FIELD_DIR/"front-field"),str(field))
            script=script.replace("/bin/sleep",":")
            script=script.replace("/usr/bin/sw_vers -buildVersion",'echo "$BUILD"')
            script=script.replace("/usr/bin/kmutil showloaded --list-only",'''printf "%s\\n" "$LOADED"''')
            def simulate(row,build="24G720",mode="full"):
                return subprocess.run(["/bin/sh","-c",script],text=True,capture_output=True,
                                      env={"BUILD":build,"LOADED":row,"MODE":mode},timeout=5)
            row="86 0 addr 1 1 art.lazying.driver.OrchardFrontVideo (0.1.0) 4989D642-1E83-37B3-AF6D-7C3FF1922B4C"
            self.assertEqual(simulate(row).stdout,"set:standard\n")
            self.assertEqual(simulate(row,mode="wide").stdout,"set:standard\n")
            for r in [simulate(row,mode="standard"),simulate(row,build="24G999"),
                      simulate(row.replace("4989D642","C14EA850")),simulate(""),simulate(row+"\n"+row)]:
                self.assertEqual((r.returncode,r.stdout),(0,""))
            self.assertNotEqual(simulate(row,mode="unknown").returncode,0)

    def test_late_startup_only_retries_absence_not_writes(self):
        script=(ROOT/"camera/start-standard.sh").read_text()
        script=script.replace("/usr/bin/sw_vers -buildVersion","echo 24G720")
        script=script.replace("/bin/sleep",":")
        with tempfile.TemporaryDirectory() as folder:
            root=Path(folder)
            field=root/"field"
            field.write_text("""#!/bin/sh
if [ "$#" = 1 ]; then
    echo "$1" >>writes
    exit "$WRITE"
fi
echo read >>reads
if [ "$(/usr/bin/wc -l <reads)" -le "$LATE" ]; then exit "$ERROR"; fi
echo full
""")
            field.chmod(0o700)
            script=script.replace(str(normal.FIELD_DIR/"front-field"),str(field))
            script=script.replace("/usr/bin/kmutil showloaded --list-only", """{
                echo load >>polls
                if [ "$(/usr/bin/wc -l <polls)" -ge 2 ]; then
                    echo "86 0 addr 1 1 art.lazying.driver.OrchardFrontVideo (0.1.0) 4989D642-1E83-37B3-AF6D-7C3FF1922B4C"
                fi
            }""")
            def simulate(late,error=77,write=0):
                for name in ("polls","reads","writes"):
                    (root/name).write_text("")
                result=subprocess.run(["/bin/sh","-c",script],cwd=root,timeout=3,
                    env={"LATE":str(late),"ERROR":str(error),"WRITE":str(write)})
                self.assertEqual(len((root/"polls").read_text().splitlines()),2)
                return result.returncode,len((root/"reads").read_text().splitlines()),(root/"writes").read_text()
            self.assertEqual(simulate(3),(0,4,"standard\n"))
            self.assertEqual(simulate(4),(1,4,""))
            self.assertEqual(simulate(2,error=1),(1,1,""))
            self.assertEqual(simulate(0,write=5),(5,1,"standard\n"))

    def test_previous_capture_required_on_exact_driver_and_field(self):
        camera={"front_scene":normal.SCENE_ATTACHED,"scene_build":"continuous video trial",
                "driver_status":"stream stopped","front_field":"standard"}
        report={"front_camera_trial":camera,"legacy_camera_kext_loaded":False,
                "ac_power":True,"macos_build":"24G720"}
        self.assertTrue(normal.confirmed_stream(report))
        for key in report:
            self.assertFalse(normal.confirmed_stream(report|{key:None}))
        for change in ({"scene_build":"unbinned video trial"},{"front_field":"full"},
                       {"driver_status":"streaming"},{"driver_status":"stream descriptor fault"}):
            self.assertFalse(normal.confirmed_stream(report|{"front_camera_trial":camera|change}))


    def test_only_dual_with_fallback_radio_can_qualify(self):
        camera = dict(front_scene=normal.SCENE_ATTACHED, scene_build=normal.DUAL_VIDEO,
                      front_field="full", driver_status="stream stopped", rear_capture="stream stopped")
        data = dict(front_camera_trial=camera, macos_build="24G720", legacy_camera_kext_loaded=False,
                    ac_power=True, intel_accelerator_attached=True, marvell_build="normal-count-only",
                    marvell_controller_attached=True, marvell_interface_published=True, marvell_bluetooth_usb=True,
                    touch_agent_running=True, orchard_menu_running=True)
        self.assertTrue(normal.confirmed_dual(data))
        for key in data:
            self.assertFalse(normal.confirmed_dual(data | {key: None}))
        for key in camera:
            self.assertFalse(normal.confirmed_dual(data | dict(front_camera_trial=camera | {key: None})))
        for driver in ("native-attach-blocked","native-binding-trial","scan-list-trial"):
            self.assertFalse(normal.confirmed_dual(data | dict(marvell_build=driver)))
        for change in (dict(rear_capture="idle"),dict(driver_status="streaming"),dict(infrared_id="idle")):
            self.assertFalse(normal.confirmed_dual(data | dict(front_camera_trial=camera | change)))


class PromotionTests(unittest.TestCase):
    def setUp(self):
        self.stack=ExitStack()
        self.addCleanup(self.stack.close)
        self.folder=Path(self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.esp=self.folder/"esp"
        self.usb=self.folder/"usb"
        self.root=self.esp/"EFI/OC"
        (self.usb/"SB2").mkdir(parents=True)
        (self.usb/"SB2/radio-rollback.json").write_text(json.dumps({"partuuid":"fixture"}))
        self.exe=self.root/normal.KEY
        self.exe.parent.mkdir(parents=True)
        (self.root/"config.plist").write_bytes(b"config")
        self.original=self.folder/"baseline"
        for folder,version in ((self.original/normal.PREFIX,"original"),
                               (self.folder/"build/front-warmup"/normal.BUNDLE,"settled"),
                               (self.folder/"build/front-verified-live"/normal.BUNDLE,"live"),
                               (self.folder/"video"/normal.PREFIX,"dual"),
                               (self.root/normal.PREFIX,"settled")):
            (folder/normal.EXE).parent.mkdir(parents=True,exist_ok=True)
            (folder/normal.EXE).write_bytes(version.encode())
            (folder/"plist").write_bytes(b"a")
            (folder/"signature").write_bytes(b"b")
        for name in ("ORIGINAL","SETTLED","LIVE"):
            self.stack.enter_context(patch.object(normal,name,hashlib.sha256(name.lower().encode()).hexdigest()))
        self.stack.enter_context(patch.object(normal,"ROOT",self.folder))
        self.stack.enter_context(patch.object(normal,"DUAL",type("Trial",(),{"profile":self.folder/"video"})))
        self.stack.enter_context(patch.object(normal,"DUAL_SHA",hashlib.sha256(b"dual").hexdigest()))
        self.stack.enter_context(patch.object(normal,"SCENE",type("Profile",(),{"profile":self.original})))
        for name,value in (("disk",{"Content":"EFI","DiskUUID":"fixture","WritableVolume":True}),
                           ("mounted",None),("signature",None),("verify_field_setup",None),
                           ("verify_stream_release",None),("verify_inputs",({}, {}, None, None)),
                           ("state","camera"),("checked_state",update.NATIVE),("report",{}),
                           ("confirmed_stream",True)):
            self.stack.enter_context(patch.object(normal,name,return_value=value))
        self.stack.enter_context(patch.object(normal.subprocess,"check_output",return_value="24G720"))
        self.stack.enter_context(patch.object(normal.subprocess,"run"))

    def perform(self,action):
        normal.run(action,self.esp,self.usb,self.folder/"installed")

    def test_dual_promotion_and_strict_restore(self):
        def promote():
            normal.run("dual", self.esp, self.usb, self.folder/"installed", confirmed_devices=True)
        with self.assertRaises(ValueError):
            promote()
        self.perform("stream")
        before = normal.inventory(self.root)
        with self.assertRaises(ValueError):
            self.perform("dual")
        with patch.object(normal, "verify_dual", side_effect=ValueError("not qualified")) as verify:
            with self.assertRaisesRegex(ValueError, "not qualified"):
                promote()
            self.assertEqual(normal.inventory(self.root), before)
            verify.side_effect = None
            def signature(bundle):
                if bundle == self.root/normal.PREFIX and self.exe.read_bytes() == b"dual":
                    raise ValueError("bad dual signature")
            normal.signature.side_effect = signature
            with self.assertRaisesRegex(ValueError, "bad dual signature"):
                promote()
            self.assertEqual(normal.inventory(self.root), before)
            normal.signature.side_effect = None
            promote()
            self.assertEqual(normal.inventory(self.root), before | {normal.KEY:normal.DUAL_SHA})
            for action in ("install", "rollback", "stream", "restore-warmup"):
                with self.assertRaises(ValueError):
                    self.perform(action)
            self.perform("restore-front")
            self.assertEqual(normal.inventory(self.root), before)

    def test_install_restore_and_no_downgrade_by_accident(self):
        self.perform("stream")
        self.assertEqual(self.exe.read_bytes(),b"live")
        self.perform("stream")
        with self.assertRaises(ValueError):
            self.perform("install")
        with self.assertRaises(ValueError):
            self.perform("rollback")
        self.perform("restore-warmup")
        self.assertEqual(self.exe.read_bytes(),b"settled")
        self.assertEqual((self.root/"config.plist").read_bytes(),b"config")

    def test_bad_readback_rolls_back(self):
        def check(bundle):
            if bundle==self.root/normal.PREFIX and self.exe.read_bytes()==b"live":
                raise ValueError("bad signature")
        normal.signature.side_effect=check
        with self.assertRaisesRegex(ValueError,"bad signature"):
            self.perform("stream")
        self.assertEqual(self.exe.read_bytes(),b"settled")

    def test_refuse_unverified_boot_or_replacement(self):
        normal.verify_field_setup.side_effect=ValueError("missing selector")
        with self.assertRaisesRegex(ValueError,"missing selector"):
            self.perform("stream")
        normal.verify_field_setup.side_effect=None
        normal.checked_state.side_effect=[update.NATIVE,update.ORIGINAL]
        with self.assertRaisesRegex(ValueError,"recovery changed"):
            self.perform("stream")
        normal.checked_state.side_effect=None
        (self.folder/"build/front-verified-live"/normal.BUNDLE/normal.EXE).write_bytes(b"untested")
        with self.assertRaisesRegex(ValueError,"source bundle"):
            self.perform("stream")
        self.assertEqual(self.exe.read_bytes(),b"settled")
