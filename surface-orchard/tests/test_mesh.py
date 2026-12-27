from copy import deepcopy
from hashlib import sha256
from pathlib import Path
import plistlib
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import stage_mesh as mesh
import stage_daily
import stage_wireless


class MeshProfile(unittest.TestCase):
    def setUp(self):
        self.rows = [dict(BundlePath="BlueToolFixup.kext", Enabled=True, Comment="V2.6.9"),
                     dict(BundlePath="USBPorts.kext", Enabled=True)]
        drivers = [dict(Path=name, LoadEarly=True, Enabled=True, Arguments="")
                   for name in (mesh.VARIABLE, "OpenRuntime.efi")]
        self.nvram = {"Add": {mesh.APPLE: {"boot-args": "retained"}}, "Delete": {},
                      "WriteFlash": False, "LegacyOverwrite": False, "LegacySchema": {}}
        self.cfg = {"Misc": {"Boot": {"ShowPicker": True,"Timeout": 5}},
                    "Kernel": {"Add": self.rows, "Force": []}, "NVRAM": self.nvram,
                    "UEFI": {"Drivers": drivers, "Quirks": {"ForceOcWriteFlash":False,
                                                            "RequestBootVarRouting": True}}}

    def test_only_selection_and_volatile_argument_change(self):
        expected = deepcopy(self.cfg)
        expected["Kernel"]["Add"][0]["Enabled"] = False
        expected["NVRAM"]["Add"][mesh.APPLE]["boot-args"] = "retained bt-transport-override=0"
        self.assertEqual(plistlib.loads(mesh.config(plistlib.dumps(self.cfg))), expected)
        self.assertEqual(mesh.MESH.shortcut, b"if chainloader /SB2/mesh/OpenCore.efi; then\n  boot\nfi\n")
        self.assertEqual(stage_wireless.desktop("mesh.cfg"), (mesh.MESH, mesh.check))
        self.assertEqual(stage_daily.direct_profiles()["mesh"], (mesh.MESH, mesh.TREE, mesh.check))
        self.assertEqual(mesh.defaults.MESH_MENU, mesh.review.HELPERS["OrchardWiFi"])

    def test_refuse_flash_or_ambiguous_controls(self):
        for section, override in (
            (self.nvram, {"WriteFlash":True}), (self.nvram, {"Delete":{mesh.APPLE:["boot-args"]}}),
            (self.nvram, {"LegacyOverwrite":True}), (self.cfg["UEFI"]["Quirks"], {"ForceOcWriteFlash":True}),
            (self.cfg["UEFI"], {"Drivers":[]}), (self.cfg["Kernel"], {"Add":self.rows*2}),
            (self.cfg["Kernel"], {"Force":[self.rows[0]]}),
            (self.nvram["Add"][mesh.APPLE], {"boot-args":"bt-transport-override=1"}),
            (self.nvram["Add"][mesh.APPLE], {"boot-args":"dart=0"})):
            with patch.dict(section, override):
                self.assertRaises(ValueError, mesh.config, plistlib.dumps(self.cfg))

    def test_exact_three_file_delta(self):
        raw = plistlib.dumps(self.cfg)
        base = {str(i):"pin" for i in range(388)}
        base.update({mesh.review.WIFI_BIN:mesh.review.RELAY_BINARY, mesh.GPU_BIN:mesh.review.POWER_STATE[1],
                     "config.plist":sha256(raw).hexdigest()})
        with patch.object(mesh.review,"RELAY_TREE",mesh.fingerprint(base)):
            projection = mesh.review.projection(base, mesh.review.STATION_DIGEST)
            data = mesh.config(raw)
            expected = projection | {"config.plist":sha256(data).hexdigest()}
            with patch.object(mesh.review,"PROJECTION",mesh.fingerprint(projection)), \
                    patch.object(mesh,"TREE",mesh.fingerprint(expected)):
                self.assertEqual(mesh.project(base,raw),(expected,data))
                self.assertRaises(ValueError,mesh.project,base,raw+b" ")
                self.assertRaises(ValueError,mesh.project,base | {"0":"changed"},raw)
