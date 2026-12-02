import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import front_frame_on_mount as job


class FramePublication(unittest.TestCase):
    def run_job(self, mounts, changed=False):
        with tempfile.TemporaryDirectory() as td:
            record=Path(td)/"result"
            profile={"config.plist":"fixture"}
            pin=job.fingerprint({} if changed else profile)
            with patch.object(sys,"argv",["stage","--run",pin]), patch.object(job.os,"getuid",return_value=501), \
                 patch.object(job,"RECORD",record), patch.object(job,"AGENT",Path(td)/"agent"), \
                 patch.object(job,"volumes",return_value=mounts), patch.object(job,"stage",return_value=profile), \
                 patch.object(job,"publish") as publish, patch.object(job.subprocess,"run"):
                if changed:
                    with self.assertRaises(ValueError): job.main()
                else:
                    job.main()
                    job.main()
                return json.loads(record.read_text())["status"],publish.call_count

    def test_missing(self):
        self.assertEqual(self.run_job(None),("waiting for separate mounted Kingston and recovery volumes",0))

    def test_changed(self):
        self.assertEqual(self.run_job(("/usb","/installed"),True),("verification failed; do not boot front-frame",0))

    def test_verified_once(self):
        self.assertEqual(self.run_job(("/usb","/installed")),("verified",1))


if __name__=="__main__":
    unittest.main()
