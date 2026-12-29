import contextlib
import io
import plistlib
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import check_bluetooth as bt
import surface_bluetooth as hci


class BluetoothServiceTests(unittest.TestCase):
    def test_port_rejects_wrong_or_reenumerated_legacy_device(self):
        def sample(n, vendor=hci.LEGACY_VENDOR, *, compat=False):
            child = dict(IOObjectClass="IOUSBHostInterface", bInterfaceNumber=0, bConfigurationValue=1,
                         bInterfaceClass=224, bInterfaceSubClass=1, bInterfaceProtocol=1)
            common = hci.MATCH | hci.PROPERTIES | {"USB Product Name":hci.PRODUCT,
                                                   hci.MARKER:hci.PORT_MARKER, "kUSBCurrentConfiguration":1}
            host = common | dict(IOObjectClass="IOUSBHostDevice", IORegistryEntryID=n,
                                 IOServiceLegacyMatchingRegistryID=n+1,
                                 IORegistryEntryChildren=[child,child | {"bInterfaceNumber":1}])
            alias = common | dict(IOObjectClass="AppleUSBDevice", IORegistryEntryID=n+1,
                                  AppleUSBAlternateServiceRegistryID=n, kUSBProductString=hci.PRODUCT, idVendor=vendor)
            if compat:
                host.update({"idVendor":hci.LEGACY_VENDOR, "kUSBProductString":hci.PRODUCT})
                for view in (host, alias):
                    view.update({hci.MARKER:hci.HOST_MARKER, hci.ORIGINAL:0x1286})
            return [[dict(IOObjectClass="AppleUSB20XHCIPort", IORegistryEntryName="HS06",
                          UsbConnector=255,locationID=hci.PORT,IORegistryEntryChildren=[host])], [alias]]
        for initial, final, queries, rc in ((sample(3),sample(3),1,0), (sample(3),sample(5),1,77),
                                            (sample(3,compat=True),sample(3,compat=True),1,0),
                                            (sample(3,compat=True),sample(5,compat=True),1,77),
                                            (sample(3,0x1286,compat=True),[],0,77),
                                            (sample(3),sample(3,0x1286),1,77), (sample(3,0x1286),[],0,77)):
            with patch("check_airdrop.registry", side_effect=initial+final), \
                 patch("check_airdrop.powered_controller", return_value=23) as power, \
                 contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(bt.controller(),rc)
                self.assertEqual(power.call_count,queries)

    def test_transport_requires_one_apple_controller_and_boolean(self):
        hci = dict(IOObjectClass="IOBluetoothHCIController", CFBundleIdentifier="com.apple.iokit.IOBluetoothFamily",
                   BluetoothTransportConnected=True)
        with patch.object(bt,"registry") as read:
            for invalid in ([], [None], [hci,hci], [hci | {"CFBundleIdentifier":"other"}],
                            [hci | {"BluetoothTransportConnected":1}], [hci | {"BluetoothTransportConnected":False}]):
                read.return_value = invalid
                self.assertFalse(bt.hci_connected())
            read.return_value = [hci]
            self.assertTrue(bt.hci_connected())

    def test_usb_registry_does_not_prove_usb_selection(self):
        from contextlib import redirect_stdout
        from io import StringIO
        import json
        import check_airdrop as air

        for selection, power, result in (("PCIe","attrib_off",None), ("PCIe","attrib_on",None),
                                         ("USB","attrib_off",None), ("USB","attrib_on",9),
                                         ("sensitive","sensitive",None)):
            profile = {"controller_transport":selection, "controller_state":power, "name":"sensitive"}
            raw = json.dumps({"SPBluetoothDataType":[{"controller_properties":profile}]})
            with (patch.object(air,"bluetooth_identity",return_value=9) as identity,
                  patch.object(air,"system_profile",return_value=raw), redirect_stdout(StringIO()) as out):
                self.assertEqual(air.powered_controller(diagnostic=True),result)
                self.assertNotIn("sensitive",out.getvalue())
                if selection == "PCIe":
                    self.assertIn("PCIe",out.getvalue())
                identity.side_effect = [9,10]
                self.assertIsNone(air.powered_controller())

    def test_only_observed_internal_port_can_be_labeled(self):
        match=plistlib.loads(hci.payload())
        self.assertNotIn("CFBundleExecutable",match)
        identity,=match["IOKitPersonalities"].values()
        self.assertEqual(identity["IOProviderClass"],"IOUSBHostDevice")
        self.assertEqual(identity["IOProviderMergeProperties"],
                         {"USB Product Name":hci.HCI,hci.MARKER:"hs06-v1"})
        before={"IOObjectClass":"IOUSBHostDevice",**hci.MATCH,**identity["IOPropertyMatch"]}
        after=before | identity["IOProviderMergeProperties"]
        port=dict(IOObjectClass="AppleUSB20XHCIPort",IORegistryEntryName="HS06",
                  UsbConnector=255,locationID=hci.PORT,IORegistryEntryChildren=[before])
        self.assertEqual(hci.selection([port]),"original")
        self.assertEqual(hci.selection([port,port]),"ambiguous")
        for key in before:
            wrong=dict(port,IORegistryEntryChildren=[before | {key:None}])
            self.assertNotIn(hci.selection([wrong]),("original","selected"))
        changed=dict(port,IORegistryEntryChildren=[after])
        self.assertEqual(hci.selection([changed]),"selected")
        self.assertEqual(hci.selection([dict(changed,UsbConnector=0)]),"unconfirmed")
        for a,b,power,rc in ((changed,changed,None,77),(changed,changed,32,0),(port,changed,32,77)):
            with patch("check_airdrop.registry",side_effect=[[a],[b]]), \
                 patch("check_airdrop.powered_controller",return_value=power), \
                 contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(bt.controller(),rc)

    def test_usb_configuration_is_not_power(self):
        device = hci.MATCH | hci.PROPERTIES | {"IOObjectClass":"IOUSBHostDevice", "USB Product Name":hci.PRODUCT}
        port = dict(IOObjectClass="AppleUSB20XHCIPort", IORegistryEntryName="HS06",
                    UsbConnector=255, locationID=hci.PORT, IORegistryEntryChildren=[device])
        self.assertEqual(hci.interfaces([port]), "not published")
        child = dict(IOObjectClass="IOUSBHostInterface", bInterfaceNumber=0,
                     bConfigurationValue=1, bInterfaceClass=224, bInterfaceSubClass=1, bInterfaceProtocol=1)
        device.update(kUSBCurrentConfiguration=1, IORegistryEntryChildren=[child,child | {"bInterfaceNumber":1}])
        self.assertEqual(hci.interfaces([port]), "configuration 1, HCI and audio present")
        self.assertEqual(hci.interfaces([port,port]), "unconfirmed")
        for bad in ({"bInterfaceNumber":0}, {"bInterfaceNumber":True}, {"bConfigurationValue":2},
                    {"bInterfaceSubClass":None}, {"bInterfaceProtocol":True}, {"bInterfaceClass":255}):
            device["IORegistryEntryChildren"][1] = child | {"bInterfaceNumber":1} | bad
            self.assertEqual(hci.interfaces([port]), "unconfirmed")

    def test_no_other_efi_configuration_change(self):
        old={"Kernel":{"Add":[{"BundlePath":name,"Enabled":True}
                              for name in ("USBPorts.kext","BlueToolFixup.kext")]}}
        proposed=hci.extend(plistlib.dumps(old))
        self.assertRaises(ValueError,hci.extend,proposed)
        cfg=plistlib.loads(proposed)
        rule=cfg["Kernel"]["Add"].pop()
        self.assertEqual(cfg,old)
        self.assertEqual(rule["ExecutablePath"],"")
        self.assertEqual(rule["MinKernel"],"24.6.0")
        self.assertEqual(rule["MaxKernel"],"24.6.0")
        old["Kernel"]["Add"][1]["Enabled"]=False
        self.assertRaises(ValueError,hci.extend,plistlib.dumps(old))

    def test_service_fields_are_scoped(self):
        raw=("system/com.apple.bluetoothd = {\n\tstate = running\n\truns = 12\n"
             "\tpid = 9123\n\tlast exit code = 1\n\tchild = {\n\t\truns = 58\n\t}\n}")
        self.assertEqual(bt.parse(raw),bt.Service(12,9123,True,True))
        self.assertTrue(bt.parse(raw.replace("last exit code = 1","last terminating signal = Bus error: 10")).failed)
        self.assertFalse(bt.parse(raw.replace("last exit code = 1","last exit code = 0")).failed)
        self.assertEqual(bt.parse(raw.replace("running","waiting").replace("\tpid = 9123\n","")),
                         bt.Service(12,0,False,True))
        for field,bad in (("bluetoothd","other"),("runs = 12","runs = -1"),("runs = 12","runs = 0"),
                          ("pid = 9123","pid = 0"),("pid = 9123",""),("state = running",""),
                          ("runs = 12","runs = 12\n\truns = 12")):
            with self.assertRaises(ValueError):
                bt.parse(raw.replace(field,bad))

    def test_fusion_waits_for_the_combo_radio(self):
        sample=dict(boot_session="private-boot",compute_trial=None,marvell_bluetooth_usb=False,
                    fusion_trial="manual",station_video=True)
        service=b"system/com.apple.bluetoothd = {\n\tstate = running\n\truns = 3\n\tpid = 1234\n}"
        for phase,step,phrase in (("waiting","identify","waits for manual"),("manual","map-camera","all.cfg"),
                                  ("manual","start","waits for manual"),("stopped","","stopped"),
                                  ("manual","measure-clock","Do not repeat"),("manual","private-step","unconfirmed"),
                                  ("unconfirmed","","unconfirmed")):
            row=sample|dict(fusion_trial=phase,fusion_next=step)
            with patch.object(bt,"report",return_value=row),patch.object(bt,"run",return_value=service), \
                    contextlib.redirect_stdout(io.StringIO()) as stream:
                self.assertEqual(bt.observe(0),77)
            self.assertIn(phrase,stream.getvalue())
            for private in ("1234","private-","compute trial"):
                self.assertNotIn(private,stream.getvalue())
        with patch.object(bt,"report",side_effect=[sample|dict(fusion_next=step)
                for step in ("start","measure-clock")]),patch.object(bt,"run",return_value=service), \
                patch.object(bt.time,"sleep"),contextlib.redirect_stdout(io.StringIO()) as stream:
            self.assertEqual(bt.observe(30),77)
            self.assertIn("Cannot compare",stream.getvalue())

    def test_delta_and_privacy(self):
        start=("private-boot",None,True,bt.Service(11,9123,True,False))
        after=start[:3]+(bt.Service(13,9999,True,True),)
        cases=[(start,None,0),(start,start,0),(start,after,2),
               (start,("other",*after[1:]),77),
               (start,start[:3]+(bt.Service(11,9999,True,False),),77),
               (start,start[:3]+(bt.Service(10,9123,True,False),),77),
               (start,start[:3]+(bt.Service(12,9999,True,True),),77),
               (start,start[:2]+(False,start[3]),77)]
        for trial in ("physical-v2","capacity-v1","inventory-v1"):
            missing=(start[0],trial,False,start[3])
            cases.extend([(missing,None,77),(missing,missing,77),(missing,(*missing[:3],after[3]),2)])
        for first,last,expected in cases:
            with patch.object(bt,"sample",side_effect=[first,last]),patch.object(bt.time,"sleep") as wait, \
                    contextlib.redirect_stdout(io.StringIO()) as stream:
                self.assertEqual(bt.observe(45 if last else 0),expected)
                self.assertEqual(wait.call_count,int(bool(last)))
                self.assertNotIn("private-boot",stream.getvalue())
                self.assertNotIn("9123",stream.getvalue())
                self.assertEqual("compute trial" in stream.getvalue(),bool(first[1]))
        for seconds in (-1,True,121,0.5):
            with self.assertRaises(ValueError):
                bt.observe(seconds)
