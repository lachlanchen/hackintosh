from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path
import plistlib
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import update_camera_app as update


class CameraUpdateTests(unittest.TestCase):
    def test_inventory_rejects_links_and_special_files(self):
        with tempfile.TemporaryDirectory() as temp:
            app = Path(temp)/"viewer.app"
            app.mkdir()
            entry = app/"Contents"
            for target in (Path(temp), Path(temp)/"missing"):
                entry.symlink_to(target)
                with self.assertRaisesRegex(ValueError, "non-regular"):
                    update.inventory(app)
                entry.unlink()
            update.os.mkfifo(entry)
            with self.assertRaisesRegex(ValueError, "non-regular"):
                update.inventory(app)

    def test_matched_pair_only(self):
        with tempfile.TemporaryDirectory() as d:
            host = Path(d)/"viewer.app"
            ext = host/update.EXT.relative_to(update.VIEWER)
            (ext/"Contents").mkdir(parents=True)
            for x,y in (("4","4"), ("5","5"), ("5","4"), (5,5), ("3","3"), ("6","6"),
                        ("6","5"), ("5","6"), ("7","7"), ("7","6"), ("8","8"),
                        ("7","8"), ("8","7"), ("8","9"), ("9","8"), ("9","9"), ("10","10"),
                        ("9","10"), ("10","9"), ("10","8"), ("8","10"), ("11","11"), ("010","010"),
                        ("10","11"), ("11","10"), ("12","12"), ("12","11"), ("11","12"),
                        ("13","13"), ("12","13"), ("13","12"), ("14","14"), ("13","14"), ("14","13"),
                        ("15","15"), ("15","14"), ("14","15"), ("16","16")):
                for path,value in ((host,x), (ext,y)):
                    (path/"Contents/Info.plist").write_bytes(plistlib.dumps({"CFBundleVersion":value}))
                if x == y and x in ("4","5","6","7","8","9","10","11","12","13","14","15"):
                    self.assertEqual(update.release_build(ext),x)
                else:
                    with self.assertRaises(ValueError):
                        update.release_build(ext)

    def test_known_upgrade_paths_only(self):
        self.assertEqual(update.upgrade_from("4"),"5")
        self.assertEqual(update.upgrade_from("5"),"6")
        self.assertEqual(update.upgrade_from("6"),"7")
        self.assertEqual(update.upgrade_from("7"),"8")
        self.assertEqual(update.upgrade_from("8"),"9")
        self.assertEqual(update.upgrade_from("9"),"10")
        self.assertEqual(update.upgrade_from("10"),"11")
        self.assertEqual(update.upgrade_from("11"),"12")
        self.assertEqual(update.upgrade_from("12"),"13")
        self.assertEqual(update.upgrade_from("13"),"14")
        self.assertEqual(update.upgrade_from("14"),"15")
        for build in ("15", "16", "3", "5.0", 5, None):
            with self.assertRaises(ValueError):
                update.upgrade_from(build)

    def test_preflight_checks_backup_without_creating_one(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            folder = root/"private"
            app = root/update.VIEWER.name
            app.mkdir()
            with patch.object(update, "ROOT", root), patch.object(update, "VIEWER", app):
                self.assertEqual(update.backup_root(create=False),folder)
                self.assertFalse(folder.exists())
                folder.symlink_to(root/"gone")
                for create in (False,True):
                    with self.assertRaisesRegex(ValueError,"symlink"):
                        update.backup_root(create=create)
                folder.unlink()
                folder.mkdir()
                folder.chmod(0o755)
                with self.assertRaisesRegex(ValueError, "private backup"):
                    update.backup_root(create=False)
                folder.chmod(0o700)
                self.assertEqual(update.backup_root(create=False),folder)
                with patch.object(update.os,"access",return_value=False):
                    with self.assertRaisesRegex(ValueError,"private backup"):
                        update.backup_root(create=False)
                    with self.assertRaisesRegex(ValueError,"Applications"):
                        update.check_destination()

    def test_busy_refused(self):
        for code,clients in ((0,[]), (1,[{}]), (2,[])):
            with patch.object(update.subprocess,"run") as probe, patch.object(update,"registry",return_value=clients):
                probe.return_value.returncode = code
                with self.assertRaises(ValueError):
                    update.idle()

    @unittest.skipUnless(sys.platform=="darwin", "uses macOS ditto and atomic directory exchange")
    def test_broken_final_readback_rolls_back_real_swap(self):
        if not update.os.getuid():
            self.skipTest("the installer refuses root")
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            (root/"private").mkdir(mode=0o700)
            source = root/"candidate"/update.VIEWER.name
            old = root/"installed"/update.VIEWER.name
            for path,version in ((old,"6"), (source,"7")):
                path.mkdir(parents=True)
                (path/"build").write_text(version)
            def check(path,team,version):
                self.assertEqual((path/"build").read_text(),version)
                if path == old and version == "7":
                    raise ValueError("simulated verification failure")
                return update.inventory(path)
            with patch.object(update,"ROOT",root), patch.object(update,"VIEWER",old), \
                 patch.object(update,"release_build",return_value="6"), \
                 patch.object(update,"verify_stream_release"), patch.object(update,"idle"), \
                 patch.object(update.subprocess,"check_output",return_value="24G720"), \
                 patch.object(update,"check",side_effect=check), redirect_stdout(StringIO()):
                def changed():
                    raise ValueError("viewer changed")
                with patch.object(update, "exchange") as rename:
                    for apply in (False, True):
                        with self.assertRaisesRegex(ValueError, "viewer changed"):
                            update.install(source, apply, preflight=not apply, guard=changed)
                    rename.assert_not_called()
                with self.assertRaisesRegex(ValueError,"simulated verification failure"):
                    update.install(source,True)
            self.assertEqual((old/"build").read_text(),"6")
            self.assertEqual((source/"build").read_text(),"7")
            self.assertEqual(len(list((root/"private").glob("*/OrchardCamera6.zip"))),2)
