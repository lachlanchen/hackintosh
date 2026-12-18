from contextlib import redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_results as results
import orchard_setup


class FusionResults(unittest.TestCase):
    def setUp(self):
        tmp=tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.path=Path(tmp.name).resolve()/"result.json"
        self.enter=patch.object(results,"FILE",self.path)
        self.enter.start()
        self.addCleanup(self.enter.stop)
        self.row=dict(span=True,proof=True,mapper_check="private",layout_refusal="extension-unverified",
                      extension_kind=0x91,board="unrecognized-and-released",
                      generation="DO-NOT-SAVE",controller=321,network="DO-NOT-SAVE")

    def test_roundtrip_and_privacy(self):
        with redirect_stdout(StringIO()) as out, patch.object(results,"login_snapshot") as login, \
                patch.object(results,"registry") as registry,patch.object(results,"run") as helper:
            self.assertEqual(orchard_setup.main(["results"]),77)
            results.record(self.row,3,0x09000242)
            data=json.loads(self.path.read_bytes())
            self.assertEqual(self.path.stat().st_mode&0o777,0o600)
            self.assertNotIn("DO-NOT-SAVE",self.path.read_text())
            self.assertNotIn("controller",data)
            self.assertEqual(orchard_setup.main(["results"]),0)
            self.assertIn("NPDS, vendor NVIDIA, device zero",out.getvalue())
            self.assertIn("unsupported command, local command 0x0242 (channel region)",out.getvalue())
            results.record(self.row,2)
            self.assertIn("shared at startup",results.describe(json.loads(self.path.read_bytes())))
            registry.assert_not_called()
            login.assert_not_called()
            helper.assert_not_called()

    def test_invalid_evidence_never_replaces_previous(self):
        results.save(self.row,0)
        prior=self.path.read_bytes()
        for change in ({"proof":False},{"mapper_check":None},{"pmu_result":"fits"},
                       {"layout_refusal":"unknown"},{"extension_kind":0x95},{"extension_kind":True}):
            self.assertRaises(ValueError,results.save,self.row|change,3)
        self.assertRaises(ValueError,results.save,self.row,1,0x05000242)
        self.assertRaises(ValueError,results.save,self.row,3,0x0a000242)
        self.assertRaises(ValueError,results.save,self.row,3,0x07000028)
        with patch.object(results.os,"replace",side_effect=OSError),redirect_stdout(StringIO()) as messages:
            results.record(self.row,2)
            self.assertIn("Do not repeat",messages.getvalue())
        self.assertEqual(prior,self.path.read_bytes())
        self.path.chmod(0o644)
        self.assertRaises(ValueError,results.show)
        self.path.chmod(0o600)
        os.link(self.path,self.path.with_suffix(".link"))
        self.assertRaises(ValueError,results.show)

    def test_no_implicit_capture_or_stale_merge(self):
        with patch.object(results,"login_snapshot",return_value={}), \
             patch.object(results,"stopped_snapshot",side_effect=[self.row,self.row|{"controller":322}]):
            self.assertRaises(ValueError,results.show,True)
        self.assertFalse(self.path.exists())
        with patch.object(results,"login_snapshot",side_effect=[{},{"changed":True}]), \
             patch.object(results,"stopped_snapshot",return_value=self.row):
            self.assertRaises(ValueError,results.show,True)
        self.assertFalse(self.path.exists())

    def test_station_only_and_power_result(self):
        self.assertIn("skipped",results.save(dict(board="awaiting-inventory"),1))
        self.assertIn("PMU: insufficient",results.save(dict(board="layout-checked-and-released",
                      mapper_check="registered",pmu_result="insufficient"),0))
        self.assertRaises(ValueError,results.describe,json.loads(self.path.read_bytes())|{"extra":"raw"})
