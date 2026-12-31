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
   `~/Downloads/OrchardCamera-15.zip`. The source checkout does not include
   an Apple-signed app. A maintainer may supply the archive separately.
2. Quit Orchard Camera and stop clients of the two cameras. Optionally
   run `./orchard install-camera --check` for a preflight without installing.
3. Run `./orchard install-camera`. For another location, append the path
   to the ZIP. Use `./orchard verify-camera` instead for verification only.
   A local `build/releases/OrchardCamera-15.zip` takes precedence over Downloads.
4. Open `/Applications/Orchard Camera.app` and use **Enable Surface Cameras**
   in its application menu. Approve only the intended extension in macOS.
   For builds 12 through 15, the same explicit request is available from the signed-in user:
   `"/Applications/Orchard Camera.app/Contents/MacOS/OrchardCameraViewer" --activate-extension`.
   This does not grant permissions or start a stream. Wait for macOS approval if requested.
   Reopen the viewer after the new version activates. Older entries marked
   terminated and awaiting removal are not additional active cameras.
5. Run `./orchard cameras` for the actual published formats, processing
   choices and orientations. This does not start preview. The expected
   defaults are Enhanced on both, normal front and mirrored rear.

[Build 15](CAMERA.md#video-call-recovery) reports coalesced live frames,
isolates errors when changing cameras and accelerates the rear detail
pass. Its dedicated infrared window never selects
a color camera as a fallback. Use only the attended
[passive infrared still trial](CAMERA.md#one-passive-ir-still).
It is not available on normal or color-only drivers. The installer
does not add the preview driver or authorize an exposure.

Exact build 15 archive SHA-256:
`afc10e7a1d51ce73b1c45b23f64fb7282b525a56444a0dac85bbac080f24698f`.
The installer compares this before extraction, rejects unexpected members,
checks both Apple signatures, the extension identity and entitlements,
the stapled ticket and system policy. A different signed build or even
a repacked ZIP will not match. Do not disable security to make a check pass.

The three commands accept the same optional ZIP path. `verify-camera`
checks only the archive and macOS policy. `install-camera --check` also
requires the qualified idle sensor driver. For a new installation or
upgrade it checks the destination and running clients. For an upgrade
it verifies the old app and active extension, then checks the private
backup location without creating it. The checks use temporary extraction
only. They do not copy to Applications, quit apps or activate an extension.
An already matching app is a no-op, not proof of activation. An actual
installation repeats the checks and verifies the staged copy; filesystem
permissions, available storage and active clients can change after preflight.

## Camera-only kit

A maintainer can provide `OrchardCameraKit-15.zip` instead of asking the
recipient to clone this project. It has the same system and driver
requirements. **Only the inner app and extension are signed and notarized.**
Check the outer SHA-256 with the sender over a trusted channel before
running any script. Do not treat a checksum from inside the ZIP as proof
of its origin. The exact build 15 outer kit SHA-256 is
`aa123d9274393768c00b471f015d86ac28e2eff02b1178c1f1f68ce467e14b9d`.

```sh
shasum -a 256 ~/Downloads/OrchardCameraKit-15.zip
```

If the hash matches, extract it once to a writable folder on the Applications
volume and review the scripts. Leave the inner ZIP intact. Check every file:

```sh
cd ~/Downloads/OrchardCameraKit-15
shasum -a 256 -c SHA256SUMS
```

Stop if any file fails verification. Run `./install-camera` to check
readiness or `./install-camera --verify` to check only the app.
To install, run `./install-camera --install`. Follow steps 4 and
5 above (step 5 needs the source checkout). Keep the extracted folder after
an upgrade: it contains the private rollback copy. Never redistribute that
folder, only the original ZIP. If macOS blocks a script, keep security
settings intact and use the reviewed checkout instead.

## Independent Upgrade

On the recorded independent passive camera **only**, use the full checkout.
With all streams stopped, the viewer closed and no IR approval in progress,
run `./orchard install-camera --independent --check` first. Only if it
reports ready, remove `--check` to install. This upgrades 14 to 15, not
a first install. An already active matching 15 is a no-op. Follow steps
4 and 5 above. This path is not exposed by the standalone kit.

The [independent check](../tools/independent_infrared.py) requires the
qualified mapped driver, no legacy camera service or client, an idle
color pipeline and either unused or cleanly released IR state. The same
boot, service, app inventory and active extension must still match before
the exchange. A partial test or expired timer alone is not a clean release.
It never requests a picture or resets a camera.

## Recovery

Existing recognized builds 4 through 14 need a matching active extension.
The full release can upgrade these directly to 15; intermediate installs
are not required.
An upgrade restores and verifies a separate private backup before an
atomic app exchange. A failed verification during the exchange puts the
old app back. An identical release is not reinstalled. An existing app
with a different signing team or unknown version is not replaced.

To check an earlier ZIP, run `./orchard verify-camera /path/to/OrchardCamera-14.zip`.
These SHA-256 values are for verification only. Renaming a ZIP cannot enable a downgrade.

| App ZIP | SHA-256 |
|---|---|
| 14 | `fad9d227e2fe8740ea65867ecda09c4caecd0bf6426064c8729aa0780316eee4` |
| 13 | `2f70a3f68eb39ee95e384ab44a6d21015f04e83ab7c36bd922f7ed8c180b461b` |
| 12 | `ddb4be66774f15e9dd9f684a023c4cde6ac2097eb54f20b1d88045f8faf8c6a1` |
| 11 | `e1bda46c978afd3636e81681926fa2451ffdcd88b77dd704a5c66dce3aca3265` |
| 10 | `486d3f7ea572ff27a48bfd25f07a2bb02a88c5450408ad08fbfa829a91c82033` |
| 9 | `16df0cc4b2b0355c8dc18ab0ecd40571935fad11a9e5a8c29bcb25a7fc4e70f4` |
| 8 | `8d2fa7552009d1a5e209dda940a149b5588a839ea2320438571afca18f6fc3ea` |

On a first install, a failed final policy check removes only the unchanged
app just installed. A concurrent replacement or modified app is left for
review. Quarantine metadata from the downloaded archive is preserved.

App installation does not activate the system extension, start capture,
write EFI, replace a kernel driver, change login items or restart macOS.
If activation is pending, compare the active and installed versions in
`./orchard`. Do not repeatedly request activation. Keep the prior signed
app in the printed private backup directory. Before activation it can be
restored in Finder with the viewer closed. After activation an older host
does not automatically downgrade the extension. Do not delete system
extension files; use the macOS extension controls and a matching signed
release. For a picture-quality issue, use **Original** or change **Mirror**.

## Orchard menu

On an Intel Mac already provisioned with Orchard Wi-Fi, the login agent,
its radio helpers and Xcode, inspect this checkout and run as the desktop user:

```sh
./orchard install-menu
```

This builds the menu locally with Swift, runs seven offline policy tests
(including a delayed Keychain simulation),
checks the existing launch path and both executable identifiers, keeps a
verified previous copy and atomically swaps the menu for **next launch**.
It does not restart the agent, join a network, request a password, open
Bluetooth, create a privileged helper or enable a driver. Local ad hoc
signatures check integrity, not publisher identity. Use only reviewed
source. For immediate activation or rollback, see [daily use](DAILY-USE.md#auto-join-after-login-or-wake).

The [Link test profile](FUSION.md#retained-radio-handoff) is recognized
only as a matching GPU, camera and radio set. The menu displays manual
startup status without scanning, powering the radio or joining at login.
This does not change the automatic policy on the normal station.

The [Sync](FUSION.md#sync) radio and the earlier [Auto](FUSION.md#auto)
radio are the two independent USB builds recognized on 24G720. Their
power preference does not require a GPU or a camera driver. The menu
rejects a different UUID, a different macOS build or a competing mapper.
It does not issue the manual policy command. On this machine the two
local menu builds agreed, all seven offline checks passed, and the
previous executable was verified after the next-launch swap. The running
agent was not restarted; login on the new driver is still untested.

On the exact [binding-12 station](NATIVE-WIFI.md#native-startup-trial),
**Turn On Wi-Fi at Login** defaults to enabled. It requires the
station to have been started separately. A single driver snapshot
decides both menu mode and login eligibility. A failed metadata read
gets two more chances, after 2 and 6 additional seconds. A returned
but unsupported or mixed set is final. Sleep cancels pending work;
wake can refresh the menu, not request power. Opening the saved list
cannot grant eligibility. On a missing recheck it discards the list
and keeps the last verified mode; a changed mode withdraws approval.

The menu checks for a published Marvell port at 0, 2, 5 and 10 seconds,
then every 15 seconds from 20 through 230 seconds after identifying
the daily driver. The four-minute limit covers the 180-second startup
wait and 20-second publication check. Checks do not wait for the icon
refresh. A missing port before publication does not call CoreWLAN.
After publication, disappearance or a different port cancels the attempt.
Only one readiness check can be pending. The December 19 update samples
an off interface twice, 250 ms apart, checking driver identity, the native
port and CoreWLAN service. If the service is still starting, it defers
the decision to the next scheduled observation. An already-on interface
does not need a request. A stale or cancelled observation cannot authorize
power, and the final check is still subject to the login deadline.
The menu requests power at most
once per boot and never selects a network, powers up after sleep or
runs a privileged command. An already linked interface observed during
the checks consumes the decision and cancels pending work.
Manual power-off after that decision is respected across menu restarts.
A loaded GTX qualification or radio-mapper driver blocks the power
request. This does not start a lab driver during normal boot.

On the binding-6/7 native Wi-Fi trial, the menu delegates network
selection to **Wi-Fi Settings...** instead of offering disabled Orchard
scan and join commands. The update recognized the attached binding-6
port as disconnected on 24G720. The six command-line checks and separate
`--test-radio-menu` fixture passed. The per-user executable and backup
were verified on disk with the agent and station unchanged. This does
not confirm the presence of a usable Apple network list.

`./orchard audio` reports the controller state, connected and disconnected
AirPods-name counts, Bluetooth audio output count and whether the default
output is Bluetooth. These are separate observations. No device names or
addresses are printed. This does not play audio or prove the selected pair
owns the output. No powered controller means the menu cannot reconnect it.

## Boot checks

`./orchard startup` checks the [normal station and dual cameras](NATIVE-WIFI.md#normal-station-recovery)
on a marked normal boot or the previous radio policy on a fallback.
Use `./orchard check-normal-boot` to include the current station link
and IPv4. The corresponding USB command is `./orchard check-native-boot`.
`./orchard gpu` and `./orchard airdrop` check local
prerequisites, without a GPU launch or a file transfer. They provide
diagnostics, not installations.

For an offline build, [`./orchard verify-gpu "$KEXT"`](NVIDIA-RESEARCH.md#offline-driver-checks)
checks the exact GP106 trial binary and its BootKC imports. No USB stick
or private boot profile is required.

Only on the original test Surface, with its previously provisioned Kingston,
mounted internal Ubuntu volume, local driver profiles and recovery manifest:

```sh
./orchard check-video-boot "$KINGSTON_MOUNT" "$INSTALLED_UBUNTU_MOUNT"
```

This is read-only. It verifies the independent `video.cfg`, GRUB, the recovery
files, the OpenCore settings and the exact color camera and normal radio
builds. It then checks the **running** desktop separately. Exit 77 means
the media passed but at least one running component differs; exit 1 means
the check itself failed. Exit 0 cannot prove the boot disk, physical video,
radio traffic or AirPods audio. Do not substitute the original `devices.cfg`,
which includes the [retired radio trial](NATIVE-WIFI.md#startup-panic).

This fallback pairs the dual color driver (no IR probe) with the previously
tested, count-only Marvell firmware path. It does not add network names or
Apple Wi-Fi. The recorded configuration passed readback, not a combined
runtime test. Kingston GRUB defaults to Ubuntu after 30 seconds, **before**
OpenCore's five-second picker. Do not assume an unattended reboot will
reach macOS. The public package does not include private profiles or firmware.

## Normal video rehearsal

On the original private checkout only, as the desktop user, run:

```sh
./orchard review-normal-video
```

This **does not inspect or change the internal ESP**. It recreates the
recorded normal camera profile under a disposable private directory. A
second copy of the USB boot configuration is not suitable for this job:
its launcher is disabled and it cannot change the boot default. The
rehearsal instead preserves the internal launcher, five-second picker,
radio, Intel display and GPU-off settings. The existing standard-field
job only targets the older front-only driver. The dual driver defaults to
the full front field without that job.

On the local 24G720 archives the only difference between the two 385-file
trees was the signed camera executable. The two loaders and recovery
configuration passed the same recognition check used by the Linux undo
tool. The rehearsal verified the camera-disabled configuration with the
dual executable still present, then restored the exact front-only tree.
The three recorded OpenCore 1.0.6 validator findings did not change.
No USB, EFI mount, reboot, firmware transfer or administrator access
is required. There is no install option.

Success is **not boot approval**. For a front-only system with the
earlier radio, the camera-only path requires an attended
`video.cfg` boot with both physical previews, Wi-Fi traffic and Bluetooth
audio, then recheck the actual ESP and independent rollback media.
Do not replace the boot configuration or use the retired radio trial.

### Promote dual video

**Historical camera-only path.** Do not use this on the installed
[normal station pair](NATIVE-WIFI.md#normal-station-recovery). It
specifically requires the older radio and configuration.

The local maintenance tool has two additional actions on the recorded
Surface. These are **not** part of installation or the rehearsal. The
current internal installation has not been changed by these tests.

1. With AC, the separate en1 connection and the verified recovery stick,
   boot `configfile /video.cfg` at Kingston GRUB. Neither `devices.cfg`
   nor the optional scan-list and native station trials qualify.
2. On the same boot, preview the full front and rear in turn, stop both,
   quit camera clients and check Bluetooth audio. Verify traffic over
   Marvell with `python3 tools/surface_orchard.py --test-wifi-https` after
   connecting. A working USB connection does not count.
3. Check `./orchard startup` and `./orchard check-video-boot "$KINGSTON" "$INSTALLED_UBUNTU"`.
   A maintainer must identify and mount the recorded internal ESP separately.
   Run `python3 tools/normal_camera_warmup.py check "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"`
   on the read-only mount first. Do not infer the ESP or volume names.
4. Only after the physical checks, saved work, independent rescue and
   remounting the verified ESP writable, the explicit operation is
   `python3 tools/normal_camera_warmup.py dual "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU" --verified-previews-wifi-audio`.
   This confirmation is not inferred from IORegistry. The tool repeats
   media, launch, version, signature and idle checks before swapping one
   executable. It neither mounts a disk nor reboots.

For an exact reversal use `restore-front` in place of `dual` without the
confirmation option, with the original archives and verified media.
If the new camera prevents startup, the independent `configfile /normal.cfg`
rescue does not load the camera driver. The existing Linux undo recognizes
the same configuration and can disable the camera. The fixture exercised
signature failure after the swap, rollback, and rejection of unrelated
radio and camera builds. Those tests did not write a live ESP.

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

After committing the exact release pin and installer sources, use the
following from a reviewed checkout to make the camera-only kit:

```sh
python3 -BEs tools/camera_kit.py build/releases/OrchardCamera-15.zip build/releases
```

This reads seven named files from the current Git commit, checks local
copies against those blobs, verifies the exact signed application and
stores those bytes with a file list. No recursive checkout copy, Git
history, trial profiles, firmware, login agents or developer credentials.
Compare the outer SHA-256 from an independent build before distribution.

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
