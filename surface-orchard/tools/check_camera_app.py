"""Compile the viewer and embedded extension in isolation. Never launch or install them."""
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
from tempfile import TemporaryDirectory

from camera_archive import EXT_PATH, FILES, VIEWER
from front_camera_identity import IDENTIFIER
from native_layout import load_commands
from update_camera_app import inventory

ROOT = Path(__file__).resolve().parents[1]
UNSIGNED = {p for p in FILES if not p.endswith(("/CodeResources", "/embedded.provisionprofile"))}


def verify(app):
    files = inventory(app)
    if files.keys() != UNSIGNED:
        raise ValueError(f"Unexpected unsigned camera bundle: {files.keys() ^ UNSIGNED}")
    builds = set()
    for bundle, identifier, kind, executable in (
        (app, IDENTIFIER.removesuffix(".front"), "APPL", "OrchardCameraViewer"),
        (app / EXT_PATH, IDENTIFIER, "SYSX", "OrchardFrontExtension"),
    ):
        contents = bundle / "Contents"
        info = plistlib.loads((contents / "Info.plist").read_bytes())
        expected = {"CFBundlePackageType": kind, "CFBundleExecutable": executable,
                    "CFBundleIdentifier": identifier, "LSMinimumSystemVersion": "15.0"}
        if any(info.get(k) != v for k, v in expected.items()):
            raise ValueError(f"Unexpected bundle metadata: {kind}")
        if kind == "APPL":
            if info.get("CFBundleIconFile") != "OrchardCamera.icns" or not info.get("NSCameraUsageDescription"):
                raise ValueError("Missing viewer icon or camera use description")
        elif info.get("CMIOExtension", {}).get("CMIOExtensionMachServiceName") != IDENTIFIER:
            raise ValueError("Unexpected unsigned CMIO service name")
        builds.add(info["CFBundleVersion"])
        data = (contents / "MacOS" / executable).read_bytes()
        # Thin x86_64 MH_EXECUTE, including the app entry point, without
        # an embedded code signature. Never run it for a packaging check.
        if len(data) < 32 or struct.unpack_from("<4I", data) != (0xfeedfacf, 0x01000007, 3, 2):
            raise ValueError(f"Unexpected executable: {kind}")
        commands = {cmd for cmd, _ in load_commands(data, 0)}
        if 0x80000028 not in commands or 0x1d in commands:
            raise ValueError(f"Missing entry point or unexpected code signature: {kind}")
    if len(builds) != 1 or not next(iter(builds)).isdecimal():
        raise ValueError("Viewer and extension must have matching numeric build numbers")


def main():
    (ROOT / "build").mkdir(exist_ok=True)
    with TemporaryDirectory(dir=ROOT / "build", prefix="camera-check.") as scratch:
        work = Path(scratch)
        for folder in ("core", "cmio", "include", "viewer"):
            shutil.copytree(ROOT / "camera" / folder, work / folder)
        shutil.copyfile(ROOT / "camera/project.yml", work / "project.yml")
        subprocess.run(["xcodegen", "generate", "--spec", "project.yml"], cwd=work, check=True, timeout=90)
        subprocess.run(["/usr/bin/xcodebuild", "-quiet", "-project", "OrchardCamera.xcodeproj",
                        "-scheme", "OrchardCamera", "-configuration", "Release", "-jobs", "1",
                        "-destination", "platform=macOS,arch=x86_64", "-derivedDataPath", work / "derived",
                        "-disableAutomaticPackageResolution", "-skipPackageUpdates", "DEVELOPMENT_TEAM=",
                        "CODE_SIGNING_ALLOWED=NO", "CODE_SIGNING_REQUIRED=NO", "build"],
                       cwd=work, check=True, timeout=1800)
        verify(work / "derived/Build/Products/Release" / VIEWER.name)
    print("Unsigned x86_64 viewer and embedded camera extension verified. No launch or installation.")


if __name__ == "__main__":
    main()
