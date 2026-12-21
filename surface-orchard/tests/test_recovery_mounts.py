"""No disk I/O. A path alias must never count as the second recovery device."""
from pathlib import Path
import plistlib
import unittest
from unittest.mock import patch

import recovery_mounts as mounts
import stage_lease_all as lease


class Recovery(unittest.TestCase):
    def setUp(self):
        self.rows = [{"BSD Name": "disk8s1", "Leaf": True, "Size": mounts.USB_BYTES},
                     {"BSD Name": "disk4", "Leaf": True, "Size": mounts.ROOT_BYTES}]
        self.stick = dict(DeviceNode="/dev/disk8s1", ParentWholeDisk="disk8", Internal=False, BusProtocol="USB",
                          FilesystemType="msdos", Size=mounts.USB_BYTES, VolumeName="ubuntu", VolumeUUID="U",
                          MountPoint="/Volumes/ubuntu")
        self.root = dict(DeviceNode="/dev/disk4", Internal=True, BusProtocol="PCI-Express", FilesystemType="ufsd_ExtFS",
                         MediaName="Samsung SSD 970 EVO Plus 2TB", Size=mounts.ROOT_BYTES, VolumeName="Ubuntu",
                         VolumeUUID="I", MountPoint="/Volumes/Ubuntu 1")
        self.parent = dict(MediaName="DataTraveler 3.0", Size=62008590336, Internal=False, Removable=True)
        self.info = {"disk8s1": self.stick, "disk4": self.root, "disk8": self.parent}

    def test_distinct_node_matching(self):
        rows = self.rows + self.rows[1:]
        with patch.object(mounts, "disk", side_effect=self.info.__getitem__):
            self.assertEqual(mounts.devices(rows), (self.stick, self.root))
            for key, field, bad in (("disk8", "Removable", False), ("disk8s1", "ParentWholeDisk", "disk0"),
                                    ("disk4", "VolumeUUID", "u"), ("disk4", "Internal", False),
                                    ("disk4", "VolumeName", None), ("disk8s1", "VolumeName", 7),
                                    ("disk4", "VolumeUUID", 7), ("disk8s1", "VolumeUUID", " "),
                                    ("disk8s1", "DeviceNode", "/dev/disk4"), ("disk4", "FilesystemType", "msdos")):
                with patch.dict(self.info[key], {field: bad}):
                    self.assertRaises(ValueError, mounts.devices, rows)
        for bad in ([], self.rows[1:], rows + [self.rows[0] | {"BSD Name": "disk9s1"}],
                    rows + [self.rows[1] | {"BSD Name": "disk6"}]):
            self.assertRaises(ValueError, mounts.candidates, bad)

    def test_never_walk_a_hidden_mount(self):
        pair = ((41, "U"), (42, "I"))
        paths = tuple(Path(i["MountPoint"]) for i in (self.stick, self.root))
        with (patch.object(mounts.subprocess, "check_output", return_value=plistlib.dumps(self.rows)),
              patch.object(mounts, "disk", side_effect=self.info.__getitem__),
              patch.object(mounts, "status") as status,
              patch.object(lease.old, "detected_paths", return_value=paths) as discover,
              patch.object(lease.base, "mounted_identity", return_value=pair) as identity,
              patch.object(lease, "verify_inputs") as verify):
            for states in (("writable", "hidden or mismatched mount"), ("writable", "writable"),
                           ("read-only", "read-only"), ("not mounted", "read-only")):
                status.side_effect = states
                self.assertEqual(mounts.check(), 77)
            discover.assert_not_called()
            verify.assert_not_called()
            status.side_effect = ["writable", "read-only"] * 3
            self.assertEqual(mounts.check(), 0)
            verify.assert_called_once_with(*paths)
            identity.side_effect = [pair, ((43, "U"), (42, "I"))]
            self.assertRaises(ValueError, mounts.check)
            identity.side_effect = [((41, "I"), (42, "U"))]
            self.assertRaises(ValueError, mounts.check)
            self.assertEqual(verify.call_count, 2)
