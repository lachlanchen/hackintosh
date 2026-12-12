# Orchard Camera installation

The ZIP contains the **notarized Intel viewer and Core Media IO extension**.
It is not a kernel driver, EFI, firmware bundle, graphics stack or a way to
turn Ethernet into AirDrop. Do not import someone else's boot partition.

## One command

Use a regular desktop account, not sudo. The checked installation path
requires Intel macOS 15.7.7 build 24G720, Python 3.9+, Apple command line
tools, an idle, recognized Orchard continuous-camera driver and a writable
Applications folder. The rear requires the dual-video driver. The front
requires the matching signing team. Check the [hardware record](CAMERA.md)
and run `./orchard` first. A stock machine without the sensor driver cannot
use the app alone. Never enable the [retired network trial](NATIVE-WIFI.md#startup-panic).

1. From the `surface-orchard` project directory, put the release ZIP in
   `~/Downloads/OrchardCamera-8.zip`. The source checkout does not include
   an Apple-signed app. A maintainer may supply the archive separately.
2. Quit Orchard Camera and stop clients of the two cameras.
3. Run `./orchard install-camera`. For another location, append the path
   to the ZIP. Use `./orchard verify-camera` instead for verification only.
   A local `build/releases/OrchardCamera-8.zip` takes precedence over Downloads.
4. Open `/Applications/Orchard Camera.app` and use **Enable Surface Cameras**
   in its application menu. Approve only the intended extension in macOS.
   Reopen the viewer after the new version activates. Older entries marked
   terminated and awaiting removal are not additional active cameras.
5. Run `./orchard cameras` for the actual published formats, processing
   choices and orientations. This does not start preview. The expected
   defaults are Enhanced on both, normal front and mirrored rear.

Exact build 8 archive SHA-256:
`8d2fa7552009d1a5e209dda940a149b5588a839ea2320438571afca18f6fc3ea`.
The installer compares this before extraction, rejects unexpected members,
checks both Apple signatures, the extension identity and entitlements,
the stapled ticket and system policy. A different signed build or even
a repacked ZIP will not match. Do not disable security to make a check pass.

## Recovery

Existing recognized builds 4 through 7 need a matching active extension.
An upgrade restores and verifies a separate private backup before an
atomic app exchange. A failed verification during the exchange puts the
old app back. An identical release is not reinstalled. An existing app
with a different signing team or unknown version is not replaced.

App installation does not activate the system extension, start capture,
write EFI, replace a kernel driver, change login items or restart macOS.
If activation is pending, compare the active and installed versions in
`./orchard`. Do not repeatedly request activation. Keep the prior signed
app in the printed private backup directory. Before activation it can be
restored in Finder with the viewer closed. After activation an older host
does not automatically downgrade the extension. Do not delete system
extension files; use the macOS extension controls and a matching signed
release. For a picture-quality issue, use **Original** or change **Mirror**.

## Maintainers

Use the [authorized release workflow](CAMERA.md#installed-notarized-viewer-and-scene-trial-2026-12-03).
After successful signing, notarization and stapling, run:

```sh
python3 tools/camera_release.py "$release/Orchard Camera.app" build/releases
```

Only the 11 expected app files are included. Extraction must restore
identical hashes and pass distribution checks. The archive is never
overwritten. Publish the reviewed hash with the installer source. Rebuilding
with a different signature or timestamp creates a different release.

For a future app-only installer, a maintainer authorized to use **both**
a local Developer ID Installer identity for the app team and a preconfigured
notary Keychain profile may explicitly sign and submit a separate PKG:

```sh
python3 tools/camera_release.py "$release/Orchard Camera.app" build/releases \
  --sign-and-notarize-pkg "$INSTALLER_IDENTITY" "$NOTARY_PROFILE"
```

This invokes Apple's [packaging workflow](https://developer.apple.com/forums/thread/701581),
not a driver installation script. It checks the package signature and requires
notary acceptance, stapling and policy assessment. No package has been signed
on the test Surface; the verified format here is ZIP. Do not bypass installer
signing, put key material in Git or upload the private build directory.
