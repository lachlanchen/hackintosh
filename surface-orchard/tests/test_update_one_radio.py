from contextlib import ExitStack, redirect_stdout
from io import StringIO
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import update_one_radio as update
from update_one_radio import one, lease, BIN


class OneRadioUpdate(unittest.TestCase):
    def setUp(self):
        self.stack=ExitStack()
        self.addCleanup(self.stack.close)
        enter=self.stack.enter_context
        root=Path(enter(tempfile.TemporaryDirectory())).resolve()
        self.usb=root/"usb"
        self.profile=self.usb/"SB2"/"one"
        self.profile.mkdir(parents=True)
        self.menu=self.usb/"one.cfg"
        self.menu.write_bytes(one.ONE.shortcut)
        self.loader=self.usb/"boot.efi"
        self.loader.write_bytes(b"loader")
        self.ident=((self.usb.stat().st_dev,"USB"),(0,"internal"))
        self.original={BIN:one.WIFI[BIN],"config.plist":"same"}
        self.updated=self.original | {BIN:one.STATION_BINARY}
        enter(redirect_stdout(StringIO()))
        enter(patch.object(lease.old,"detected_paths",return_value=(self.usb,root/"internal")))
        self.drive=enter(patch.object(lease.base,"mounted_identity",return_value=self.ident))
        self.verify=enter(patch.object(lease,"verify_inputs",return_value=(
            {},{self.loader:update.digest(self.loader)},None,None)))
        self.daily=enter(patch.object(update,"check_jobs",return_value=0))
        self.power=enter(patch.object(update,"report",return_value={"ac_power":True}))
        self.route=enter(patch.object(update,"route_present",return_value=True))
        self.switch=enter(patch.object(update,"switch_radio"))
        self.profile_check=enter(patch.object(one,"check"))

    def test_only_check_known_installed_trees(self):
        with (patch.object(one,"TREE",lease.base.fingerprint(self.original)),
              patch.object(one,"STATION_TREE",lease.base.fingerprint(self.updated)),
              patch.object(lease,"inventory",return_value=self.original) as files,
              patch.object(one,"validate") as validate):
            one.check_installed(self.profile,self.original)
            files.return_value=self.updated | {"config.plist":"other"}
            self.assertRaises(ValueError,one.check_installed,self.profile,self.original)
            files.return_value=self.updated
            link=self.usb/"alias"
            link.symlink_to(self.profile)
            self.assertRaises(ValueError,one.check_installed,link,self.original)
            self.assertEqual(files.call_count,2)
            validate.assert_not_called()
            one.check_installed(self.profile,self.original)
            validate.assert_called_once_with(self.profile,self.updated)

    def test_only_change_the_exact_one_station_binary(self):
        with (patch.object(one,"TREE",lease.base.fingerprint(self.original)),
              patch.object(one,"STATION_TREE",lease.base.fingerprint(self.updated))):
            self.assertEqual(one.station_files(self.original),self.updated)
            for row in (self.updated,{},self.original | {"config.plist":"other"}):
                self.assertRaises(ValueError,one.station_files,row)
        for rollback in (False,True):
            before,after,src,backup=(self.updated,self.original,update.ORIGINAL,update.UPDATED) if rollback else (
                self.original,self.updated,update.UPDATED,update.ORIGINAL)
            update.on_media(self.original,self.updated,rollback)
            self.assertEqual(self.switch.call_args.args[:4],(self.profile,src/BIN,before,after[BIN]))
            self.assertEqual(self.switch.call_args.kwargs,{"backup":backup/BIN})
            self.assertEqual(self.profile_check.call_args.args,(self.profile,after))
        self.assertEqual(self.verify.call_count,4)

    def test_stop_before_swap(self):
        def refused():
            self.assertRaises(ValueError,update.on_media,self.original,self.updated,False)
            self.switch.assert_not_called()
        self.daily.return_value=77
        refused()
        self.daily.return_value=0
        self.power.return_value={}
        refused()
        self.power.return_value={"ac_power":True}
        self.route.return_value=False
        refused()
        self.route.return_value=True
        self.drive.side_effect=[self.ident,((self.ident[0][0],"other"),self.ident[1])]
        refused()
        self.drive.side_effect=None
        self.menu.write_bytes(one.ONE.shortcut.replace(b"default=0",b"default=1"))
        refused()
        self.menu.write_bytes(one.ONE.shortcut)
        self.assertRaises(ValueError,update.on_media,self.original,self.updated | {"other":"new"},False)
        self.loader.write_bytes(b"other")
        refused()

    def test_recheck_inside_swap_and_after_readback(self):
        def replace_medium(*args,**kwargs):
            self.menu.write_bytes(b"other")
            args[4]()
        self.switch.side_effect=replace_medium
        self.assertRaises(ValueError,update.on_media,self.original,self.updated,False)
        self.switch.assert_called_once()
        self.verify.assert_called_once()
