"""On-device integration checks for the built Metal trainer, no kernel driver changes."""
import json
import math
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BINARY = ROOT/"build/metal-training-probe"


class MetalFitTests(unittest.TestCase):
    def fit(self, data, valid=True):
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder)/"training.json"
            file.write_text(json.dumps(data))
            run = subprocess.run([BINARY,"--fit",file],capture_output=True,text=True,timeout=90)
        if not valid:
            self.assertNotEqual(run.returncode,0)
            self.assertFalse(run.stdout.strip())
            return
        self.assertEqual(run.returncode,0,run.stderr)
        result = json.loads(run.stdout)
        self.assertEqual(result["backend"],"Metal")
        self.assertIs(result["cuda"],False)
        return result["training"]

    def test_held_out_prediction_in_input_units(self):
        fixture = json.loads((ROOT/"gpu/examples/linear.json").read_bytes())
        model = self.fit(fixture)
        x = [1.5,17]
        y = model["value_at_mean"] + sum(w*(v-m) for w,v,m in
                                        zip(model["weights"],x,model["feature_mean"],strict=True))
        self.assertAlmostEqual(y,-47.25,places=4)
        self.assertLess(model["final_mse"],0.00001)
        self.assertGreater(model["initial_mse"],900)

    def test_constant_column_and_target(self):
        model = self.fit({"features":[[42],[42],[42]],"targets":[7,7,7],"steps":2})
        self.assertEqual(model["weights"],[0]); self.assertEqual(model["value_at_mean"],7)
        self.assertEqual(model["final_mse"],0)

    def test_invalid_inputs_fail_before_training(self):
        for rows,y,steps in (([[1],[2,3]],[1,2],5),([[1],[2]],[1],5),
                             ([[1],[2]],[1,2],0),([[1],[math.inf]],[1,2],5)):
            with self.subTest(rows=rows,y=y,steps=steps):
                self.fit({"features":rows,"targets":y,"steps":steps},False)


if __name__ == "__main__":
    unittest.main()
