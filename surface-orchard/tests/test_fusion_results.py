from contextlib import redirect_stdout
from io import StringIO
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_results as results
import orchard_setup
import trial_fusion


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

    def test_physical_proof_boundary_and_step_banks(self):
        proof=self.row|dict(extension_kind=0x9c,layout_refusal="extension-device")
        text=results.save(proof,3,0x09000243)
        self.assertIn("independent reset configuration",text)
        for reason in ("extension-chain","extension-version-match"):
            step=proof|dict(step=True,layout_refusal=reason)
            self.assertIn("step.cfg",results.save(step,0))
            self.assertRaises(ValueError,results.save,step|{"step":False},0)
            self.assertRaises(ValueError,results.save,step|{"extension_kind":0x91},0)

    def test_bridge_conflict_and_antenna_boundary(self):
        row=self.row|dict(step=True,extension_kind=0x9c,layout_refusal="extension-chain")
        self.assertIn("RF antenna",results.save(row,3,0x09000020))
        row.update(bridge=True,layout_refusal="extension-version-match",extension_review=0x1a94)
        text=results.save(row,0)
        self.assertIn("Conflicting E0: category 0x94, different device ID",text)
        self.assertIn("BIOS comparison: matches",text)
        for invalid in (0x94,0x1a93,0x1894,0x1ba2|0x2000,0x1b80,0x189c,True,None):
            self.assertRaises(ValueError,results.save,row|{"extension_review":invalid},0)
        self.assertRaises(ValueError,results.save,row|{"bridge":False},0)
        self.assertRaises(ValueError,results.save,row|{"layout_refusal":"extension-chain"},0)
        row.update(layout_refusal="falcon-table",extension_review=0xa94)
        self.assertIn("BIOS comparison: differs",results.save(row,0))

    def test_one_reports_partial_words_and_rejects_mixed_evidence(self):
        row=dict(self.row,step=True,bridge=True,dock=True,one=True,initial_roles=2,
                 layout_refusal="extension-version-match",extension_kind=0x9c,extension_review=0x1b90)
        self.assertRaises(ValueError,results.save,row,1)
        good=dict(row,footprint=(0x10000003,0x1c60,None,0x11c20),trailer=(0x30002,0,0x40040004))
        text=results.save(good,1)
        for note in ("one.cfg","tables tail 3 B","Observed 4/4 blocks","Estimate only","BIT i product 1c20 (primary)"):
            self.assertIn(note,text)
        for info,match in ((0,"unavailable"),(0x11c60,"(E0)"),(0x12345,"(neither)")):
            self.assertIn(match,results.save(dict(good,footprint=good["footprint"][:3]+(info,)),1))
        for info in (True,None,0x1c20,-1,0x20000):
            self.assertRaises(ValueError,results.save,dict(good,footprint=good["footprint"][:3]+(info,)),1)
        for flags,product,geometry in ((0x10000001,0x1c20,None),(0x10000001,True,None),
                (0x10000001,0,None),(0x20000000,1,None),(0x11000000,1,None),
                (0x10000040,1,None),(0x12000000,1,None),(0x10000000,1,0x50040004)):
            self.assertRaises(ValueError,results.save,dict(good,footprint=(flags,product,geometry,0)),1)
        for value in (0x10000000,0x20000000,0x50040004):
            blocked=dict(row,footprint=(0x12800100,0x1c60,value,0))
            message=results.save(blocked,1)
            self.assertIn("destination alignment rejected",message)
            self.assertNotIn("Estimate only",message)
            self.assertRaises(ValueError,results.save,dict(blocked,one=False),1)
        for invalid in (0,None,True,-1,0x50040000,0x50040004|512,0x40040004):
            self.assertRaises(ValueError,results.save,dict(row,footprint=(0x12800100,0x1c60,invalid,0)),1)

    def test_dock_sizes_do_not_promote_unrecognized_image(self):
        row=self.row|dict(step=True,bridge=True,dock=True,initial_roles=2,layout_refusal="extension-version-match",
                          extension_kind=0x9c,extension_review=0x1b90,trailer=(0x30002,0,0x40040004))
        text=results.save(row,1)
        self.assertIn("dock.cfg",text)
        self.assertIn("shared at startup, distinct after readback",text)
        self.assertIn("Estimate only: 3/2",text)
        self.assertIn("No firmware initialization",text)
        self.assertIn("PMU insufficient",results.save(row|{"trailer":(0x30002,0x50004,0x30040004)},1))
        self.assertRaises(ValueError,results.save,row,2)
        for fault in (dict(dock=False),dict(extension_review=0x1a94),dict(pmu_result="fits"),
                      dict(initial_roles=None),dict(initial_roles=True),dict(initial_roles=0),
                      dict(trailer=(0x30002,False,0x40040004)),dict(trailer=(0x30002,0,0x30040004)),
                      dict(trailer=(0x30002,0x20002,0x40040004)),dict(trailer=(0x30002,0))):
            self.assertRaises(ValueError,results.save,row|fault,1)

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

    def test_layout_prefix_survives_reboot_but_only_on_a_checked_board(self):
        row = dict(board="layout-checked-and-released", mapper_check="private",
                   pmu_result="fits", layout=(0x86066200, 3, True), proof=True)
        results.save(row, 0)
        saved = json.loads(self.path.read_bytes())
        text = results.describe(saved)
        self.assertIn("agrees with", text)
        self.assertIn("PRE_OS present: True", text)
        self.assertNotIn("agrees with", results.describe(saved | {"layout": [1, 1, False]}))
        for layout in (None, {}, [0, 1, False], [True, 1, False], [3, 9, True],
                       [1, True, False], [1, 1, 1], [1, 1, False, "not a summary"]):
            self.assertRaises(ValueError, results.save, row | {"layout": layout}, 1)
        self.assertRaises(ValueError, results.save, self.row | {"layout": row["layout"]}, 3)
        self.assertEqual(saved, json.loads(self.path.read_bytes()))

    def test_failed_proof_start_stops_before_registry_only_capture(self):
        for error in (ValueError(), subprocess.TimeoutExpired("trial", 90), KeyboardInterrupt()):
            with patch.object(trial_fusion, "_submit", side_effect=error) as submit, \
                    patch.object(trial_fusion, "stopped", side_effect=[False, True]) as stop, \
                    patch.object(results, "capture_stopped", side_effect=ValueError) as capture:
                with self.assertRaises(type(error)):
                    trial_fusion.start_proof(["never-run"], {}, self.row)
                submit.assert_called_once_with("start", ["never-run"], {}, self.row, True)
                self.assertEqual(stop.call_args_list[-1].kwargs, {"record": True})
                capture.assert_called_once_with({})
        with patch.object(trial_fusion, "_submit", side_effect=ValueError), \
                patch.object(trial_fusion, "stopped", return_value=True), \
                patch.object(results, "capture_stopped") as capture:
            self.assertRaises(ValueError, trial_fusion.start_proof, [], {}, self.row)
            capture.assert_not_called()
