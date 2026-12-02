"""Derive the kernel client allowlist from a provisioned, signed macOS camera extension."""
from datetime import datetime, timezone
from pathlib import Path
import plistlib
import re
import subprocess
import sys

IDENTIFIER = "art.lazying.orchard-camera-viewer.front"
APP = "com.apple.application-identifier"
TEAM = "com.apple.developer.team-identifier"
GROUP = "com.apple.security.application-groups"
SANDBOX = "com.apple.security.app-sandbox"


def identity(info, profile, ent, now):
    team = ent.get(TEAM)
    if not isinstance(team, str) or not re.fullmatch("[A-Z0-9]{10}", team):
        raise ValueError("No exact signing team")
    full = team + "." + IDENTIFIER
    expires = profile.get("ExpirationDate")
    allowed = profile.get("Entitlements", {})
    # A profile authorizes a namespace; the executable must claim the single exact identity.
    # macOS team-prefixed groups are authenticated by the signing team, not by a group
    # entry in the profile. This is not applicable to groups beginning with "group.".
    if not (info.get("CFBundleIdentifier") == IDENTIFIER and info.get("CFBundlePackageType") == "SYSX"
            and info.get("CFBundleExecutable") == "OrchardFrontExtension"
            and info.get("CMIOExtension", {}).get("CMIOExtensionMachServiceName") == full
            and "OSX" in profile.get("Platform", []) and profile.get("TeamIdentifier") == [team]
            and isinstance(expires, datetime) and expires.replace(tzinfo=timezone.utc) > now
            and allowed.get(APP) in (full, team + ".*") and allowed.get(TEAM) == team
            and ent.get(APP) == full and ent.get(GROUP) == [full] and ent.get(SANDBOX) is True):
        raise ValueError("Require the matching unexpired macOS extension profile, app ID and app group")
    if set(ent) - {APP, TEAM, GROUP, SANDBOX, "com.apple.security.get-task-allow",
                   "com.apple.security.temporary-exception.iokit-user-client-class"}:
        raise ValueError("Unexpected entitlement on production camera extension")
    if ent.get("com.apple.security.get-task-allow", False) is not False:
        raise ValueError("Debug camera extension not permitted")
    if ent.get("com.apple.security.temporary-exception.iokit-user-client-class") != ["OrchardFrontVideoClient"]:
        raise ValueError("IOKit access is not confined to the fixed camera client")
    return team


def verify(bundle):
    contents = bundle / "Contents"
    info = plistlib.loads((contents / "Info.plist").read_bytes())
    def run(*args):
        return subprocess.run(args, check=True, capture_output=True, timeout=20)
    profile = plistlib.loads(run("/usr/bin/security", "cms", "-D", "-i",
                                 contents / "embedded.provisionprofile").stdout)
    ent = plistlib.loads(run("/usr/bin/codesign", "-d", "--entitlements", "-", bundle).stdout)
    team = identity(info, profile, ent, datetime.now(timezone.utc))
    requirement = f'anchor apple generic and identifier "{IDENTIFIER}" and certificate leaf[subject.OU] = "{team}"'
    run("/usr/bin/codesign", "--verify", "--strict", "-R=" + requirement, bundle)
    desc = run("/usr/bin/codesign", "-d", "--verbose=4", bundle).stderr
    flags = re.search(rb"\bflags=0x([\da-fA-F]+)\(", desc)
    if not flags or not int(flags[1], 16) & 0x10000:
        raise ValueError("Hardened runtime is required")
    return team


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit("usage: front_camera_identity.py SIGNED.systemextension")
    try:
        print(verify(Path(sys.argv[1])))
    except (OSError, ValueError, subprocess.SubprocessError) as exc:
        raise SystemExit("Cannot authorize this camera extension: " + str(exc))
