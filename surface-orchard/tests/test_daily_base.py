from contextlib import redirect_stdout
from io import StringIO
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import daily_base as daily
import orchard_setup
import stage_work


@unittest.skipUnless(os.getenv("ORCHARD_REHEARSE_DAILY")=="1",
                     "requires all three private daily references")
class DailyWorkspaceTests(unittest.TestCase):
    def test_guarded_workspace_includes_both_stock_fallbacks_and_preserves_usb(self):
        from daily_features import audit
        from check_defaults import checked_payload
        private=daily.private_folder()
        publish=daily.exchange
        with tempfile.TemporaryDirectory(dir=private) as tmp, redirect_stdout(StringIO()):
            root=Path(tmp)/"guarded"

            def redirect(source,target,*,exclusive):
                self.assertEqual(target,private/"everyday-review-guarded")
                publish(source,root,exclusive=exclusive)

            with patch.object(daily,"exchange",side_effect=redirect):
                self.assertEqual(orchard_setup.main(["daily-base","--new-guarded","review-guarded"]),0)
            self.assertEqual(checked_payload(root/"internal")[1],"guarded")
            for folder in ("internal/EFI/OC","usb/SB2/native","usb/SB2/work"):
                self.assertEqual(audit(root/folder),0)
            self.assertEqual(len(daily.inventory(root)),407+1+385+388+2)
            daily.verify(private/daily.NAME)

    def test_disposable_publication_and_comparison(self):
        from daily_features import audit

        private=daily.private_folder()
        publish=daily.exchange
        with tempfile.TemporaryDirectory(dir=private,prefix="review-daily-") as tmp:
            root=Path(tmp)/"workspace"

            def redirect(source,target,*,exclusive):
                self.assertEqual(target,private/"everyday-rehearse-three")
                self.assertTrue(exclusive)
                publish(source,root,exclusive=True)

            with patch.object(daily,"exchange",side_effect=redirect) as move, redirect_stdout(StringIO()):
                self.assertEqual(daily.working_copy("rehearse-three"),0)
                move.assert_called_once()
            for folder,count in (("internal/EFI/OC",401),("usb/SB2/native",385),("usb/SB2/work",388)):
                with self.subTest(folder=folder),redirect_stdout(StringIO()):
                    self.assertEqual(len(daily.inventory(root/folder)),count)
                    self.assertEqual(audit(root/folder),0)
            # OpenCore.efi is already counted in EFI/OC. Only BOOT lives outside.
            self.assertEqual(len(daily.inventory(root)),401+1+385+388+2)


class DailyBaseTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.parent = Path(tmp.name).resolve()
        self.target = self.parent/daily.NAME
        self.source = self.parent/"test-driver"
        self.source.write_bytes(b"original")

        def check(root):
            if (root/"EFI/OC/config.plist").read_bytes()!=b"approved" or (
                    root/"EFI/OC/Kexts/mock").read_bytes()!=b"original":
                raise ValueError("Changed test file")
            return {"EFI/OC/config.plist", "EFI/OC/Kexts/mock"}

        def move(source, target, *, exclusive):
            self.assertTrue(exclusive)
            if target.exists() or target.is_symlink():
                raise FileExistsError()
            source.rename(target)

        self.guard = self.mock("private_folder", return_value=self.parent)
        self.material = self.mock("material", return_value=(b"approved", {"EFI/OC/Kexts/mock":self.source}))
        self.mock("verify_payload", side_effect=check)
        self.move = self.mock("exchange", side_effect=move)

    def mock(self, name, **kw):
        p = patch.object(daily, name, **kw)
        self.addCleanup(p.stop)
        return p.start()

    def command(self, *args):
        with redirect_stdout(StringIO()) as output:
            rc = orchard_setup.main(["daily-base", *args])
        self.assertNotIn(str(self.parent), output.getvalue())
        return rc

    def test_no_creation_without_prepare_and_no_replacement(self):
        self.assertEqual(self.command(), 77)
        self.material.assert_not_called()
        self.assertFalse(self.target.exists())
        self.assertEqual(self.command("--prepare"), 0)
        self.assertEqual(self.command(), 0)
        self.assertEqual(self.command("--prepare"), 0)
        self.material.assert_called_once()
        self.move.assert_called_once()
        self.assertEqual(self.source.read_bytes(), b"original")
        file = self.target/"EFI/OC/Kexts/mock"
        self.assertEqual(file.stat().st_mode & 0o777, 0o400)
        file.chmod(0o600)
        with self.assertRaises(ValueError):
            daily.run(prepare=True)
        file.write_bytes(b"changed")
        file.chmod(0o400)
        with self.assertRaises(ValueError):
            daily.run(prepare=True)
        self.assertEqual(file.read_bytes(), b"changed")
        self.move.assert_called_once()

    def test_no_references_through_links(self):
        self.target.symlink_to(self.parent/"missing")
        with self.assertRaises((ValueError, OSError)):
            daily.run(prepare=True)
        self.material.assert_not_called()
        self.target.unlink()
        self.assertEqual(self.command("--prepare"), 0)
        extra = self.target/"extra"
        for make in (lambda: extra.symlink_to(self.source),
                     lambda: os.link(self.target/"EFI/OC/config.plist", extra),
                     lambda: extra.write_bytes(b"more")):
            make()
            if not extra.is_symlink():
                extra.chmod(0o400)
            with self.assertRaises(ValueError):
                daily.run(prepare=True)
            extra.unlink()
        self.assertEqual(self.command(), 0)

    def workspace(self):
        self.assertEqual(self.command("--prepare"),0)
        usb=self.parent/"native"
        usb.mkdir()
        (usb/"config.plist").write_bytes(b"station-start")
        (usb/"Orchard").write_bytes(b"test")
        self.mock("NATIVE",profile=usb,shortcut=b"if chainloader /SB2/native/OpenCore.efi; then\n  boot\nfi\n")
        self.mock("USB_TREE",new=daily.fingerprint(daily.inventory(usb)))
        self.work=self.parent/"work"
        self.work.mkdir()
        (self.work/"config.plist").write_bytes(b"station plus typing")
        (self.work/"HID").write_bytes(b"reviewed input driver")
        for p in (patch.object(stage_work,"WORK",profile=self.work,
                               shortcut=b"if chainloader /SB2/work/OpenCore.efi; then\n  boot\nfi\n"),
                  patch.object(stage_work,"TREE",daily.fingerprint(daily.inventory(self.work)))):
            p.start()
            self.addCleanup(p.stop)
        return usb

    def test_workspaces_preserve_all_three_profiles_in_distinct_files(self):
        usb=self.workspace()
        self.assertEqual(self.command("--new","next-1"),0)
        root=self.parent/"everyday-next-1"
        for source, folder, key in ((self.target,root/"internal","EFI/OC/config.plist"),
                                    (usb,root/"usb/SB2/native","config.plist"),
                                    (self.work,root/"usb/SB2/work","config.plist")):
            original=daily.inventory(source)
            self.assertEqual(daily.inventory(folder),original)
            for item in original:
                self.assertNotEqual((folder/item).stat().st_ino,(source/item).stat().st_ino)
                self.assertEqual((folder/item).stat().st_mode&0o777,0o600 if item==key else 0o400)
            (folder/key).write_bytes(b"changed")
            self.assertEqual(daily.inventory(source),original)
        for slug,profile in (("native",daily.NATIVE),("work",stage_work.WORK)):
            shortcut=root/"usb"/(slug+".cfg")
            self.assertEqual(shortcut.read_bytes(),profile.shortcut)
            self.assertEqual(shortcut.stat().st_mode&0o777,0o400)
        with self.assertRaises(FileExistsError):
            self.command("--new","next-1")
        self.assertEqual((root/"internal/EFI/OC/config.plist").read_bytes(),b"changed")

    def test_recheck_staged_internal_files_before_publishing(self):
        self.workspace()
        check = daily.verify_payload.side_effect

        def altered(root):
            if root.name == "internal":
                (root/"EFI/OC/config.plist").write_bytes(b"changed")
            return check(root)

        daily.verify_payload.side_effect = altered
        with self.assertRaisesRegex(ValueError, "Changed test file"):
            daily.working_copy("next")
        self.assertFalse((self.parent/"everyday-next").exists())
        self.assertEqual(self.command(), 0)
        self.move.assert_called_once()

    def test_bad_daily_copy_never_publishes(self):
        usb=self.workspace()
        for invalid in ("","../old","ABC","a/b","a"*33):
            self.assertRaises(ValueError,daily.working_copy,invalid)
        target=self.parent/"everyday-next"
        target.symlink_to(self.parent/"absent")
        self.assertRaises(FileExistsError,daily.working_copy,"next")
        target.unlink()
        (usb/"Orchard").write_bytes(b"wrong driver")
        self.assertRaises(ValueError,daily.working_copy,"next")
        self.assertFalse(target.exists())
        self.move.assert_called_once()

    def test_no_downgrade_or_trial_shortcut_if_work_is_wrong(self):
        self.workspace()
        target=self.parent/"everyday-next"
        with patch.object(stage_work.WORK,"shortcut",daily.NATIVE.shortcut):
            self.assertRaisesRegex(ValueError,"shortcut",daily.working_copy,"next")
        (self.work/"HID").unlink()
        self.assertRaisesRegex(ValueError,"work driver",daily.working_copy,"next")
        (self.work/"HID").symlink_to(self.source)
        self.assertRaises(ValueError,daily.working_copy,"next")
        self.assertFalse(target.exists())
        self.move.assert_called_once()

    def test_recheck_usb_tree_and_shortcuts_after_copy(self):
        self.workspace()
        check=daily.verify_payload.side_effect
        for name in ("usb/native.cfg","usb/work.cfg","usb/SB2/work/config.plist","usb/extra.cfg"):
            def altered(root):
                if root.name=="internal":
                    path=root.parent/name
                    if path.exists():
                        path.chmod(0o600)
                    path.write_bytes(b"wrong")
                return check(root)
            daily.verify_payload.side_effect=altered
            self.assertRaisesRegex(ValueError,"changed before publication",daily.working_copy,"next")
            self.assertFalse((self.parent/"everyday-next").exists())
        self.move.assert_called_once()

    def test_refuse_bad_staging_without_leaving_a_partial_reference(self):
        for name in ("../outside", "/outside", "EFI/OC/Kexts/mock"):
            self.material.return_value = b"wrong", {name:self.source}
            with self.assertRaises((OSError, ValueError)):
                daily.run(prepare=True)
            self.assertEqual(list(self.parent.iterdir()), [self.source])
        self.move.assert_not_called()

    def test_interrupted_publication(self):
        self.move.side_effect = FileExistsError()
        with self.assertRaises(FileExistsError):
            daily.run(prepare=True)
        self.assertEqual(list(self.parent.iterdir()), [self.source])
        self.guard.side_effect = [self.parent, self.parent/"different"]
        with self.assertRaises(ValueError):
            daily.run(prepare=True)
        self.move.assert_called_once()
        self.assertFalse(self.target.exists())

    def test_rehearsal_needs_a_verified_reference_and_media(self):
        self.assertEqual(self.command("--rehearse"), 77)
        with self.assertRaises(ValueError):
            daily.run(prepare=True, rehearse=True)
        self.assertFalse(self.target.exists())
        self.assertEqual(self.command("--prepare"), 0)
        with patch.object(daily, "volumes", return_value=None), patch.object(daily, "switch") as switch:
            with self.assertRaises(ValueError):
                daily.run(rehearse=True)
            switch.assert_not_called()
        self.assertEqual(self.command(), 0)
