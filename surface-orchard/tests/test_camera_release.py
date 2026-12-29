from contextlib import redirect_stderr
from hashlib import sha256
from io import BytesIO, StringIO
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import camera_release as release
from orchard_postboot import DUAL_VIDEO, SCENE_ATTACHED
import camera_setup as setup
import orchard_setup


class DistributionTests(unittest.TestCase):
    def setUp(self):
        self.files = {p: ("test " + p).encode() for p in release.FILES}
        self.data = release.archive(self.files)
        self.pin = sha256(self.data).hexdigest()

    def test_source_and_installer_target_the_same_release(self):
        for component in ("cmio", "viewer"):
            info = setup.update.ROOT/"camera"/component/"Info.plist"
            self.assertEqual(setup.plistlib.loads(info.read_bytes())["CFBundleVersion"],release.BUILD)
        self.assertRegex(setup.SHA256,r"^[0-9a-f]{64}$")
        self.assertNotIn(setup.SHA256,setup.ARCHIVED)

    def test_previous_release_can_only_be_verified(self):
        with patch.object(setup.os, "getuid", return_value=501), \
             patch.object(setup.platform, "system", return_value="Darwin"), \
             patch.object(setup.platform, "machine", return_value="x86_64"), \
             patch.object(setup, "read_package", return_value=(self.data, None)), \
             patch.object(setup, "ARCHIVED", {self.pin: "8"}), \
             patch.object(setup, "report"), patch.object(setup, "require_camera"), \
             patch.object(setup.update, "verify"), patch.object(setup.update, "check") as check, \
             patch.object(setup.update, "install") as install, patch.object(setup, "first_install") as first:
            setup.install_camera(Path("arbitrary-name.zip"), False)
            self.assertEqual(check.call_args.args[2], "8")
            with self.assertRaisesRegex(ValueError, "verification-only"):
                setup.install_camera(Path(release.NAME), True)
            with self.assertRaisesRegex(ValueError, "verification-only"):
                setup.install_camera(Path(release.NAME), False, preflight=True)
            check.assert_called_once()
            first.assert_not_called()
            install.assert_not_called()

    def test_preflight_never_selects_apply(self):
        with patch.object(setup, "install_camera") as install:
            for args in (["--check", "candidate.zip"], ["candidate.zip", "--check"]):
                self.assertEqual(orchard_setup.main(["install-camera", *args]), 0)
                install.assert_called_with(Path("candidate.zip"), False, preflight=True)
            orchard_setup.main(["verify-camera", "candidate.zip"])
            install.assert_called_with(Path("candidate.zip"), False, preflight=False)
            orchard_setup.main(["install-camera", "candidate.zip"])
            install.assert_called_with(Path("candidate.zip"), True, preflight=False)
            orchard_setup.main(["install-camera", "--independent", "--check", "candidate.zip"])
            install.assert_called_with(Path("candidate.zip"), False, preflight=True, independent=True)
        with self.assertRaisesRegex(ValueError, "cannot install"):
            setup.install_camera(Path("candidate.zip"), True, preflight=True)

    def test_preflight_first_install_and_upgrade_leave_no_files(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            viewer = root/setup.update.VIEWER.name
            package = root/"candidate.zip"
            with patch.object(setup.os,"getuid",return_value=501), \
                 patch.object(setup.platform,"system",return_value="Darwin"), \
                 patch.object(setup.platform,"machine",return_value="x86_64"), \
                 patch.object(setup, "read_package", return_value=(self.data, None)), \
                 patch.object(setup, "SHA256", self.pin), patch.object(setup, "report"), \
                 patch.object(setup, "require_camera") as driver, \
                 patch.object(setup.update, "ROOT", root), patch.object(setup.update, "VIEWER", viewer), \
                 patch.object(setup.update, "verify"), patch.object(setup.update, "check") as signed, \
                 patch.object(setup.update, "verify_stream_release") as active, \
                 patch.object(setup.update, "release_build", return_value="8") as version, \
                 patch.object(setup.update.subprocess, "check_output", return_value="24G720"), \
                 patch.object(setup.update, "idle") as idle, patch.object(setup.update, "exchange") as write:
                setup.install_camera(package, False, preflight=True)
                driver.assert_called_once()
                idle.assert_called_once()
                active.assert_not_called()
                self.assertFalse(list(root.iterdir()))
                with patch("independent_infrared.update_guard"):
                    with self.assertRaisesRegex(ValueError, "No original viewer"):
                        setup.install_camera(package, True, independent=True)
                viewer.mkdir()
                setup.install_camera(package, False, preflight=True)
                active.assert_called_once_with(("8",))
                self.assertEqual(idle.call_count,2)
                idle.side_effect = ValueError("busy")
                with self.assertRaisesRegex(ValueError, "busy"):
                    setup.install_camera(package, False, preflight=True)
                version.return_value = release.BUILD
                setup.install_camera(package, False, preflight=True)
                self.assertEqual(signed.call_args.args[0],viewer)
                self.assertEqual(list(root.iterdir()),[viewer])
                write.assert_not_called()

    def test_archive_restores_only_the_app(self):
        self.assertEqual(self.data, release.archive(dict(reversed(list(self.files.items())))))
        with tempfile.TemporaryDirectory() as directory:
            parent = Path(directory)
            root = release.unpack(self.data, parent, self.pin)
            self.assertEqual(setup.update.inventory(root).keys(), self.files.keys())
            for key, value in self.files.items():
                self.assertEqual((root/key).read_bytes(), value)
                self.assertEqual(bool((root/key).stat().st_mode & 0o111), "/MacOS/" in key)
            with self.assertRaises(FileExistsError):
                release.unpack(self.data, parent, self.pin)

    def test_untrusted_archives_cannot_create_paths(self):
        for bad in ("../escape", "EFI/OC/config.plist", "Contents/camera.raw"):
            with self.assertRaises(ValueError):
                release.archive(self.files | {bad: b"unexpected"})
            data = BytesIO(self.data)
            with ZipFile(data, "a") as zipfile:
                zipfile.writestr(bad, b"extra")
            archive = data.getvalue()
            with tempfile.TemporaryDirectory() as temp:
                with self.assertRaisesRegex(ValueError, "checksum"):
                    release.unpack(archive, Path(temp), self.pin)
                with self.assertRaisesRegex(ValueError, "member"):
                    release.unpack(archive, Path(temp), sha256(archive).hexdigest())
                self.assertFalse(any(Path(temp).iterdir()))

    def test_install_refuses_unmatched_or_busy_driver(self):
        cam = dict(front_scene=SCENE_ATTACHED, scene_build=DUAL_VIDEO, front_field="full",
                   driver_status="stream stopped", rear_capture="idle")
        good = dict(macos_build="24G720", legacy_camera_kext_loaded=False, front_camera_trial=cam)
        self.assertEqual(setup.require_camera(good), DUAL_VIDEO)
        for data in ({}, good | dict(macos_build="different"), good | dict(legacy_camera_kext_loaded=True),
                     good | dict(front_camera_trial=cam | dict(driver_status="streaming")),
                     good | dict(front_camera_trial=cam | dict(rear_capture="streaming")),
                     good | dict(front_camera_trial=cam | dict(scene_build="other"))):
            with self.assertRaises(ValueError):
                setup.require_camera(data)

    @unittest.skipUnless(sys.platform == "darwin", "uses macOS metadata and atomic rename")
    def test_quarantine_and_exclusive_destination(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory).resolve()
            package = folder / release.NAME
            package.write_bytes(self.data)
            self.assertEqual(setup.read_package(package), (self.data, None))
            tag = b"0081;00000000;OrchardTest;"
            subprocess.run(["/usr/bin/xattr","-wx",setup.QUARANTINE,tag.hex(),package],check=True)
            data, status = setup.read_package(package)
            self.assertEqual(data, self.data)
            self.assertTrue(status.startswith(tag[:4]) and b"OrchardTest" in status)
            alias = folder/"alias"
            alias.symlink_to(package)
            with self.assertRaises(ValueError):
                setup.read_package(alias)
            stage, dest = folder/"stage", folder/"exists"
            stage.mkdir()
            dest.mkdir()
            with self.assertRaises(FileExistsError):
                setup.update.exchange(stage, dest, exclusive=True)
            self.assertTrue(stage.is_dir() and dest.is_dir())

    def test_verify_never_installs_or_activates(self):
        with patch.object(setup.os,"getuid",return_value=501), \
             patch.object(setup.platform,"system",return_value="Darwin"), \
             patch.object(setup.platform,"machine",return_value="x86_64"), \
             patch.object(setup,"read_package",return_value=(self.data,None)), \
             patch.object(setup,"SHA256",self.pin), patch.object(setup.update,"verify"), \
             patch.object(setup.update,"check"), patch.object(setup,"report") as report, \
             patch.object(setup.update,"exchange") as write, patch.object(setup,"first_install") as copy:
            setup.install_camera(Path("fixture"),False)
            report.assert_not_called()
            write.assert_not_called()
            copy.assert_not_called()

    @unittest.skipUnless(sys.platform == "darwin", "uses ditto, extended attributes and exclusive rename")
    def test_first_install_rollback_preserves_a_concurrent_app(self):
        for scenario in ("success", "failed", "replaced", "modified"):
            with self.subTest(scenario=scenario), tempfile.TemporaryDirectory() as directory:
                root = Path(directory).resolve()
                source = release.unpack(self.data, root, self.pin)
                dest = root/"Applications"/source.name
                dest.parent.mkdir()
                tag = b"0081;00000000;OrchardTest;"
                subprocess.run(["/usr/bin/xattr","-wx",setup.QUARANTINE,tag.hex(),source],check=True)
                files = setup.update.inventory(source)
                def verify(app, team, build):
                    if app == dest and scenario != "success":
                        if scenario == "replaced":
                            app.rename(root/"moved")
                            app.mkdir()
                        if scenario != "failed":
                            (app/"unrelated").write_text("retain")
                        raise ValueError("simulated policy failure")
                    return setup.update.inventory(app)
                with patch.object(setup.update,"VIEWER",dest), patch.object(setup.update,"idle"), \
                     patch.object(setup.update,"check",side_effect=verify), patch.object(setup,"report"), \
                     patch.object(setup,"require_camera"):
                    if scenario == "success":
                        setup.first_install(source, "test", files)
                        self.assertEqual(setup.update.inventory(dest),files)
                        attrs = subprocess.check_output(["/usr/bin/xattr","-p",setup.QUARANTINE,dest])
                        self.assertIn(b"OrchardTest",attrs)
                    else:
                        with self.assertRaises(ValueError):
                            setup.first_install(source, "test", files)
                        if scenario == "failed":
                            self.assertFalse(dest.exists())
                        else:
                            self.assertEqual((dest/"unrelated").read_text(),"retain")
                self.assertEqual(list(dest.parent.glob(".orchard-*")),[])

    def test_read_only_commands_do_not_invoke_install(self):
        for argv, expected in (([], []), (["startup"],["--check-startup"]),
                               (["gpu"],["--check-gpu"]), (["airdrop"],["--check-airdrop"]),
                               (["cameras"],["--check-cameras"]),
                               (["check-video-boot","/stick","/Ubuntu 1"],
                                ["--check-video-boot","/stick","/Ubuntu 1"])):
            with patch.object(orchard_setup.surface_orchard,"main",return_value=77) as inspect, \
                 patch.object(setup,"install_camera") as install:
                self.assertEqual(orchard_setup.main(argv),77)
                inspect.assert_called_once_with(expected)
                install.assert_not_called()

    def test_camera_only_entry_requires_explicit_install(self):
        with patch.object(setup, "install_camera") as install:
            for args, apply, check in (([],False,True), (["--check"],False,True),
                                       (["--verify"],False,False), (["--install"],True,False)):
                self.assertEqual(setup.main(args),0)
                install.assert_called_with(setup.update.ROOT/release.NAME,apply,preflight=check)
            install.reset_mock()
            for args in (["--i"], ["--install","--check"], ["--verify","--install"], ["--unknown"]):
                with redirect_stderr(StringIO()), self.assertRaises(SystemExit):
                    setup.main(args)
            install.assert_not_called()

    def test_installer_requires_the_same_team_and_one_local_identity(self):
        identity = "Developer ID Installer: Test (1234567890)"
        with patch.object(release, "verify",return_value="1234567890"), \
             patch.object(release.subprocess,"check_output") as calls, \
             patch.object(release.subprocess,"run") as process:
            for invalid in ("Developer ID Application: Test (1234567890)", "Developer ID Installer: Test (9876543210)"):
                with self.assertRaises(ValueError):
                    release.signed_installer(Path("test.app"), Path("out"), invalid, "test")
            calls.assert_not_called()
            for output in ("", ('"' + identity + '"\n')*2):
                calls.return_value=output
                with self.assertRaisesRegex(ValueError, "No unique"):
                    release.signed_installer(Path("test.app"), Path("out"), identity, "test")
                self.assertEqual(calls.call_args.args[0][0], "/usr/bin/security")
            process.assert_not_called()
