from hashlib import sha256
from io import BytesIO
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import camera_kit as kit
import camera_runtime as runtime


class CameraKitTests(unittest.TestCase):
    def setUp(self):
        self.payload = b"offline fixture only"
        self.files = {name: (kit.ROOT / path).read_bytes() for name, path in kit.SOURCES.items()}
        pin = patch.object(kit.camera_setup, "SHA256", sha256(self.payload).hexdigest())
        pin.start()
        self.addCleanup(pin.stop)

    def test_exact_reproducible_members(self):
        data = kit.build(self.files, self.payload)
        self.assertEqual(data, kit.build(dict(reversed(list(self.files.items()))), self.payload))
        with ZipFile(BytesIO(data)) as package:
            names = {"README.txt", "install-camera", "SHA256SUMS", kit.release.NAME,
                     "tools/camera_archive.py", "tools/camera_runtime.py", "tools/update_camera_app.py",
                     "tools/camera_setup.py", "tools/front_camera_identity.py"}
            self.assertEqual(sorted(package.namelist()), sorted(kit.FOLDER+"/"+n for n in names))
            sums = []
            for entry in package.infolist():
                name = entry.filename.split("/",1)[1]
                mode = entry.external_attr >> 16
                self.assertTrue(stat.S_ISREG(mode))
                self.assertEqual(stat.S_IMODE(mode), 0o755 if name == "install-camera" else 0o644)
                if name != "SHA256SUMS":
                    sums.append(f"{sha256(package.read(entry)).hexdigest()}  {name}\n")
            self.assertEqual(package.read(kit.FOLDER+"/SHA256SUMS"), "".join(sums).encode())
        for files in (self.files | {"private/log":b"unexpected"}, {}):
            with self.assertRaises(ValueError):
                kit.build(files, self.payload)
        with self.assertRaises(ValueError):
            kit.build(self.files, self.payload+b"edited")

    def test_standalone_cli_resolves_only_kit_dependencies(self):
        with tempfile.TemporaryDirectory() as tmp:
            with ZipFile(BytesIO(kit.build(self.files,self.payload))) as package:
                package.extractall(tmp)
            root = Path(tmp)/kit.FOLDER
            process = subprocess.run([sys.executable, "-BEs", root/"tools/camera_setup.py", "--help"],
                                     cwd=tmp, env={"PATH":"/usr/bin:/bin"}, check=True,
                                     capture_output=True, text=True, timeout=15)
            self.assertIn("--install",process.stdout)
            self.assertFalse((root/"private").exists())
            self.assertFalse((root/"tools/__pycache__").exists())

    def test_packaging_never_installs_or_overwrites(self):
        with tempfile.TemporaryDirectory() as tmp, \
             patch.object(kit,"committed_sources",return_value=self.files), \
             patch.object(kit.camera_setup,"install_camera",return_value=self.payload) as verify:
            dest = Path(tmp)
            source = dest/kit.release.NAME
            kit.package(source,dest)
            verify.assert_called_once_with(source,False)
            path = dest/kit.NAME
            self.assertEqual(path.read_bytes(), kit.build(self.files,self.payload))
            path.write_bytes(b"sentinel")
            with self.assertRaises(FileExistsError):
                kit.package(source,dest)
            self.assertEqual(path.read_bytes(), b"sentinel")

    def test_camera_only_probe_never_asks_for_other_devices(self):
        with patch.object(runtime, "run", side_effect=[b"", b"24G720"]) as run, \
             patch.object(runtime, "registry", return_value=[]) as registry:
            data = runtime.camera_report()
            registry.assert_called_once_with("-k", "orchard,front-scene-trial", 2)
            self.assertEqual([c.args[0] for c in run.call_args_list],["/usr/bin/kmutil","/usr/bin/sw_vers"])
            self.assertFalse(data["legacy_camera_kext_loaded"])
            self.assertEqual(data["front_camera_trial"],{})
