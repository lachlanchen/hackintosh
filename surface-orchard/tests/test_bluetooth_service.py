import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import check_bluetooth as bt


class BluetoothServiceTests(unittest.TestCase):
    def test_service_fields_are_scoped(self):
        raw=("system/com.apple.bluetoothd = {\n\tstate = running\n\truns = 12\n"
             "\tpid = 9123\n\tlast exit code = 1\n\tchild = {\n\t\truns = 58\n\t}\n}")
        self.assertEqual(bt.parse(raw),bt.Service(12,9123,True,True))
        self.assertEqual(bt.parse(raw.replace("running","waiting").replace("\tpid = 9123\n","")),
                         bt.Service(12,0,False,True))
        for field,bad in (("bluetoothd","other"),("runs = 12","runs = -1"),("runs = 12","runs = 0"),
                          ("pid = 9123","pid = 0"),("pid = 9123",""),("state = running",""),
                          ("runs = 12","runs = 12\n\truns = 12")):
            with self.assertRaises(ValueError):
                bt.parse(raw.replace(field,bad))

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
