from hashlib import sha256
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import stage_gp106_cache as stage


class PrebootTests(unittest.TestCase):
    def setUp(self):
        self.work = tempfile.TemporaryDirectory()
        self.addCleanup(self.work.cleanup)
        self.root = Path(self.work.name).resolve()
        self.device = self.root.stat().st_dev
        self.files = {"cache.efi": b"app", "check": b"check"}
        self.pins = {k: (len(v), sha256(v).hexdigest()) for k, v in self.files.items()}
        p = patch.object(stage, "PINS", self.pins)
        p.start()
        self.addCleanup(p.stop)
        self.destination = self.root / "gpu"
        self.original = self.root / "clock.cfg"
        self.original.write_bytes(b"original")
        self.sync = patch.object(stage.subprocess, "run")
        self.sync.start()
        self.addCleanup(self.sync.stop)

    def tearDown(self):
        self.assertEqual(self.original.read_bytes(), b"original")

    def install(self, files=None, observe=lambda: None):
        stage.add(self.root, self.device, files or self.files, observe)

    def test_validate_before_creating_anything(self):
        for wrong in ({"other": b"app"}, {"check": b"check"}, {**self.files, "check": b"CHECK"},
                      {**self.files, "cache.efi": b"x" * 4}):
            self.assertRaises(ValueError, self.install, wrong)
            self.assertFalse(self.destination.exists())
        self.assertRaises(ValueError, stage.add, self.root, self.device + 1, self.files, lambda: None)
        self.assertFalse(self.destination.exists())

    def test_never_overwrite_or_follow_an_alias(self):
        self.destination.symlink_to(self.root)
        self.assertRaises(OSError, self.install)
        self.assertRaises(OSError, stage.inspect, self.root, self.device)
        self.destination.unlink()
        self.destination.mkdir()
        self.assertRaises(FileExistsError, self.install)
        self.assertEqual(list(self.destination.iterdir()), [])

    def test_interrupted_before_the_script(self):
        guard = Mock(side_effect=[None, None, ValueError("volume changed")])
        self.assertRaisesRegex(ValueError, "volume changed", self.install, observe=guard)
        self.assertEqual({f.name for f in self.destination.iterdir()}, {"cache.efi"})
        self.assertRaises(ValueError, stage.inspect, self.root, self.device)
        self.assertRaises(FileExistsError, self.install)

    def test_publish_readback_and_refuse_changes(self):
        self.install()
        stage.inspect(self.root, self.device)
        self.assertRaises(FileExistsError, self.install)
        path = self.destination / "check"
        for wrong in (b"CHECK", b"che", b"check!"):
            path.write_bytes(wrong)
            self.assertRaises(ValueError, stage.inspect, self.root, self.device)
        path.unlink()
        path.symlink_to(self.original)
        self.assertRaises(OSError, stage.inspect, self.root, self.device)

    def test_source_is_two_reviewed_local_outputs(self):
        data = self.files["cache.efi"]
        sources = [self.root / "build" / ("gp106-app." + s) / "Cache.efi" for s in ("a", "b")]
        for f in sources:
            f.parent.mkdir(parents=True)
            f.write_bytes(data)
        with patch.object(stage.cache, "ROOT", self.root), patch.object(stage.cache, "verify"):
            self.assertRaises(ValueError, stage.payloads, sources[:1])
            self.assertRaises(ValueError, stage.payloads, [sources[0]] * 2)
            self.assertEqual(stage.payloads(sources)["cache.efi"], data)
            sources[1].write_bytes(b"bad")
            self.assertRaises(ValueError, stage.payloads, sources)
            sources[1].unlink()
            os.link(sources[0], sources[1])
            self.assertRaises(ValueError, stage.payloads, sources)
            sources[1].unlink()
            sources[1].symlink_to(sources[0])
            self.assertRaises(ValueError, stage.payloads, sources)
