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

    def test_team_scope_in_profile_never_widens_executable_identity(self):
        team = self.ent[f.TEAM]
        authorization = {f.TEAM: team, f.APP: team + ".*"}
        for group in ({}, {f.GROUP: [team + ".*"]}):
            profile = self.profile | {"Entitlements": authorization | group}
            self.assertEqual(f.identity(self.info, profile, self.ent, self.now), team)
            for change in ({f.APP: team + ".*"}, {f.APP: team + ".other"},
                           {f.GROUP: [team + ".*"]}, {f.GROUP: ["group.unrelated"]}):
                with self.subTest(change=change), self.assertRaises(ValueError):
                    f.identity(self.info, profile, self.ent | change, self.now)
        for bad in ("*", "OTHER00001.*", team + ".other", team + ".orchard*"):
            profile = self.profile | {"Entitlements": authorization | {f.APP: bad}}
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                f.identity(self.info, profile, self.ent, self.now)
