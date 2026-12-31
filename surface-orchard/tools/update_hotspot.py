"""Swap the two verified local Hotspot builds without launching either one."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from fusion_state import require
from review_normal_video import private_folder
from update_camera_app import exchange, inventory

TARGET = Path.home() / "Applications/Orchard Hotspot.app"
BINARY = "Contents/MacOS/OrchardHotspot"
NINE = {
    "Contents/_CodeSignature/CodeResources": "6686de10a28a2fe11b36cbb86dcbacc827cfc4ea116b4dabf1845e5aee629e9b",
    BINARY: "1d01462d4421f32fe99a21315b2c2f402c93f2291edf9ddca0f178a452e27a9f",
    "Contents/Info.plist": "d97baa07decfd63605b6ce26e244945f2b6fb4ae78098a7684b612c14ad612a7",
}
TEN = NINE | {
    BINARY: "11e3b3dec52a5fe5dc2f994cd0f6906ed82573e4a298d67c0d99a3cb3de64032",
    "Contents/Info.plist": "2a4f186e94d78150eaa51ae4b615422cfb04aed7dbd047241129714ae195ac24",
}
ELEVEN = TEN | {
    BINARY: "90c4bef1a82d2b7196807e1a7b1642e40d65ac7407a9cd77fddcba2bf3568ecb",
    "Contents/Info.plist": "65ab5b738309a6195383d3537907c837f37b7e8efc4aa4f0ee07cdbda06244d6",
}
TWELVE = ELEVEN | {
    BINARY: "99773c498399792a4fd95f1a9477b59c07fe2c06c3ab79aea3f28c1d21a3e3e2",
    "Contents/Info.plist": "2ee8b1bcc32d9f7b1b48d5de8271946443a7864324c72cd0e3a20d99152a4d81",
}
THIRTEEN = TWELVE | {
    BINARY: "e778ddd32451083283ba31359fffc25614a45525fa88d428d28c8bbe78de9014",
    "Contents/Info.plist": "641d825ad25b24e138a3470d6f7a1e82bc0d51c05e4b06f550bb9baa14cad813",
}
FOURTEEN = THIRTEEN | {
    BINARY: "47de9390ad872f5be75eba0b3b3277fce9c5395efe891ced5b18f5983e68888c",
    "Contents/Info.plist": "56b45c3c2bf82000de5f57e84380b8c6cf834dfa137ced75f00322abd3912b92",
}


FIFTEEN = FOURTEEN | {
    BINARY: "0d48d14b1d84606ce7369355b8d244a4fc866fe30722526b0d8e64db4a7b50d3",
    "Contents/Info.plist": "e7fe6458333c6f1a3b924a1e4cf0ad6215703292c65a142c4d27a68245171434",
}


SIXTEEN = FIFTEEN | {
    BINARY: "25244d8b5a7bca8eecc45a7f7b203995db36d2bc0c6437dfcbd50981f05d0a75",
    "Contents/Info.plist": "aec2dcb11d8a7419c5ebd83bdf1ad388ce81b10e0bfe202808dc84edf37bf572",
}


SEVENTEEN = SIXTEEN | {
    BINARY: "b432fdac4043950a67e6063026facc2e1df071322825985e06c578d5692204e2",
    "Contents/Info.plist": "cff592f7719885e7eeef22b386419c98bcb35d4143d68b15d484c34c00396c68",
}


EIGHTEEN = SEVENTEEN | {
    BINARY: "bdeeb2ee0bd1f75f26c9b9bfdb134bd7859e0d087972b1184b6e68022b180409",
    "Contents/Info.plist": "a20026ce5aa943fc29c31058bbdd0a5766b391b409ff504173c1cf8b4d20ac29",
}


NINETEEN = EIGHTEEN | {
    BINARY: "bff2b04dd7e89454dff2a2eacb59a31361d2e94c83f106dbaf10fd00036aff3d",
    "Contents/Info.plist": "9fa1efa3a6d4be9204d9c170dfb78302c6fabbb3d8648532c261a5cf50bb22ae",
}


TWENTY = NINETEEN | {
    BINARY: "4f9d36769607656637d26b09201cb1b8a76e94315dc63f28e08eb0a7d0694097",
    "Contents/Info.plist": "8d4cd02d49aea88ff3356d694e16f80dba2ba2c11d0fd1a3bb25a31ccc0a3099",
}

TWENTY_ONE = TWENTY | {
    BINARY: "467764db0085623afe6e255b73d0e57fc4c001715f80ae54d8c59a0da2074f6f",
    "Contents/Info.plist": "e382cd94a85ab851d947f4c16a0dc79ddc245303ba66871ec9b6f9533ff98327",
}

TWENTY_TWO = TWENTY_ONE | {
    BINARY: "5a6f8e12a433f16af0012c05c15fae0e31c095ccd1ea497cebf4f9224e67311c",
    "Contents/Info.plist": "0f72f03d45b49c8cb908a79d5913451b645ba098f040ed3f64984e1155f327ca",
}


TWENTY_THREE = TWENTY_TWO | {
    BINARY: "a8bad7d70447f33549cb3ee12eb9db58edfbaf61eea8b9bb217fe97709bc9f91",
    "Contents/Info.plist": "eb358755ecd309e5396c77c05d768dd969e35e08c1c1f1d5612f5966458073ec",
}


def check(path, pins):
    require(path.resolve(strict=True) == path and path.stat().st_uid == os.getuid() and
            inventory(path) == pins, "Unexpected Hotspot bundle")
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", path], check=True, timeout=10)
    require(inventory(path) == pins, "Hotspot bundle changed")


def idle():
    require(subprocess.run(["/usr/bin/pgrep", "-x", "OrchardHotspot"],
                           capture_output=True, timeout=5).returncode == 1, "Quit Orchard Hotspot first")


def update(pair, *, restore=False, apply=False, previous=False, burst=False, send=False, from_version=None):
    versions = {9: NINE, 10: TEN, 11: ELEVEN, 12: TWELVE, 13: THIRTEEN,
                14: FOURTEEN, 15: FIFTEEN, 16: SIXTEEN, 17: SEVENTEEN, 18: EIGHTEEN, 19: NINETEEN,
                20: TWENTY, 21: TWENTY_ONE, 22: TWENTY_TWO, 23: TWENTY_THREE}
    require(sum((previous, burst, send, from_version is not None)) <= 1, "Choose one Hotspot release pair")
    version = from_version if from_version is not None else (12 if send else 11 if burst else 9 if previous else 10)
    require(type(version) is int and version in versions and version+1 in versions, "Unknown Hotspot release")
    pending = private_folder() / f"hotspot-{version}-rollback"
    before, after = versions[version], versions[version+1]
    if restore:
        before, after = after, before
    check(TARGET, before)
    retained = os.path.lexists(pending)
    if retained:
        require(pending.resolve(strict=True) == pending and pending.stat().st_uid == os.getuid()
                and inventory(pending) == after, "Unexpected Hotspot swap directory")
    if restore:
        require(not pair and retained, "Need the exact original Hotspot backup")
    else:
        require(len(pair) == 2, "Need two builds")
        for path in pair:
            check(path, after)
        require(not (pair[0]/BINARY).samefile(pair[1]/BINARY), "Need independent builds")
    if not apply:
        return
    idle()
    if not retained:
        with tempfile.TemporaryDirectory(dir=pending.parent) as tmp:
            candidate = Path(tmp)/TARGET.name
            shutil.copytree(pair[0], candidate, symlinks=True)
            check(candidate, after)
            exchange(candidate, pending, exclusive=True)
    check(TARGET, before)
    require(inventory(pending) == after, "Hotspot staging changed")
    idle()
    exchange(TARGET, pending)
    try:
        check(TARGET, after)
        require(inventory(pending) == before, "Rollback readback failed")
    except BaseException:
        exchange(TARGET, pending)
        raise


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("builds", type=Path, nargs="*")
    parser.add_argument("--apply", action="store_true")
    parser.add_argument("--restore", action="store_true")
    release = parser.add_mutually_exclusive_group()
    release.add_argument("--previous", action="store_true", help="select the 9 to 10 pair instead")
    release.add_argument("--burst", action="store_true", help="select the 11 to 12 pair instead")
    release.add_argument("--send", action="store_true", help="select the 12 to 13 pair instead")
    release.add_argument("--from-version", type=int, help="select a reviewed pair by its lower build number")
    args = parser.parse_args()
    update([p.absolute() for p in args.builds], restore=args.restore, apply=args.apply,
           previous=args.previous, burst=args.burst, send=args.send, from_version=args.from_version)
    print("Hotspot files verified." if not args.apply else "Hotspot app swapped and read back. No join.")
