import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import sys

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import publish_aperture_linux as media
from prepare_aperture_linux import usb_fingerprint as mac_fingerprint
from orchard_postboot import aperture_state


class HandoffTests(unittest.TestCase):
    def test_linux_media_selection(self):
        part = dict(path="/dev/sdz1",type="part",fstype="vfat",uuid="AAAA-BBBB",size=80,ro=0)
        drive = dict(type="disk",tran="usb",rm=True,ro=False,size=100,model="DataTraveler 3.0",children=[part])
        spec = dict(disk_size=100,partition_size=80)
        self.assertEqual(media.select([drive],spec), part)
        for rows in ([drive,drive], [drive|{"rm":False}], [drive|{"tran":"sata"}], [drive|{"size":80}],
                     [drive|{"children":[part|{"ro":True}]}]):
            with self.assertRaises(ValueError):
                media.select(rows,spec)

    def test_both_os_bind_same_usb_not_merely_same_model(self):
        n = {"IOObjectClass":"IOUSBHostDevice","IORegistryEntryID":77, "USB Product Name":"DataTraveler 3.0","idVendor":0x951,
             "idProduct":0x1666,"USB Serial Number":"test only", "IORegistryEntryChildren":[
                 {"IOObjectClass":"IOMedia","BSD Name":"disk2s1"}]}
        m = mac_fingerprint([n,n,n|{"IOObjectClass":"IOUSBHostInterface","IORegistryEntryID":78}],"disk2s1")
        with self.assertRaises(ValueError):
            mac_fingerprint([n],"disk3")
        with tempfile.TemporaryDirectory() as tmp:
            dev = Path(tmp)
            part = dev/"scsi/block/sdz/sdz1"
            part.mkdir(parents=True)
            for k,v in (("idVendor","0951"),("idProduct","1666"),("serial","test only")):
                (dev/k).write_text(v+"\n")
            self.assertEqual(media.usb_fingerprint(part),m)
            (dev/"serial").write_text("different")
            self.assertNotEqual(media.usb_fingerprint(part),m)

    def test_delta_install_refuses_damage_or_conflicts_and_preserves_default(self):
        with tempfile.TemporaryDirectory() as tmp, patch("publish_aperture_linux.os.sync",create=True):
            root,pkg = Path(tmp)/"usb",Path(tmp)/"kit"
            def put(path,value):
                path.parent.mkdir(parents=True,exist_ok=True); path.write_bytes(value)
            for k in media.PROTECTED:
                put(root/k,b"do not touch")
            passive = root/"SB2/gpu-visibility"
            put(passive/"OpenCore.efi",b"loader"); put(passive/"config.plist",b"baseline")
            for k in media.DELTA:
                put(pkg/"delta"/k,b"candidate")
            spec = {"delta":media.inventory(pkg/"delta"), "passive":media.inventory(passive),
                    "pins":{"orchard.cfg":hashlib.sha256(b"do not touch").hexdigest()}}
            def install():
                return media.publish(root,pkg,spec,lambda:None)
            entry = root/"aperture.cfg"
            put(entry,b"unrelated")
            with self.assertRaises(ValueError): install()
            self.assertEqual(entry.read_bytes(),b"unrelated"); entry.unlink()
            put(root/"orchard.cfg",b"changed")
            with self.assertRaises(ValueError): install()
            put(root/"orchard.cfg",b"do not touch")
            self.assertEqual(install(),4)
            self.assertEqual(entry.read_bytes(),media.ENTRY)
            self.assertEqual(install(),4)
            self.assertTrue(all((root/k).read_bytes()==b"do not touch" for k in media.PROTECTED))
            put(root/"SB2/gp106-aperture/config.plist",b"not ours")
            with self.assertRaises(ValueError): install()

    def test_observer_requires_endpoint_read_and_restore(self):
        addr = b"0000:02:00.0"
        dev = {"IOObjectClass":"IOPCIDevice","pcidebug":"2:0:0","orchard,gp106-aperture-trial":b"\1"}
        for k,v in (("vendor-id",0x10de),("device-id",0x1c20),("subsystem-vendor-id",0x1414),("subsystem-id",0x24)):
            dev[k] = v.to_bytes(4,"little")
        probe = {"IOObjectClass":"OrchardGP106Aperture","OrchardApertureState":"GP106-identified",
                 "OrchardPCICommand":0,"OrchardPCIDState":0,"OrchardBoot0":0x136000a1,
                 "OrchardDecodeEnableIssued":True,"OrchardDecodeRestored":True}
        def checked(q, endpoint=dev):
            return aperture_state([endpoint | {"IORegistryEntryChildren":[q]}],addr)["silicon_verified"]
        self.assertTrue(checked(probe))
        self.assertTrue(checked(probe|{"OrchardPCICommand":2,"OrchardDecodeEnableIssued":False,
                                      "OrchardDecodeRestored":False}))
        for k,v in (("OrchardPCIDState",False),("OrchardBoot0",0xffffffff),("OrchardDecodeRestored",False),
                    ("OrchardApertureState","restore-not-confirmed"),("OrchardPCICommand",False)):
            self.assertFalse(checked(probe|{k:v}))
        self.assertFalse(checked(probe,dev|{"subsystem-id":b""}))
