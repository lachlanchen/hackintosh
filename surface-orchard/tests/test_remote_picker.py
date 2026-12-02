from pathlib import Path
import plistlib
import sys
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from aperture_after_login import job
from kingston_mount_rule import TARGET,rule_for
from refresh_trial_timeout import pinned_configs


class RemotePickerTests(unittest.TestCase):
    def test_only_timeout_changes(self):
        base={"ACPI":{"Add":[{"Path":"SSDT-RMDGPU.aml","Enabled":True}]},"Kernel":{"Add":[]},
              "NVRAM":{"Add":{}},"DeviceProperties":{"Add":{"PciRoot(0x0)/Pci(0x2,0x0)":{
                  "disable-external-gpu":b"\1\0\0\0"}}},"Misc":{"Boot":{},"Security":{}}}
        old,new=map(plistlib.loads,pinned_configs(base))
        self.assertEqual(old["Misc"]["Boot"]["Timeout"],0)
        self.assertEqual(new["Misc"]["Boot"]["Timeout"],5)
        old["Misc"]["Boot"]["Timeout"]=5
        self.assertEqual(old,new)
        self.assertNotIn("Timeout",base["Misc"]["Boot"])

    def test_mount_rule_is_unique_and_append_only(self):
        uid="00000000-0000-4000-8000-000000000009"
        before=b"# prior configuration\nUUID=another none auto ro\n"
        key,rule,after=rule_for(before,uid)
        self.assertEqual(after,before+rule.encode()+b"\n")
        self.assertEqual(rule_for(after,uid)[2],after)
        for line in [key+" none msdos ro",f"LABEL=elsewhere {TARGET} msdos rw","LaBeL=UBUNTU none auto noauto",rule+"\n"+rule]:
            with self.assertRaises(ValueError):
                rule_for(before+line.encode()+b"\n",uid)
        cfg=job(Path("/example"),Path("/Volumes/Ubuntu"))
        self.assertTrue(cfg["RunAtLoad"])
        self.assertFalse(cfg.get("KeepAlive",False))
        self.assertNotIn("sudo",cfg["ProgramArguments"])
