import copy
from hashlib import sha256
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from stage_daily import fingerprint
import stage_work as work
import daily_features as daily
from test_daily_features import profile


class AutomaticWork(unittest.TestCase):
    def setUp(self):
        self.cfg,self.src=profile(True)
        rows=self.cfg["Kernel"]["Add"]
        while len(rows)<11:
            rows.append({"BundlePath":"other"+str(len(rows))+".kext"})
        rows.insert(11,dict(Arch="x86_64",Enabled=True,BundlePath=work.cover.PLUGIN,
                            ExecutablePath=work.cover.EXE,PlistPath=work.cover.INFO,
                            MinKernel="",MaxKernel=""))
        self.cfg["Misc"]["Boot"]["ShowPicker"]=True
        self.cfg["UEFI"]={"Quirks":{"RequestBootVarRouting":True}}
        self.data=plistlib.dumps(self.cfg,sort_keys=False)
        self.src.update({"config.plist":sha256(self.data).hexdigest()})
        for j in range(385-len(self.src)):
            self.src["other/"+str(j)]="pin"
        self.expected=copy.deepcopy(self.cfg)
        self.expected["Kernel"]["Add"][11].update(BundlePath=work.cover.BUNDLE,
                                                   MinKernel="24.6.0",MaxKernel="24.6.0")
        self.blob=plistlib.dumps(self.expected,sort_keys=False)
        self.files=self.src | {"config.plist":sha256(self.blob).hexdigest()} | {
            work.HID+"/"+k:v for k,v in work.SIGNED.items()}
        for obj,name,tree in ((work.native,"TREE",self.src),(work,"TREE",self.files)):
            p=patch.object(obj,name,fingerprint(tree))
            p.start()
            self.addCleanup(p.stop)

    def test_exact_driver_and_one_changed_existing_file(self):
        self.assertEqual(work.project(self.data,self.src),(self.files,self.blob))
        self.assertEqual(len(self.files),388)
        self.assertEqual(work.WORK.shortcut,b"if chainloader /SB2/work/OpenCore.efi; then\n  boot\nfi\n")
        self.assertEqual(self.src.keys()-self.files.keys(),set())
        self.assertEqual([p for p in self.src if self.src[p]!=self.files[p]],["config.plist"])
        self.assertEqual(self.cfg["DeviceProperties"],self.expected["DeviceProperties"])
        ref=(self.expected,self.files)
        self.assertTrue(all(daily.compare(ref,ref,usb=True).values()))
        for n in self.files.keys()-self.src.keys():
            mismatched=(self.expected,self.files|{n:"altered"})
            bad=daily.compare(ref,mismatched,usb=True)
            self.assertFalse(bad["Surface touch, input and serial dependencies"])
            self.assertFalse(bad["Full recorded configuration and payload"])

    def test_refuse_unreviewed_or_mixed_sources(self):
        self.assertRaises(ValueError,work.project,self.data+b" ",self.src)
        for name in self.src:
            self.assertRaises(ValueError,work.project,self.data,self.src|{name:"changed"})
        with patch.dict(work.SIGNED,{work.cover.EXE:"other"}):
            self.assertRaises(ValueError,work.project,self.data,self.src)
        self.cfg["DeviceProperties"]["Add"][daily.WLAN].clear()
        data=plistlib.dumps(self.cfg,sort_keys=False)
        altered=self.src|{"config.plist":sha256(data).hexdigest()}
        with patch.object(work.native,"TREE",fingerprint(altered)):
            self.assertRaises(ValueError,work.project,data,altered)

    def test_normal_rehearsal_cannot_fall_through_to_usb_publication(self):
        with (patch.object(work.cover,"checked_workspace",return_value=work.WORK.profile.parent),
              patch.object(work.cover,"checked_source"),
              patch.object(work.subprocess,"check_output",return_value=b"24G720"),
              patch.object(work,"rehearse_normal") as trial,
              patch.object(work,"prepare") as prepare,patch.object(work,"media") as media,
              patch.object(work,"add_profile") as publish):
            work.main("review-normal")
            trial.assert_called_once_with()
            prepare.assert_not_called()
            media.assert_not_called()
            publish.assert_not_called()

    def test_internal_profile_is_not_a_usb_profile(self):
        props=self.cfg["DeviceProperties"]["Add"][daily.WLAN]
        props[daily.NORMAL_START]=props.pop(daily.START)
        data=plistlib.dumps(self.cfg,sort_keys=False)
        src=self.src|{"config.plist":sha256(data).hexdigest()}|{"more/"+str(n):"pin" for n in range(16)}
        self.expected["DeviceProperties"]=self.cfg["DeviceProperties"]
        expected=plistlib.dumps(self.expected,sort_keys=False)
        new=src|{"config.plist":sha256(expected).hexdigest()}|{
            work.HID+"/"+k:v for k,v in work.SIGNED.items()}
        args=(401,fingerprint(src),fingerprint(new))
        self.assertEqual(work.guarded_copy(data,src,*args),(new,expected))
        self.assertRaises(ValueError,work.project,data,src)
        self.assertRaises(ValueError,work.guarded_copy,self.data,self.src,*args)
        self.assertRaises(ValueError,work.guarded_copy,data,src,401,args[1],work.TREE)
        self.assertRaises(ValueError,work.guarded_copy,data,src|{"more/7":"changed"},*args)

    def test_private_copy_rejects_links_and_unapproved_input(self):
        with tempfile.TemporaryDirectory() as d:
            folder=Path(d).resolve()
            (folder/"alias").symlink_to(folder)
            with patch.object(work,"inventory",return_value=self.files), \
                    patch.object(work.native,"check") as check:
                self.assertRaises(ValueError,work.verify,folder/"alias",self.files)
                self.assertRaises(ValueError,work.verify,folder,self.src)
                check.assert_not_called()


if __name__=="__main__":
    unittest.main()
