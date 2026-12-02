from copy import deepcopy
from datetime import datetime, timedelta, timezone
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import front_camera_identity as f


class FrontIdentityTests(unittest.TestCase):
    def setUp(self):
        self.now = datetime.now(timezone.utc)
        team = "TEST000001"
        full = team + "." + f.IDENTIFIER
        self.info = {"CFBundleIdentifier": f.IDENTIFIER, "CFBundlePackageType": "SYSX",
                     "CFBundleExecutable": "OrchardFrontExtension",
                     "CMIOExtension": {"CMIOExtensionMachServiceName": full}}
        self.ent = {f.TEAM: team, f.APP: full, f.GROUP: [full], f.SANDBOX: True,
                    "com.apple.security.temporary-exception.iokit-user-client-class": ["OrchardFrontVideoClient"]}
        self.profile = {"Platform": ["OSX"], "TeamIdentifier": [team],
                        "ExpirationDate": self.now + timedelta(days=1), "Entitlements": deepcopy(self.ent)}

    def test_only_exact_extension(self):
        self.assertEqual(f.identity(self.info,self.profile,self.ent,self.now), "TEST000001")
        for patch in [{f.APP: "TEST000001.*"}, {f.SANDBOX: False}, {f.GROUP: []},
                      {f.TEAM: "BAD"}, {"com.apple.security.get-task-allow": True},
                      {"com.apple.security.cs.disable-library-validation": True},
                      {"com.apple.security.temporary-exception.iokit-user-client-class": ["Other"]}]:
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                f.identity(self.info,self.profile,self.ent | patch,self.now)

    def test_reject_unrelated_profiles(self):
        for patch in [{"Platform": ["iOS", "xrOS"]}, {"ExpirationDate": self.now},
                      {"TeamIdentifier": []}, {"Entitlements": {}}]:
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                f.identity(self.info,self.profile | patch,self.ent,self.now)
