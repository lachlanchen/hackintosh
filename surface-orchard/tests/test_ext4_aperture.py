from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from ext4_aperture import NAME, inventory, publish


class OptionalTrial(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.src, self.dest = self.base/"profile", self.base/"private"
        self.src.mkdir()
        self.dest.mkdir()
        (self.src/"OpenCore.efi").write_bytes(b"test image")
        self.expected = inventory(self.src)

    @patch("ext4_aperture.subprocess.run")
    def test_readback_and_existing_identical(self, sync):
        for _ in range(2):
            self.assertEqual(publish(self.dest,self.src,self.expected,lambda: None),1)
        self.assertEqual(inventory(self.dest/NAME),self.expected)
        sync.assert_called_once()

    def test_different_existing_or_link_never_replaced(self):
        target = self.dest/NAME
        target.symlink_to(self.src)
        with self.assertRaises(ValueError):
            publish(self.dest,self.src,self.expected,lambda: None)
        self.assertTrue(target.is_symlink())
        target.unlink()
        target.mkdir()
        with self.assertRaises(ValueError):
            publish(self.dest,self.src,self.expected,lambda: None)
        self.assertEqual(list(target.iterdir()),[])

    def test_mount_change_before_rename(self):
        check = Mock(side_effect=[None,ValueError("mount changed")])
        with self.assertRaisesRegex(ValueError,"mount changed"):
            publish(self.dest,self.src,self.expected,check)
        self.assertEqual(list(self.dest.iterdir()),[])
