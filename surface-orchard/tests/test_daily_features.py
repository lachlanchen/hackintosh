from contextlib import redirect_stdout
from copy import deepcopy
from io import StringIO
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import daily_features as features
import orchard_setup


def profile(usb):
    names=list(features.NAMES if usb else features.NAMES.values())+[
        "BlueToolFixup.kext","USBPorts.kext","BigSurface.kext","RtWlanU.kext","RtWlanU1827.kext"]
    drivers=[dict(BundlePath=name,Enabled=True) for name in names]
    drivers.append(dict(BundlePath="BigSurface.kext/Contents/PlugIns/VoodooInput.kext",Enabled=True))
    cfg={
        "Kernel":{"Add":drivers,"Quirks":{"DisableIoMapper":True}},
        "DeviceProperties":{"Add":{
            features.WLAN:{(features.START if usb else features.NORMAL_START):b"\x0c"},
            features.CIO2:{"orchard,front-scene-trial":b"\1"},
            features.IGPU:{"disable-external-gpu":b"\1\0\0\0"}},"Delete":{}},
        "Misc":{"Boot":{"Timeout":5},"Security":{"AllowSetDefault":not usb}},
        "ACPI":{},"NVRAM":{},"UEFI":{},
    }
    return cfg,{"Kexts/"+d["BundlePath"]+"/Contents/Info.plist":"pin" for d in drivers}


class FeatureTests(unittest.TestCase):
    def test_both_layouts_pin_the_payload_and_all_feature_groups(self):
        for usb in (True,False):
            reference=profile(usb)
            def check(candidate):
                return features.compare(reference,candidate,usb=usb)
            self.assertTrue(all(check(reference).values()))
            for name in reference[1]:
                candidate=deepcopy(reference)
                candidate[1][name]="different"
                failed=[k for k,ok in check(candidate).items() if not ok]
                self.assertEqual(len(failed),2,name)
            for i in range(len(reference[0]["Kernel"]["Add"])):
                candidate=deepcopy(reference)
                candidate[0]["Kernel"]["Add"][i]["Enabled"]=1
                self.assertFalse(all(check(candidate).values()))
            for device in (features.IGPU, features.CIO2, features.WLAN):
                candidate=deepcopy(reference)
                del candidate[0]["DeviceProperties"]["Add"][device]
                self.assertFalse(all(check(candidate).values()))
            candidate=deepcopy(reference)
            candidate[0]["Misc"]["Boot"]["Timeout"]=0
            self.assertFalse(all(check(candidate).values()))

    def test_read_only_cli_requires_an_exact_reference_and_stable_candidate(self):
        data,files=profile(True)
        output=StringIO()
        with (patch.object(features,"snapshot",return_value=(data,files)),
              patch.object(features,"fingerprint",return_value=features.TREE) as pin,
              patch.object(features,"inventory",return_value=files) as after,
              redirect_stdout(output)):
            def run():
                return orchard_setup.main(["daily-base","--compare","example"])
            self.assertEqual(run(),0)
            after.return_value=files | {"extra":"unknown"}
            self.assertRaises(ValueError,run)
            pin.return_value="unknown"
            self.assertRaises(ValueError,run)
            data["DeviceProperties"]["Add"][features.WLAN][features.NORMAL_START]=b"\x0c"
            self.assertEqual(run(),77)
        self.assertNotIn("example",output.getvalue())

    def test_refuses_links_and_missing_configuration(self):
        with tempfile.TemporaryDirectory() as work:
            root=Path(work).resolve()
            self.assertRaises(ValueError,features.snapshot,root)
            cfg=root/"config.plist"
            cfg.write_bytes(plistlib.dumps(profile(False)[0]))
            before=cfg.read_bytes()
            self.assertEqual(features.snapshot(root)[0],profile(False)[0])
            (root/"linked").symlink_to(cfg)
            self.assertRaises(ValueError,features.snapshot,root)
            self.assertEqual(before,cfg.read_bytes())
