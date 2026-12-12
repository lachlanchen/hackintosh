import contextlib
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import surface_orchard as app


class DiagnosticsTests(unittest.TestCase):
    def test_no_arguments_never_install_or_launch(self):
        with patch.object(sys,"argv",["surface_orchard.py"]), patch.object(app,"report",return_value={}), \
             patch.object(app.platform,"system",return_value="Darwin"), \
             patch.object(app.platform,"machine",return_value="x86_64"), \
             patch.object(app.subprocess,"check_output",return_value="en0 en1"), \
             patch.object(app.subprocess,"run") as command, patch("normal_camera_warmup.run") as install, \
             contextlib.redirect_stdout(io.StringIO()) as text:
            self.assertEqual(app.main(),0)
        self.assertIn("No live front camera",text.getvalue())
        self.assertIn("AWDL interface: absent",text.getvalue())
        command.assert_not_called()
        install.assert_not_called()

    def test_trial_is_not_a_video_or_airdrop_pass(self):
        trial={"front_scene":app.SCENE_ATTACHED,"scene_build":"four-frame video trial",
               "front_field":"wide","rear_id":"idle"}
        with contextlib.redirect_stdout(io.StringIO()) as text:
            app.describe({"front_camera_trial":trial},"1",True)
        self.assertIn("cannot request frame groups",text.getvalue())
        self.assertIn("transfer not tested",text.getvalue())
