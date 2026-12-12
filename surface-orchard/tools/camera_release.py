"""Build an app-only release from a signed, notarized Orchard Camera export."""
import argparse
from hashlib import sha256
from io import BytesIO
import json
import os
from pathlib import Path
import re
import stat
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from camera_archive import BUILD, EXT_PATH, FILES, MAX_BYTES, NAME, unpack
from update_camera_app import VIEWER, check, verify


def archive(files):
    if files.keys() != FILES or sum(map(len, files.values())) > MAX_BYTES or not all(files.values()):
        raise ValueError("Unexpected files in signed app")
    buf = BytesIO()
    with ZipFile(buf, "w", compression=ZIP_DEFLATED) as package:
        for relative, data in sorted(files.items()):
            # No filesystem metadata, resource forks, symlinks or machine paths.
            info = ZipInfo(f"{VIEWER.name}/{relative}", date_time=(2026, 1, 1, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (stat.S_IFREG | (0o755 if "/MacOS/" in relative else 0o644)) << 16
            package.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=9)
    return buf.getvalue()


def package(source, dest):
    team = verify(source / EXT_PATH)
    digest = check(source, team, BUILD)
    if digest.keys() != FILES:
        raise ValueError("Refusing to package unknown bundle content")
    data = archive({p: (source/p).read_bytes() for p in FILES})
    fingerprint = sha256(data).hexdigest()
    dest.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        restored = unpack(data, Path(tmp), fingerprint)
        if check(restored, team, BUILD) != digest:
            raise ValueError("Restored distribution differs from signed app")
        staged = Path(tmp) / NAME
        staged.write_bytes(data)
        os.link(staged, dest / NAME)
    print("Verified app-only archive:", dest/NAME)
    print("SHA-256:", fingerprint)


def signed_installer(source, dest, identity, profile):
    """Explicit maintainer operation. Never issue a certificate or install anything."""
    team = verify(source / EXT_PATH)
    if (not re.fullmatch(r"Developer ID Installer: [^\n\r\x00]+ \(" + re.escape(team) + r"\)", identity)
            or not profile or profile.startswith("-")):
        raise ValueError("Require the app team's Developer ID Installer identity and a Keychain profile")
    identities = subprocess.check_output(["/usr/bin/security", "find-identity", "-v", "-p", "basic"],
                                         text=True, timeout=10)
    if identities.count('"' + identity + '"') != 1:
        raise ValueError("No unique local installer identity. No signing or upload attempted.")
    files = check(source, team, BUILD)
    if files.keys() != FILES:
        raise ValueError("Unexpected release bundle contents")
    dest.mkdir(parents=True, exist_ok=True)
    path = dest / f"OrchardCamera-{BUILD}.pkg"
    if path.exists() or path.is_symlink():
        raise FileExistsError(path)
    with tempfile.TemporaryDirectory(dir=dest) as tmp:
        src = Path(tmp)/source.name
        subprocess.run(["/usr/bin/ditto", source, src], check=True, timeout=90)
        if check(src, team, BUILD) != files:
            raise ValueError("Installer source changed")
        staged = Path(tmp)/path.name
        subprocess.run(["/usr/bin/productbuild", "--component", src, "/Applications", "--sign", identity,
                        "--timestamp", staged], check=True, timeout=300)
        subprocess.run(["/usr/sbin/pkgutil", "--check-signature", staged], check=True, timeout=90)
        result = subprocess.check_output(["/usr/bin/xcrun", "notarytool", "submit", staged, "--wait",
                                          "--keychain-profile", profile, "--output-format", "json"],
                                         timeout=1800)
        if json.loads(result).get("status") != "Accepted":
            raise ValueError("Apple did not accept this installer")
        for op in ("staple", "validate"):
            subprocess.run(["/usr/bin/xcrun", "stapler", op, staged], check=True, timeout=90)
        subprocess.run(["/usr/sbin/spctl", "--assess", "--type", "install", staged], check=True, timeout=90)
        os.link(staged, path)
    print("Signed app-only installer:", path)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--sign-and-notarize-pkg", nargs=2, metavar=("INSTALLER_IDENTITY","KEYCHAIN_PROFILE"),
                        help="explicitly sign and submit an app-only PKG to Apple instead of creating a ZIP")
    args = parser.parse_args()
    if args.sign_and_notarize_pkg:
        signed_installer(args.app.absolute(), args.directory.resolve(), *args.sign_and_notarize_pkg)
    else:
        package(args.app.absolute(), args.directory.resolve())
