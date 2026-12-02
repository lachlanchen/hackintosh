from pathlib import Path
import sys
import unittest
import uuid

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from check_refind_trial import boot_identity


class ReadOnlyCapture(unittest.TestCase):
    def setUp(self):
        self.uuid = uuid.uuid4()
        self.node = "/dev/disk9s6"
        self.part = dict(Internal=True,Content="Linux Filesystem",DeviceNode=self.node,
                         VolumeName="boot",MountPoint="",VolumeUUID=str(self.uuid),Size=1024**3)
        self.fstab = f"# /boot was on another device\nUUID={str(self.uuid).upper()} /boot ext4 defaults 0 2\n"

    def test_expected(self):
        self.assertEqual(boot_identity(self.node,self.part,self.fstab),(self.uuid,1024**3))

    def test_never_read_wrong_media(self):
        for change in (dict(Internal=False),dict(Content="EFI"),dict(MountPoint="/Volumes/boot"),
                       dict(Size=3*1024**3),dict(VolumeUUID=str(uuid.uuid4())),dict(DeviceNode="/dev/disk1")):
            with self.subTest(change=change), self.assertRaises(ValueError):
                boot_identity(self.node,self.part|change,self.fstab)

    def test_ambiguous_fstab_and_whole_disk(self):
        with self.assertRaises(ValueError):
            boot_identity(self.node,self.part,self.fstab*2)
        with self.assertRaises(ValueError):
            boot_identity("/dev/disk9",self.part|dict(DeviceNode="/dev/disk9"),self.fstab)
