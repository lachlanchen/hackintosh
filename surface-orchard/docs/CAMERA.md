# Surface Book 2 cameras on macOS (Orchard Camera)

Status: **bring-up in progress**. Milestones are reported separately:

| Milestone | State |
|---|---|
| Hardware map from ACPI | done (below) |
| `OrchardCamera.kext` builds, links against 24G720 | done |
| Legacy auxiliary kext | attached on the recovery boot, absent on the measured front-scene boot |
| Front sensor identity probe | passed on physical CAMF on 24G720: OV5693 chip ID 0x5690, shutdown readback succeeded |
| Orchard Camera viewer | [Build 14](#independent-passive-infrared) installed and active on Wake and plain boot; enhanced front and rear advertised, rear mirrored. |
| Sensor power-up and OV5693 chip id over I2C | confirmed; the owner observed the white indicator during the frame test |
| CSI-2 frames received by CIO2 DMA | unbinned crop returned one complete 640 x 480 sensor-generated test frame; the binned trial did not |
| Image processing to a usable picture | visible OV5693 scene at 2 fps on warmup; continuous USB trial delivered 640 x 480 at 24 fps with standard framing |
| macOS camera (CMIO extension) usable by FaceTime/Zoom/Chrome | [enhancement and rear mirror](#camera-processing) confirmed by property readback; other apps unverified |
| Rear OV8865 | physical ID, RAW10 bars and shutdown passed; owner confirmed live scene on devices.cfg |
| Infrared OV7251 | [White indicator and guarded standby ID 0x7750](#white-indicator-and-passive-standby-trial) and [physical vertical bars](#ir-vertical-pattern) passed. [Independent passive still](#independent-passive-infrared) prepared, not yet demonstrated. |

## Independent passive infrared

The [Plus profile](FUSION.md#plus) and [Relay](FUSION.md#relay) separate the infrared check from
the GTX and Marvell sequences. Auto and the internal loader do **not**
gain this operation. No boot captures an infrared scene. The IR emitter
is not used. A passive monochrome still needs ambient light and is not
a video stream, depth map or authentication service.

At the Surface, with work saved, AC connected, screen visible and both
lights off, close all camera clients. Choose **one** of these paths from
idle, never both on the same boot.

**Wake, December 29, 24G720.** The white indicator cycle, OV7251 standby
with SC_REG5 zero and the sensor's vertical bars passed. The final state
showed a cancelled ticket and clean color shutdown. Opening color video
can cancel an unused ticket. Neither a bar pattern nor the stopped RGB
stream is evidence of an infrared scene. Do not request another exposure
on that boot.

**December 29, plain boot.** Build 14 advertised both enhanced color
streams at 24 fps (front 640 x 480 normal, rear 800 x 600 mirrored).
These are formats, not observed frame rates. No camera was opened.
The passive driver is absent on this profile.

On this desktop, three read-only timings put the cost of one set of
launcher queries at about 0.59 s, excluding any hardware response.
The launcher now verifies each intermediate state once just before the
next command instead of repeating those queries three extra times.
An unexpected transition, changed boot or camera, or a cancelled dialog
still stops the sequence. The final permission and release checks
remain separate. This saves an estimated 1.8 s on this machine; it does
not explain previous cancellations or change either driver deadline.

**Build 14.** The [attended launcher](../tools/independent_infrared.py)
now starts a separate *mode* of the same viewer, not a second app.
Quit it before starting. The [window](../camera/viewer/main.swift)
selects exactly one IR endpoint. A missing or duplicate endpoint,
unplug or refresh cannot silently switch the window to RGB. It requires
the same process throughout, a current driver approval and an explicit
click on **Still**. Ordinary app launch and video calls continue to use
the existing selection and Enhanced processing.

The [guarded upgrade](DISTRIBUTION.md#independent-upgrade) verified the
restored build 13 backup. macOS activated notarized build 14 without a
restart. Its active extension advertised front 640 x 480 and rear 800 x
600 at 24 fps, plus locked 640 x 480 IR. LaunchServices opened the unique
standby process and it quit without opening a camera client or changing
the measured driver state. This tested neither a new call nor an IR scene.

**Host result, December 29, 24G720.** The on-screen launcher passed
closed stdin to the actual camera helpers as well as the console probe.
The helpers require a foreground terminal even when all decisions are
made with buttons. The first attempt stopped before the light. Retaining
the foreground terminal for device actions fixed this; only the preflight
uses closed input. No confirmation is typed on the user's behalf.

On this boot, the indicator check, OV7251 standby with output pads
disabled and the vertical pattern all passed. Still approval did not
complete. The final driver state was `tested`, not `armed`; no scene was
confirmed. Both color streams reported idle. Do not repeat the sequence.
The call diagnostic now recognizes the recorded independent video
builds, including an inert legacy kext with neither service nor client.
This does not authorize an extension replacement or count as a video call.

**Relay and Host, on-screen buttons.** Before boot, build the additional helpers
with `python3 -B tools/build_ir_local.py` using Apple clang 21.0.0 on the
recorded Mac. It checks two builds against their pins and runs the
decision tests without presenting dialogs, installing or using a sensor.
The Relay preflight checks the pair. After login an attended operator
with local administrator authorization can use
`./orchard infrared --local-still`. No Terminal answers are needed.
On build 14 the IR device is preselected. On older builds select
**Surface Infrared Camera** in Orchard Camera. Leave it stopped
and approve the white indicator check. Proceed only if the white light
alone came on and went out. After test bars check both lights are out,
approve a single still and immediately click **Still** once in the viewer.
Do not wait for a countdown on older builds. The driver allows at
most 30 seconds from approval and 60 seconds from the test pattern,
whichever ends first. Check the still and that the light goes out.
Default Cancel, a timeout, a changed user or a locked console at either
check stops the sequence. No image is read by the operator tool.

**December 27.** A general administrator timestamp check can fail when
the specific command is already authorized. The button path checks the
same pinned indicator helper before and after privilege selection with
input closed. Its `--check-console` branch returns before looking up
the sensor. Both checks passed on the unlocked desktop. Both IR helpers
still reproduce their original hashes after sharing the
[button checks](../tools/DeviceConsent.h). No image or light requested.
On the current plain boot the system advertises the enhanced front and
rear streams, not infrared.

**December 22, Steady:** standby and sensor-generated bars passed. The
permission expired before a passive scene was confirmed. Color preview
then stopped cleanly; cancellation is not an exposure. Do not retry on
that boot. The [handoff](../tools/independent_infrared.py) now checks
signatures, notarization and active extension **before** the light test.
It compares the full 11-file bundle, directory identity and active extension
again at handoff. The second check took 52 ms here, versus 11 seconds for
the full release validation in one sample. A quick click can precede the
first poll. Only the same camera reporting a stopped exposure **and** a
closed client can confirm release. An armed ticket, a cancelled ticket
or a locked label never counts as a picture. The kernel deadline is
unchanged: 30 seconds from approval or 60 from bars, whichever is sooner.

**Typed confirmations instead.** As the signed-in user in Terminal:

```sh
./orchard infrared
sudo -v
./orchard infrared --view-still
```

1. Proceed only if status is **idle**. In Orchard Camera, select
   **Surface Infrared Camera** and leave it stopped. The locked message
   is expected. Return to Terminal and confirm `READY` for the white
   indicator check. If the light does not come on by itself and go off,
   cancel. Only after seeing that cycle, confirm `WHITE` within 60 seconds.
2. The helper checks standby and the sensor's internal vertical bars.
   Do not continue if either light remains on. Confirm `STILL` only to
   allow one passive 640 x 480 exposure.
3. When Terminal says to click **Still**, the app comes forward again.
   Check the selection and click **Still** once before the deadline
   (at most 30 seconds). Terminal shows the remaining time using the
   driver's actual deadline, which can be shorter. The installed viewer
   checks live approval when clicked even if it still says locked.
   Starting a color stream instead cancels the pending preview. Check
   that the white light goes out. Terminal waits for the same service to
   report a stopped exposure and for the camera client to close. Neither
   a consumed ticket nor a timed-out approval counts. The helper never
   reads an image, so check the displayed still separately.

`--view-still` first checks that all three formats are advertised.
It opens the signed viewer before any timed checks. After local approval
it rechecks the signed viewer, driver identity and live ticket. It does
not select a camera or click **Still**. To launch the viewer yourself,
use `--prepare-still` **instead**. Do not run both. Seeing the format
alone does not mean an exposure is possible on this boot.

The next viewer build refreshes the IR status once a second for up to
two minutes while awaiting consent in the active window. This also
works when a local dialog does not change keyboard focus. An armed
ticket shows the remaining seconds from the driver's own deadline.
Losing focus, starting a capture or changing cameras stops the timer.
The viewer reads one registry dictionary and enables **Still** only
for an armed ABI 1 request in the active window. It matches the service
ID and exact deadline shown to the user at click, after camera-access
approval, before opening the input and before starting the session.
A replacement service or a one-microsecond change in deadline requires
a new click even when the rounded countdown is unchanged. An already
used request is not reported as a successful image. Refresh cannot renew
a ticket or take a picture. The driver remains the authority.

**December 26, plain boot:** the standalone test viewer's `--inventory`
reported three physical sensors, two published devices and locked
infrared. Its `--quality-status` read Enhanced for both color cameras,
normal front and mirrored rear. The [viewer tests](../tests/camera_viewer_frame.swift)
also cover expiry, replacement, malformed ABI and single-frame delivery.
These are read-only device checks and host tests, not an infrared scene.
The test viewer does not replace the installed signed app or gain its
access to the IR input.

Do not repeat an interrupted test. An expired ticket, a different
controller, power transition or unconfirmed shutdown is a stop, not
permission to start over. The [local helper](../tools/independent_infrared.py)
checks the build, camera wiring, matching helpers, closed clients and
boot identity. The [driver](../camera/mapper/CameraGate.inc) checks the
mapping lifetime under the same lock as RGB. It keeps the legacy probe
and still controls closed. A shutdown failure invalidates both paths.
The new build passed host-side lock, mapping, lifetime and interlock
tests. Ready also passed the physical white indicator, standby and
vertical bars checks. Its first 30-second ticket expired with the
driver still reporting armed, without a recorded exposure. This is
not a successful still. A status check reports expiry without rearming.

## Hardware (from this machine's DSDT, `private/trial-acpi/0002-DSDT.dsl`)

| Camera | Sensor | ACPI | I2C | CSI-2 | Power control |
|---|---|---|---|---|---|
| Front | OV5693 (`INT33BE`, CAMF) | `\_SB.PCI0.I2C2.CAMF` | I2C2 @ 0x36, 400 kHz | CIO2 port 1, 2 lanes | INT3472 `SKC1`, discrete GPIO |
| Rear | OV8865 (`INT347A`, CAMR) | `\_SB.PCI0.I2C3.CAMR` | I2C3 @ 0x10, 400 kHz | port 0, 4 lanes | INT3472 SKC0 |
| IR | OV7251 (`INT347E`, CAM3) | `\_SB.PCI0.I2C3.CAM3` | I2C3 @ 0x60, 400 kHz | port 2, 1 lane | INT3472 SKC2 |

Front camera details:

* SSDB: link 1, lanes 2, `mclkspeed` 19.2 MHz, `degree` 1 (module mounted 180°), privacy LED present.
* `SKC1._DSM(79234640-…)`: `0x0100540C` clock enable on pin 0x54, `0x01004D00` reset on pin 0x4D,
  `0x0100160D` privacy LED on pin 0x16; all "on" when driven high.
* ACPI pin = group × 24 + index on Sunrise Point-LP (`GNUM`): 0x54 = **GPP_D12**, 0x4D = **GPP_D5**,
  0x16 = **GPP_A22**. Pad DW0 registers: community 1 `0xFDAE0520`, `0xFDAE04E8`; community 0 `0xFDAF04B0`.
* Camera rails are always on: `CAMP._ON/_OFF` only print debug strings.
* CIO2: PCI 00:14.3, `8086:9d32`, BAR0 64 KiB, legacy IRQ 16 (shared; we keep INTx disabled and poll).
* I2C2 (`8086:9d62`) is owned by VoodooSerial (BigSurface), which publishes an idle nub for the sensor.

Rear and infrared are separate sensors on the same I2C controller, not
alternate modes of CAMF. CAMR reports a 180-degree mount. CAM3 reports
19.2 MHz, degree 0 and privacy LED byte 0 in the
[SSDB layout](https://github.com/torvalds/linux/blob/v6.12/include/media/ipu-bridge.h#L63-L89).
`SKC2._DSM` returns only two outputs: clock enable (pin 0x55) and reset
(pin 0x82). Neither is a verified privacy light. Compare the
[rotation decoding](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu-bridge.c#L228-L242)
and [GPIO mapping](https://github.com/torvalds/linux/blob/v6.12/drivers/platform/x86/intel/int3472/discrete.c).
This is **not** proof that a physical indicator is absent. Do not reuse
an RGB indicator, drive the IR illuminator or expose an infrared source
on that evidence. No IR transaction was issued.

## Architecture

```
OrchardFrontID.kext       optional USB trial: one fixed front chip-ID read using VoodooSerial;
                          no CIO2 mapping, image DMA, IR control, or general register interface
OrchardCamera.kext v2     development build only: CIO2, camera GPIO, DMA and teardown;
                          front CCI transactions through the existing VoodooSerial owner
camera/core/*.c           user-space capture: GPIO power sequence, sensor setup,
                          OV5693 init (Linux ov5693 tables), CIO2 FBPT/LOP DMA (Linux ipu3-cio2),
                          software ISP (IPU3 RAW10 unpack, demosaic, AWB, AE, CCM, sRGB)
Orchard Camera.app        native preview for video devices already published to AVFoundation
camera/cmio               Core Media I/O provider for a protected front scene source
```

Do not use v1 to poll the live I2C controller: BigSurface already owns it.
The v2 CLI checks the service ABI before opening it. V2 also separates frame
ring descriptors from payload buffers and rejects incomplete payloads. Its host
tests do not establish that the real CIO2 received a frame.

## Build and install

```sh
bash scripts/build_camera.sh all       # development capture kext and clients, no install
bash scripts/build_camera.sh sensor-id # dedicated front-ID kext
bash scripts/build_camera.sh viewer    # native app
bash scripts/build_camera.sh cmio      # unprovisioned camera extension, never installs
bash scripts/build_camera.sh test      # CCI, ring, conversion and stream tests, no camera access
```

Installed state (2026-12-02):

* `/Library/Extensions/OrchardCamera.kext` (binary sha256 `b62614db5cd45334…`)
* auxiliary kernel collection rebuilt with `kmutil load -z -p /Library/Extensions/OrchardCamera.kext`
* approval row `art.lazying.driver.OrchardCamera` in `/var/db/SystemPolicyConfiguration/KextPolicy`
* The original driver remains installed. V2 was built but not installed. Neither
  the internal EFI nor the default removable boot path was modified for these tests.

Note: the rebuild also includes `com.apple.nke.rvi` and Nutstore's `net.nutstore.kext.fsmonk`,
both listed in the existing user-approved kext list (`UAKL.plist`, January 2026 migration).

## First hardware test: front sensor identity only

On 2026-12-02 the Kingston copy of the 385-file camera profile and its GRUB
shortcut passed readback, including verification of the independent recovery
backup (1,042 files). It retains the normal radio and Intel display settings.
It does not power the camera at startup. Do not test the GPU on the same boot.

1. Save work and shut down. With the Kingston and keyboard base attached,
   hold Volume Down, press Power and release Volume Down at the Surface logo.
2. At **Ubuntu GRUB on the Kingston**, press `c`, enter `configfile /front-id.cfg`,
   and select the usual macOS volume in OpenCore. Do not set a new default.
3. After login, from the project directory:

```sh
build/camera/front-id            # service status only; 77 means trial not attached
sudo build/camera/front-id --probe
```

The probe checks the three camera GPIOs before enabling the privacy LED, clock
and sensor. It requests exactly two ID bytes and asserts reset and stops the
clock before turning off the LED. Only `OV5693 ID 0x5690` and exit zero count as
a responding sensor. Stop on failure; do not force pin mux or ownership. A
passing ID test does not prove imaging. The next milestone is a complete
sensor-generated colour-bar frame in a separate capture trial, before any
real photograph or system-wide camera publication. Rear RGB and IR need their
own power and capture verification; this does not implement Face ID.

## Front test-frame trial

The ID-only USB boot returned `OV5693 ID 0x5690` and exit 0 on 2026-12-02.
The dedicated second driver is **not** part of that boot. It competes for the
normal CIO2 driver slot instead of opening the v1 raw register client. On
request it configures only the front OV5693 for its static colour bars, reads
back the mode and geometry, and polls CIO2 for a complete 1296 x 972 IPU3
RAW10 payload (1664 bytes/line). Its user interface reports status only.
It refuses pre-existing bus mastering and locks out further tests on
unconfirmed shutdown. This test does not provide a webcam or certify the
colour order. See the [upstream receiver](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.c)
and [sensor](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov5693.c).

```sh
bash scripts/build_camera.sh front-frame
bash scripts/build_camera.sh tools
bash scripts/build_camera.sh test
python3 tools/stage_front_id.py --frame        # private profile only
python3 tools/front_frame_on_mount.py --arm   # optional: publish once both verified disks are mounted
cat private/front-burst-usb-status.json         # when arming the current camera-only trial
```

On 2026-12-02 the mount-triggered job published the front-frame trial to the
Kingston. A separate run verified the 385 files, shortcut and 1,042 recovery
files. The existing 382-file GP106 profile also matched its reviewed build.
These checks were made on the front-ID boot; neither a captured image nor a
GTX computation was observed. There is no need to republish these entries
unless the media or reviewed build changes.

The read-only login observer records front-ID and front-frame attachment and
the driver's reported state in `private/last-trial-login.json`. An `idle`
entry means the driver attached but the test has not run. Reading the state
does not trigger the probe, and a boot-time snapshot will not update itself
after a later manual test; run `python3 tools/orchard_postboot.py` for the
current state.

### Zero-byte capture and combined trial

On the original `/front-frame.cfg` boot, both explicit probes read back the
sensor's mode and both failed. Slot 0 reported 0 of 1,617,408 bytes. The
owner saw the white LED. Both runs recorded port-1 IRQCTRL 0x80 (frame sync),
EXT_IE 0x8000, EXT_OE 1 and CDMAC0 0xcc000201. Neither reported a shutdown
or PCI restore failure. Slot 1 was never inspected by that build. This is
not evidence that slot 1 succeeded, or proof of the underlying hardware fault.

The revised driver observes six distinct buffers without recycling incomplete
ones. It accepts only an exact payload with descriptor ownership returned
to software, then samples only after DMA stops. On failure it logs every slot's
line, frame number, control and byte count. Both binned 1296 x 972 and unbinned
640 x 480 test modes are available in one boot. A successful nonuniform
frame publishes 48 measured RGB column averages to Orchard Camera (refresh
the viewer to see the strip). It does not publish a photo or an AVFoundation
video source. The test modes never select the rear sensor or the IR emitter.

The opt-in `/batch.cfg` combines this driver and the bounded GP106 aperture
probe. It retains the normal Marvell driver, uses a five-second picker, and
disables launcher registration and default changes. The GPU probe tests PCI
identity and restoration, not graphics acceleration. The separate camera-only
entry for this revision is `/front-burst.cfg`; the older USB entries remain
intact. Keep AC and the keyboard base connected. Save work before selecting
a trial: an earlier GPU-visibility boot lost its physical display.

Use Kingston GRUB (not the internal picker): press `c`, enter
`configfile /batch.cfg`, then select normal macOS. Once the physical desktop
is visible, one foreground command runs the eligible checks:

```sh
python3 tools/run_surface_batch.py --test
```

It verifies the running driver's UUID and build, Intel attachment, AC and
idle status. Only a clean missing/flat frame enables the alternative test
mode; unconfirmed shutdown stops the sequence. CUDA is tried only if the
GPU probe verified silicon identity. Results stay in
`private/last-camera-gpu-batch.json`. Without `--test` it only observes.
No camera probe starts at login. Staging and host tests are not hardware passes.

**Rollback:** Shut down, remove the Kingston and power on normally. No kext
uninstall or EFI restore is needed to leave this trial. To inspect sources
without starting a preview, run:

```sh
"$HOME/Applications/Orchard Camera.app/Contents/MacOS/OrchardCameraViewer" --inventory
```

### Measured on 2026-12-02 (24G720, combined trial)

The binned burst returned no full frame. The unbinned 640 x 480 crop returned
one complete, nonuniform sensor-generated test frame: 832 bytes per row,
399,360 bytes total. The driver exported 48 measured RGB columns (144 bytes)
with eight distinct triplets. The white privacy light was visible. This proves
the front sensor-to-memory path in this mode, not scene capture. The installed
viewer found no AVFoundation video device. Neither rear nor IR was activated.
The batch now tries the measured crop first and skips the binned probe after
success. Timeouts and uncertain shutdowns do not trigger retries.

`scripts/build_camera.sh test` exercises the separate user-space converter
without activating the sensor. It turns exactly one full crop into a 320 x 240
BGRA Core Media sample, keeping capture time and bounding the IOSurface pool
to three outstanding samples. The test uses synthetic input; the measured
144-byte strip is explicitly rejected as a frame. The next hardware step is
a permission-controlled live frame transport, followed by a signed and
provisioned [Core Media I/O camera extension](https://developer.apple.com/documentation/coremediaio/creating-a-camera-extension-with-core-media-i-o).
Neither is installed by the converter test.

### Front camera extension: tested boundary

`camera/cmio/` implements one native CMIO source stream, not a virtual test
pattern. Discovery checks the unique service, ABI, bundle, PCI ID and bus
location without opening the sensor. The installed diagnostic driver is not
a scene source. In its absence the provider publishes **zero** devices.
The inventory command below only checks the registry:

```sh
build/camera/art.lazying.orchard-camera-viewer.front.systemextension/Contents/MacOS/OrchardFrontExtension --inventory
```

The proposed kernel contract is in `camera/include/OrchardFrontVideo.h`.
One fixed read returns a complete packed RAW10 crop with a capture timestamp
in host uptime nanoseconds and an increasing sequence. The first and last
CMIO stream starts/stops own a single connection. A read or validation error
closes it and disarms the timer; short frames, test-pattern frames, duplicates,
old-session frames and future timestamps are never sent. Conversion produces
320 x 240 BGRA samples. The initial interval is **two seconds per exposure**,
not a measured frame rate. The offline tests exercise CMIO device and format
objects, overlapping starts/stops, bad inputs and IOSurface backpressure;
they never register a system extension or photograph the room.

At this checkpoint two release gates remained:

1. Implement and test a separate CIO2 producer for **scene** exposures. Keep
   the physical LED asserted while capturing, check that the sensor's test
   pattern is off, verify the full descriptor and shutdown, and return the
   frame only to the authorized extension. Do not export images through
   IORegistry, grant a generic root camera helper access, or map raw DMA to apps.
2. Provision the macOS host and extension with matching signing identities
   and the required entitlements. The checked-in plist/entitlements use
   Xcode placeholders. The standalone development bundle is **not** an
   installable signed release. Verify access to the narrowly scoped IOKit
   service from the actual sandbox, then verify macOS camera permission
   denial/grant, LED, preview and teardown on hardware. Do not disable
   sandboxing or camera privacy to perform that test. See Apple's
   [camera extension setup](https://developer.apple.com/documentation/coremediaio/creating-a-camera-extension-with-core-media-i-o).

On the tested 24G720 boot the extension inventory reported no scene transport.
The independent installed viewer still found the front, rear and IR firmware
nodes and **zero** AVFoundation video devices. This work changed no boot entry,
installed driver, camera privacy setting or camera power state.

### Front scene driver and signed-host build (2026-12-03)

`OrchardFrontVideo` now implements the producer. It shares the hardware-tested
front-only sensor/receiver sequence with the diagnostic driver. Its fixed mode
turns off the OV5693 test pattern (register `0x5e00`), verifies that setting
before and after streaming, and checks the indicator GPIO during the exposure.
It accepts only a returned, complete 399,360-byte descriptor from one of its
own buffers. After confirmed sensor shutdown and DMA halt, it synchronizes
the selected buffer and stages it in private memory. A failed PCI restoration
or uncertain shutdown prevents delivery. No pixels are placed in IORegistry;
there are no user-supplied hardware addresses, generic register methods, or
user mappings. Close/crash needs no ongoing stream cancellation at the device:
each synchronous request starts and stops a single exposure.

Startup is inert. The kext declines to attach without an authorized release
identity and the exact one-byte PCI marker `orchard,front-scene-trial` on
`8086:9d32` at 00:14.3. Opening requires the tested macOS camera-service role
account and the exact AMFI-supplied team and application entitlements of the
sandboxed extension. The same task is checked on reads; opening a connection
does not power the sensor. The extension also checks its running code using
Security.framework and requires a hardened, non-debugged build signed by an
Apple-issued developer identity.
This design relies on working macOS signature enforcement and CMIO privacy,
not merely a process name or administrator access. The class-specific sandbox
request is not evidence that a deployed camera extension can open this service.

```sh
bash scripts/build_camera.sh front-video   # inert unless built for a matching signed extension
bash scripts/build_camera.sh test
xcodegen generate --spec camera/project.yml
xcodebuild -project camera/OrchardCamera.xcodeproj -scheme OrchardCamera -configuration Release \
  -destination 'platform=macOS,arch=x86_64' -derivedDataPath build/camera-xcode CODE_SIGNING_ALLOWED=NO build
```

The last command checks packaging **without signing, installing or registering**
the extension. The Xcode project embeds it in the viewer's
`Contents/Library/SystemExtensions`. The signed host's **Enable Surface Front
Camera** menu command requests activation; normal preview still uses AVFoundation
and macOS camera permission. There is no activation on launch. Distribution
requires the host's system-extension installation capability and matching macOS
profiles/app group. Given the real signed extension, pass its path via
`ORCHARD_CAMERA_SIGNED_EXTENSION` when building `front-video`. The verifier
checks the identity/profile and rejects missing profiles, ad-hoc or debug
signatures, and unrelated teams or app IDs. Never use mobile profiles in their place.

On 24G720, 368 of the scene kext's 371 imports resolved to the declared macOS
libraries; the other three resolved to the trial's declared VoodooSerial binary.
This was **not** a load or capture test. Remaining hardware acceptance is to
activate a signed host, boot the reviewed scene-only trial, confirm that an
unauthorized client is denied, then preview a real scene with the LED visible
and verify camera-off on stop. The installed diagnostic driver and internal EFI
were not modified. Rear and IR still have no verified streaming mode.

The first team provisioning attempt reached Xcode signing but failed with
exit 65: the team's existing Mac development certificate had no matching
private key in this Mac's keychain. No matching Mac development profile was
available for either target. No certificate was revoked. Never publish a private
key, a profile or a signed personalized kext. Do not reboot into an
unprovisioned build or disable signature checks.

Once a provisioned host exists, `python3 tools/stage_front_id.py --scene
PATH/TO/SIGNED.systemextension` builds a fresh matched kext and a private
`front-scene` boot entry from the pinned normal radio/display configuration.
Add `--usb KINGSTON INSTALLED_UBUNTU` only for the verified recovery volumes:
the publisher adds `/front-scene.cfg`, never replaces the default, and reads
back the payload. This is not the colour-bar or GPU trial. Without a signed
extension the command stops before building or writing anything to a boot
volume. The signature itself must contain the exact app ID and team-prefixed
group; Apple's profile may authorize the app ID using the team's wildcard.
The team-prefixed group need not appear in the macOS profile. See Apple's
[app-group validation rules](https://developer.apple.com/documentation/xcode/accessing-app-group-containers).

### Signing checkpoint: certificate verified, no live preview yet

Apple issued one additional Apple Development certificate. Its public key matched
the local CSR; Apple trust, team and the paired login-keychain identity were
verified. No private key was exported. The next Release build reached a
different error: Xcode requires a registered Mac before it will create the two
development profiles. The Surface was **not** registered. Do not submit its
OpenCore identity or borrow a registered Mac's identifier. Apple describes
[development device registration](https://developer.apple.com/help/account/devices/devices-overview/)
separately from [Developer ID distribution](https://developer.apple.com/developer-id/).

A Release archive with signing disabled was built and inspected: both the host
and its embedded front extension contain Intel x86_64 executables. This checks
packaging only. It has no provisioning profiles; do not install, re-sign in
place, or use this archive to stage a USB trial. Rebuild **from source** with
the intended team so Xcode expands the team prefix in the Mach service name
and entitlements.

For an outside-the-store build, use a team signing Mac with a **Developer ID
Application** identity, not Apple Development or Apple Distribution. Archive
the `OrchardCamera` scheme for Release, then use Xcode Organizer's Developer ID
distribution and notarization workflow, including the embedded system extension.
See Apple's [system extension distribution requirements](https://developer.apple.com/documentation/systemextensions/)
and [notarization workflow](https://developer.apple.com/documentation/security/notarizing-macos-software-before-distribution).
Transfer the notarized app, **not** the signing identity. Before staging any
driver, verify the app with Gatekeeper and run the repository's extension check:

```sh
app="/path/to/Orchard Camera.app"
codesign --verify --deep --strict "$app" &&
  spctl --assess --type execute "$app" &&
  python3 tools/front_camera_identity.py \
    "$app/Contents/Library/SystemExtensions/art.lazying.orchard-camera-viewer.front.systemextension"
```

No Developer ID Application identity was available in the local signing
keychain. No extension was activated, no new boot payload was installed, and
no scene frame was captured in this signing test.

### Installed notarized viewer and scene trial (2026-12-03)

The local identity limitation above did not require moving a private key or
registering this Surface. Archiving for **generic macOS** allowed Xcode to make
both development profiles. The team authorized automatic Developer ID cloud
signing and a single notary upload. This does not publish to the App Store.
For a fresh archive path and an authorized team:

```sh
xcodebuild -project camera/OrchardCamera.xcodeproj -scheme OrchardCamera \
  -configuration Release -destination 'generic/platform=macOS' \
  -archivePath "$archive" -allowProvisioningUpdates DEVELOPMENT_TEAM="$team" archive
xcodebuild -exportArchive -archivePath "$archive" -exportOptionsPlist camera/Notarize.plist \
  -exportPath "$upload" -allowProvisioningUpdates
xcodebuild -exportNotarizedApp -archivePath "$archive" -exportPath "$release"
```

Use the third command for an existing submission. Do not submit again when the
status is processing or when stapling fails. Apple accepted the viewer and
extension without findings; both Intel code-directory hashes matched the
accepted ticket. The first export still failed local ticket verification with
error 65. With operator approval we backed up admin trust settings, matched
three explicit Apple-root overrides to the built-in certificates and restored
only those roots to system defaults. All other administrator trust records
matched the backup. This was specific to this host, **not** a general install
step. See [Apple DTS's error 65 diagnosis](https://developer.apple.com/forums/thread/775750).

Exporting the **same submission** then succeeded. The app passed stapler,
Gatekeeper and `syspolicy_check distribution`; the verified copy is installed
at `/Applications/Orchard Camera.app`. The older diagnostic viewer in
`~/Applications` is independent. macOS must approve the camera extension in
General > Login Items & Extensions > Camera Extensions; that approval alone
does not attach the hardware driver. The USB publisher now verifies the
embedded Developer ID extension, matching signed host and stapled ticket
before touching removable media.

For the scene trial, leave the keyboard base attached, use the verified
Kingston GRUB entry `configfile /front-scene.cfg`, and select normal macOS.
Do not select the combined GPU trial or change a boot default. After login,
open the **/Applications** viewer and use **Preview** on Surface Front Camera.
Camera permission, first physical scene frame, LED during preview, and shutdown
on Stop remain hardware tests. Remove the Kingston and start normally to leave
the trial. Rear and IR are not implemented by this driver.

### Preparing an ordinary restart

On the running diagnostic boot macOS reported the system extension **activated
and enabled**. The release process was running as the camera-service user; its
dynamic code signature was valid, hardened and not debugged. Launch Services
resolved the viewer to `/Applications/Orchard Camera.app`. These are runtime
checks on the extension, not an image: AVFoundation still listed zero cameras.

`tools/normal_front.py prepare ESP KINGSTON INSTALLED_UBUNTU` expects the
previously identified internal EFI **mounted read-only** and two distinct
verified recovery mounts. It rebuilds the team-bound driver, compares the USB
trial against it, checks the enabled notarized extension and the existing
normal configuration, and prepares an independent copy of the normal loader.
On this machine 1,042 recovery files and the **382-file** normal-rescue profile
passed readback. Replacing the proposed config with the backup on a disposable
copy reproduced the exact original hash. This is not a firmware boot test of
the new rescue shortcut. The existing Ubuntu and camera-trial entries remain.

- **No internal change in prepare mode.** Without a separate install, an ordinary
  internal restart still selects the original config. `/front-scene.cfg` remains
  available on the Kingston as an opt-in first hardware test.
- **Normal installation:** after accepting the first-boot risk, use the same
  tool and paths with `install` instead of `prepare` and a writable mount
  of the same internal ESP. It checks the rescue again, verifies the new
  kext before referencing it, then atomically replaces only the normal config.
  The sole configuration differences are one CIO2 marker and the front camera
  entry bounded to Darwin 24.6.0. The five-second picker, Intel display, GPU
  power policy, radios, touch input and other OS entries keep their existing
  settings. No firmware boot-order variable, kernel collection or default OS
  is changed. Neither mode restarts the machine. Requalify after macOS updates.

  **Installed on the Surface (24G720):** the operator authorized normal-boot
  installation. Recovery verification passed for 1,042 files before the
  install. After unmounting and remounting the internal ESP read-only, its
  configuration matched the exact expected camera candidate, the installed
  kext matched the verified Kingston trial, and the picker timeout was five
  seconds. The ESP was unmounted again. This readback does not establish a
  successful boot, driver attachment or live image.
- **After installation:** an ordinary boot **through the internal OpenCore**
  should attach the driver without the USB menu. The login observer records
  the exact marked PCI device and scene ABI without opening the camera.
  Only a physical preview and LED/Stop test establishes working capture.
- **Recovery if installed internally:** removing the Kingston no longer undoes
  an internal change. Boot the Kingston with Volume Down + Power. In its GRUB
  console use `configfile /normal.cfg` for the independent pre-camera normal
  macOS loader. For permanent rollback choose **Try Ubuntu** on the Kingston
  and run `sudo python3 /cdrom/SB2/undo_front.py`. It checks the recorded
  partition and loader hashes and restores only the camera config, preserving
  the normal radio. It refuses to overwrite unrelated changes.

**Post-restart check (24G720):** one subsequent boot had the Marvell and Intel
drivers but zero AVFoundation cameras. The live front-frame kext UUID matched
the Kingston's `front-frame.cfg` binary, not the different binary shared by
`batch.cfg` and `front-burst.cfg`. This identifies the loaded build, not the
firmware boot order. A read-only mount of the internal ESP still matched the
expected live-camera configuration and kext. Reinstalling would not fix a
boot into the diagnostic driver.

To prepare a single login check, run `python3 tools/orchard_postboot.py --arm-viewer`
before restarting. The existing login observer saves the next boot report to
`private/last-trial-login.json`, including when the scene driver is missing.
Only an unambiguous scene attachment and enabled, verified extension cause it
to open **Orchard Camera**, idle. It does not click Preview, request camera
permission, capture images, or restart. No new app or boot entry is needed.
Normally let the internal macOS picker count down. If the Kingston's Ubuntu
GRUB menu appears instead, press `c` and enter `configfile /front-scene.cfg`
for the already-prepared live driver, not the test-pattern profiles.

On the subsequent `normal.cfg` recovery boot, macOS loaded the legacy
`OrchardCamera` kext, not `OrchardFrontVideo`. The signed extension remained
enabled and the viewer enumerated zero video sources. The login agent had
exited 1 before replacing its previous-boot report; its original failing
subcommand was not recorded. The observer now records incomplete armed
attempts, retries transient command failures once, and records the tool/error
without capturing its output. It does not open a camera on incomplete data.
The actual launch agent was rerun on this boot: it recorded the current boot
session, reported the missing scene driver, and consumed the one-shot request.
No reboot or boot configuration change was needed for this repair.

### Ordinary restart and live-source discovery (2026-12-04)

The scheduled restart actually happened. The kernel log identifies the original
`OrchardCamera` driver attaching to CIO2. The physical `8086:9d32` device is at
`PciRoot(0x0)/Pci(0x14,0x3)`, as configured. Neither that device nor the EFI
device-property buffer contained the scene marker. The notarized CMIO extension
was enabled, but the AVFoundation viewer found zero video devices. Selecting the
internal APFS **volume** for one boot did not establish that the camera profile
was used. The current OpenCore settings do not expose the loader path; this is
not evidence that an identified loader rejected the kext.

**Target for the hardware check:** boot the Kingston's Ubuntu GRUB menu, press
`c`, and enter `configfile /front-scene.cfg`. Let OpenCore start macOS and log
in. Do not choose `normal.cfg` (recovery) or `batch.cfg` (diagnostics). Both
shortcuts and all 385 scene and 382 recovery files were verified on the stick
after this restart. macOS had mounted two volumes at case-colliding paths;
hashes were checked on copies read from the identified FAT partition, not the
other volume. Neither disk was force-unmounted or modified. The next-login
observer was armed. With the signed viewer, choose **Surface Front Camera >
Preview** and confirm a real image, not merely the indicator or sensor list.

Build 2 also addresses a separate discovery bug: a client already connected
when the driver appeared could keep an empty device list. The provider now
subscribes to IOKit service arrival and termination and rechecks availability
on its serial CMIO queue. Monitoring does not open the sensor. The viewer now
waits for a valid image sample and stops after 15 seconds without the first
frame; no picture is saved. The fixture tests cover arrival/removal with an
existing client, repeated events, and rejection of an invalid sample. The
development extension successfully registered both notifications on this Mac
using `--check-discovery`. The build 2 archive was signed locally; it did not
replace the installed notarized build 1. Neither these tests nor the archive
demonstrate a physical scene frame.

### Black preview on front-scene (2026-12-12, 24G720)

The original scene driver (UUID `73AB5213-A3DB-3931-8F28-66DDE59188FB`)
attached to the marked CIO2 device. The signed extension opened the client
and published **Surface Front Camera** at 320 x 240 BGRA, one sample every
two seconds. The owner saw the white light pulse and a black preview. Each
request starts and stops the sensor, so a pulse is not evidence of an image.
The separate development viewer received seven AVFoundation frames. Frames
3 and 7 both had minimum and maximum computed brightness of zero before
display. Stop closed the driver client. No images were saved. This rules out
a preview-layer-only problem but does not locate where the signal was lost.

The first-frame policy may be selecting a blank startup exposure on every
power cycle. Three skipped frames are a test parameter, not a measured sensor
requirement (compare the OV5693 [mode tables](https://android.googlesource.com/kernel/x86/+/android-x86-grant-3.10-marshmallow-mr1-wear-release/drivers/external_drivers/camera/drivers/media/i2c/ov5693/ov5693.h)).
The opt-in `ORCHARD_SCENE_WARMUP=3` build selects the fourth distinct,
complete returned slot from the same six private buffers, within the original
600 ms limit. No recycling, automatic retries, exposure-control changes, new
client privileges or changes to the signed extension. The USB-only executable
has UUID `3B31F4E4-9879-3DA1-B5D3-3ADE2E6E1D24`. It passed host fixtures and
USB readback, **not** a live camera test. Internal EFI was not changed.

1. Save work. At the next planned Kingston GRUB boot, press `c` and enter
   `configfile /front-scene.cfg`. Leave `normal.cfg` for recovery.
2. After login, run `python3 tools/orchard_postboot.py`. Look for the
   **warmup, fourth complete frame** build. The optional one-shot viewer
   handoff opens the signed app idle; it never starts capture.
3. Select **Surface Front Camera > Preview** in normal light. Check for an
   actual moving scene, then press **Stop** and verify that the LED goes out.
   Repeat the read-only report. `empty raw payload` means all valid RAW10
   bits were zero after DMA sync, excluding padding. `complete scene` means a
   nonzero RAW payload, not necessarily a visible image: the ISP subtracts
   black level 64. A burst timeout is a different fault. No raw values are
   exposed in the registry. The rear and IR sensors remain untested.

The local development viewer (`bash scripts/build_camera.sh viewer`) uses a
different bundle ID from the installed notarized host. It keeps one image for
display between frames and reports brightness on hover. Other cameras use
the native preview layer. Do not replace the signed host with this build.

The updater requires the recorded private original and verified Kingston
and installed Ubuntu mounts, which must be distinct. Pass the actual mount
paths, not just the volume labels. Example with this boot's mount paths:

```sh
python3 tools/update_front_scene.py check /Volumes/ubuntu "/Volumes/Ubuntu 1"
python3 tools/update_front_scene.py rollback /Volumes/ubuntu "/Volumes/Ubuntu 1"
```

`rollback` returns **only the USB trial** to its first-frame executable;
`install` reproduces both approved builds before switching to warmup. The
normal staging and promotion tools intentionally still require the original
hash. Unknown profiles, changed recovery files and other OS builds must not
be promoted or overwritten. No reboot is performed by these commands.

### Combined front warmup and rear identity (2026-12-12)

The current opt-in `front-scene.cfg` revision adds a manual, administrator-only
rear identity check to the front warmup trial above. It uses the same boot
command and the same signed front video transport. The combined executable
UUID is `0EFA643C-8C92-3226-891F-C54C6B94619C`. There is **no rear video
source yet**. An idle rear status is not evidence of a sensor response.

On this machine `CAMR._CRS` lists two devices, 0x10 and 0x0c. The live
VoodooI2C nub selects 0x10, 7-bit, 400 kHz under 00:15.3 (8086:9d63).
The separate IR nub uses 0x60. Only CAMR at 0x10 is eligible; no probing
alternate addresses. The firmware's SKC0 GPIO order and roles are 0x53
(clock), 0x4e (reset), 0x11 (privacy LED). The rear SSDB selects four
lanes on link 0 with a 19.2 MHz clock. See the [SSDB layout](https://github.com/torvalds/linux/blob/v6.12/include/media/ipu-bridge.h#L62-L90)
and [OV8865 identification registers](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L74-L79).

After the front preview test, press **Stop** and close all camera apps.
Check `python3 tools/orchard_postboot.py` for the warmup build and
`"rear_id": "idle"`. The first command below only reads status. The second
briefly powers the sensor and white indicator. Do not run during sleep,
display changes or a GPU trial.

```sh
build/front-rear/rear-id
sudo build/front-rear/rear-id --probe
```

Only exit zero with `OV8865 ID 0x008865` counts. The fixed probe shares
the front capture lock, refuses an open preview or busy nub, verifies the
LED around three register reads (0x300a..0x300c), and checks reset and
clock shutdown before switching off the indicator. Unconfirmed shutdown
blocks further rear requests. There is no rear stream enable, image DMA,
autofocus command, IR emitter control or user-provided address. The next
hardware milestone after a clean ID and shutdown is a verified four-lane
test pattern, before requesting a scene via a signed camera extension.

To reproduce the tools, run
`ORCHARD_CAMERA_OUT=build/front-rear bash scripts/build_camera.sh tools`.
The USB updater's `rear-id` action selects the combined build, `install`
selects front warmup alone, `rollback` selects the original. None targets
the internal boot disk. The combined build and simulated I2C, power and
shutdown error paths passed host tests; no sensor was activated by them.

## Normal front repair

**2026-12-12, 24G720.** After the combined trial actually loaded, the
driver reported `complete scene` and the owner saw a face in Orchard. The
development viewer received seven AVFoundation samples. Frames 3, 5 and 7
had luma ranges of 0..254 and mean values of 133, 134 and 133, respectively.
Stop closed the camera client. No photos were saved. With preview stopped,
the manual rear probe returned **OV8865 ID 0x008865**, exit zero, including
the indicator and shutdown checks. It did not enable a rear stream.

The active trial had a rear diagnostic, but the warmup-only binary was
installed for normal boot. The recorded internal ESP already had the correct
CIO2 marker and driver entry. After unmounting and remounting read-only, the
front executable SHA-256 began `43a18567f8ee8ff1` and the config hash was
unchanged. The independent rescue profile and 1,042 recovery files passed.
This is **disk readback, not confirmation of the next normal boot**.

For the original qualified installation only:

1. Use the independent USB and confirm a real, nonblack picture. Stop preview.
   A valid exposure status alone cannot establish a usable image. Keep AC
   connected, save work and retain the tested recovery stick.
2. Rebuild the approved front-only executable with the original toolchain,
   pinned dependencies and installed signed release. The repair never downloads
   a driver or mounts a partition. Check that the three paths refer to separate
   volumes: recorded internal ESP, external Kingston FAT and installed Ubuntu.
   Volume labels can differ only by case. Run the check with the ESP read-only.

```sh
export ORCHARD_CAMERA_SIGNED_EXTENSION="/Applications/Orchard Camera.app/Contents/Library/SystemExtensions/art.lazying.orchard-camera-viewer.front.systemextension"
ORCHARD_CAMERA_OUT=build/front-warmup ORCHARD_SCENE_WARMUP=3 ORCHARD_REAR_ID=0 \
  ORCHARD_VIDEO_BURST=0 bash scripts/build_camera.sh front-video
python3 tools/surface_orchard.py --check-front "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"
```

3. Only after checking identity and recovery, remount the same ESP writable
   and recheck the paths. The explicit action below replaces just the camera
   executable. It requires the recorded original private backup, current
   approved warmup trial, enabled release, matching hashes and recovery files.
   No general installation on a new machine is supported.

```sh
python3 tools/surface_orchard.py --repair-front "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"
```

4. Remount the ESP read-only and repeat the check, then unmount. On a later
   normal boot verify preview and Stop. To restore the original executable,
   use `--rollback-front` with the same three paths on a writable ESP. To
   bypass camera loading entirely, boot the Kingston via
   `configfile /normal.cfg`. The independent Ubuntu undo procedure above
   restores the pre-camera configuration; it is not the same as replacing
   the executable. The tools never change firmware boot order or reboot.

## Installed build 3

**2026-12-12, macOS 24G720.** With approval, Xcode uploaded one new
Developer ID build for notarization. The first status check reported
processing. Repeating only the notarized export succeeded without a second
submission. The host and extension matched the existing team, and code
signatures, stapled ticket, Gatekeeper and distribution checks passed both
before and after installation. The old bundle and a verified rollback ZIP
were kept privately outside Applications.

The idle app was replaced by an atomic exchange. After **Enable Surface
Front Camera**, macOS activated extension 3 immediately and marked extension
1 terminated pending removal on a future restart. Only one Orchard Camera
Dock item was present. If the viewer that submitted the update still shows
no devices, quit it and reopen the installed app. On this machine Refresh
alone did not rediscover the camera. Use `python3 tools/surface_orchard.py`
to compare the viewer and active extension builds, then check the window
title during preview for actual dimensions and cadence.

The existing USB warmup driver delivered frames 3, 7 and 12 with mean
brightness 106, 118 and 115. The viewer measured 640 x 480 at 2.0 fps on
two consecutive readings, then showed Preview stopped. No photos were
saved. This was a short preview, not a sustained streaming test. The
standard field of view did not change. The rear and infrared menu entries
are disabled until they publish real video. No boot change was required
for the signed app update. Normal boot and faster USB mode are separate
tests. For rollback, restoring an older host alone does not downgrade an
active system extension; keep the matching pair and use the supported
extension management flow.

## Continuous front trial

**2026-12-12, 24G720.** The Surface has three sensor nodes. Only CAMF
(OV5693 front colour) has a macOS video source. Opening the viewer does
not select the rear OV8865 or the infrared OV7251. The viewer fits the
frame proportionally. The narrow view comes from the driver's centre
crop, not the window size. See the [OV5693 active-area dimensions](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov5693.c#L92-L97)
and [sensor crop and binning controls](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov5693.c#L523-L574).

| Sensor field | Input window | RAW10 to CIO2 | Output |
|---|---|---|---|
| `full` (first continuous trial default) | 2560 x 1920 of 2592 x 1944 active | 1280 x 960 | 640 x 480 |
| `wide` | 1280 x 960 | 640 x 480 | 640 x 480 |
| `standard` (original framing) | 640 x 480 | 640 x 480 | 640 x 480 |

In this first trial, both wider modes used sensor binning. Neither worked
on the physical Surface. See below for their unbinned replacements.

The signed extension requests selector 2 only when the new driver advertises
its continuous mode. The sensor starts once per preview session. The
receiver skips three complete startup frames and returns fresh frames from
eight private DMA slots. It leaves busy descriptors alone, skips stale
frames and re-arms a delivered slot only after copying it. See the
[CIO2 completion protocol](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.c#L540-L586).
The driver checks the indicator during capture. Client close, service stop,
sleep, a capture error or a missed 300 ms read deadline ends the session.
The watchdog checks every 100 ms after the first read. Unconfirmed hardware
shutdown blocks further use. Keep the system awake during first testing.

**Tests completed:** the simulated ring passed 512 delivery cycles, startup
gaps, delayed completions, timeout, oversized payload, drained ring and
halt cases. A synthetic full-field frame matched all 307,200 output sites.
CMIO fixtures covered one connection across 48 frames, an error and restart.
Apple notarized build 4. The host and extension were verified before and
after installation; the earlier host was backed up privately. The activated
extension delivered a nonblack 640 x 480 frame at a displayed 2.0 fps using
the older warmup driver. No image was saved. The new USB executable
(`4989D642-1E83-37B3-AF6D-7C3FF1922B4C`) and recovery files passed readback.

**Physical results, 2026-12-12:** the owner saw smooth movement on the front
OV5693. With `standard`, the first check delivered 86 frames. A second
preview reached frame 278. Title readings after the initial estimate were
24.0, 23.9, 24.0 and 24.1 fps. The driver reported `streaming` with a
client, then `stream stopped` without one. No images were stored. These
short checks do not verify long sessions, sleep, or LED behaviour on a crash.
Both `wide` and `full` reported `stream descriptor fault` before the first
frame. The full-mode fault reproduced on retry. The original error did not
distinguish a halted receiver from a descriptor count problem. Binning is
common to the failures, not a proven cause.

## Unbinned field trial

This **USB-only** successor uses the same signed build 4 extension, packet
size and 24 fps target. It keeps the successful 1:1 sensor sampling settings
and changes the sensor area before reducing the Bayer data in software.
The preview size alone cannot tell you how much of the scene is visible.

| Mode | Requested sensor area | Bytes per RAW10 frame | Preview |
|---|---|---:|---|
| `standard` | 640 x 480 | 399,360 | 640 x 480 |
| `wide` (USB default) | 1280 x 960 | 1,597,440 | 640 x 480 |
| `full` (optional) | 2560 x 1920 | 6,389,760 | 640 x 480 |

Full mode uses four separately mapped, page-aligned 480-row sections per
slot, each below the original 2 MiB allocation cap. Two lists route all
1,560 pages per slot. The eight payload slots together use 48.75 MiB.
Only the continuous reader accepts this layout. Every section must be
present and synchronized before reducing the 16 same-colour sites in
each Bayer phase. The receiver distinguishes a halt, disabled channel,
drained ring, oversized payload and short frame after warmup.

Tests verified all 12,480 data pages and padding, cleanup at all 51
allocation failure points, missing sections, and all 307,200 output
values against a synthetic image. Address and undefined-behaviour checks
passed. Conversion alone averaged 9.41 ms per synthetic frame in a host
build on this Mac. That excludes DMA, the viewer and physical sensor timing.
The new build (`C14EA850-1C34-3AC5-942A-0D1E05895ACD`) and all
1,042 recovery files passed USB readback. **No physical results for
this new driver yet.** The internal boot profile is unchanged.

For the recorded machine only, with the verified Kingston and recovery path:

1. Save work, stay at the Surface and keep AC power connected. Boot the
   Kingston using Volume Down and Power. At its GRUB prompt enter
   `configfile /front-scene.cfg`, then select macOS. No default change.
2. Run `python3 tools/surface_orchard.py`. Require unbinned video trial,
   field wide, and **active extension 4**. A report of single-frame mode
   means the running driver is still the older one.
3. In Orchard Camera, choose Surface Front Camera and press Preview. Check
   for the white indicator, visible background, smooth movement and the
   measured window-title rate. Stop after a short sample. Confirm that
   the indicator goes out. If it stays on or shutdown is unconfirmed,
   stop testing and shut down. Do not retry a hardware shutdown fault.
4. For a framing or mode issue after a clean stop, use the commands below
   while idle. No restart is required to switch between these three fields.
   Boot normally to leave the experiment; `configfile /normal.cfg` is the
   separate rescue path.

```sh
ORCHARD_CAMERA_OUT=build/front-live bash scripts/build_camera.sh tools
build/front-live/front-field
sudo build/front-live/front-field standard  # restore the centre crop if needed
# After a clean Stop: use full to test the largest area, wide for the default.
```

For maintainers, run `python3 tools/surface_orchard.py --test` before
changing media. `tools/update_front_scene.py native` verifies the original
profile and exact replacement before swapping only the USB executable.
Use `check` for readback, `live` for the first continuous trial (select
`standard` before Preview), or `rear-id` to restore the known warmup trial.
All actions require the verified Kingston and installed Ubuntu mount paths.
The original warmup repair cannot promote either continuous build. The
separate guarded operation below accepts only the tested first build.

## Normal continuous startup

**2026-12-12, macOS 24G720.** Normal boot now references the exact
continuous executable tested on USB (`eeb3b0197556db9a...`), not the new
unbinned experiment. Its initial binned full mode failed. A root-owned
one-shot selector switches this particular build to `standard` before
login. It does not power the sensor or open a video client. It skips a
different system build, a missing or ambiguous driver, and any other UUID.
It cannot override the new USB trial's `wide` setting.

The previous warmup bundle and config were backed up privately and compared
before installation. Two independent builds matched the working USB driver.
The selector was tested by changing an idle driver from `full` to `standard`:
one launch, exit 0, status still `stream stopped`. The installer changed
only the camera executable. After a read-only remount the executable
matched, all 1,042 recovery files passed, the normal rescue profile was
intact and the OpenCore config hash was unchanged. No new validator findings.
**These checks are not a normal-boot preview test.**

The installed selector also tolerates late startup. It checks for the
injected driver up to three times (at most three seconds of deliberate
waiting), then on a unique matching build it reads the current field up
to four times (at most six further seconds). Only "not published" (77)
is retried. A different or ambiguous UUID, an unexpected value or a failed
setting change cannot trigger another write. There is no background polling
after the one-shot job exits. The delayed-service and failure paths were
tested with fixtures. On this Mac the previous script was backed up and
only the root-owned script was replaced. The second launch exited zero,
with `standard`, `stream stopped`, no open camera client and all nine
startup checks passing.

On the next ordinary internal boot, check the camera in Orchard. Confirm
`continuous video trial` (the driver's build name), `standard`, active
extension 4, an actual moving picture near 24 fps, and clean Stop. Do not
substitute the presence of the driver for a camera test.

```sh
python3 tools/surface_orchard.py
launchctl print system/art.lazying.surface-orchard.camera-field
```

### Maintainer procedure

This is a record of the existing qualified machine, not an installer for
unrelated systems. First confirm a live preview on the exact USB driver
in standard mode, then Stop. Keep the tested independent recovery media
and original warmup build. For this build only:

```sh
export ORCHARD_CAMERA_SIGNED_EXTENSION="/Applications/Orchard Camera.app/Contents/Library/SystemExtensions/art.lazying.orchard-camera-viewer.front.systemextension"
export ORCHARD_CAMERA_OUT=build/front-verified-live
ORCHARD_SCENE_WARMUP=3 ORCHARD_REAR_ID=1 ORCHARD_VIDEO_BURST=1 \
  ORCHARD_VIDEO_LIVE=1 ORCHARD_NATIVE_FIELD=0 bash scripts/build_camera.sh front-video
bash scripts/build_camera.sh normal-field
```

The startup files must sit under root-owned, non-writable-by-others
directories. Check that there is no existing job or destination before
installing. Under `/Library/Application Support/SurfaceOrchard/Camera`
install the verified `front-field-normal` as `front-field` (root:wheel
0755) and `camera/start-standard.sh` as `start-standard.sh` (root:wheel
0644). The script is invoked by `/bin/sh` from
`camera/art.lazying.surface-orchard.camera-field.plist`. Install that file
under `/Library/LaunchDaemons` (root:wheel 0644), bootstrap the single
job in the system domain, verify its exit and recheck the field. Never
run a system job directly from a checkout or USB.

Use distinct, verified mounts as in [normal front repair](#normal-front-repair).
The following operations never mount a partition, install a job, or restart:

```sh
# Recorded internal ESP read-only. Verify before, and again after a read-only remount.
python3 tools/surface_orchard.py --check-front "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"
# Only while the same verified ESP is writable, on AC, after a successful trial:
python3 tools/surface_orchard.py --enable-stream "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"
# Rollback only, under the same writable mount conditions:
python3 tools/surface_orchard.py --restore-warmup "$ESP" "$KINGSTON" "$INSTALLED_UBUNTU"
```

After rollback, the field job ignores the warmup driver. It can also be
booted out and removed independently after rollback. Removing just that job
while using the first continuous driver would leave the failed binned mode
selected on startup. For boot failure use the separate `configfile /normal.cfg`
or the Ubuntu rollback procedure. Never replace another machine's EFI.

## Video trial

Historical four-frame experiment, superseded on the USB by the continuous
trial above. Grouped snapshots are not continuous video.

Build 3 adds an embedded Dock icon, measured frame-rate display, and separates
selectable cameras from firmware-only sensors. A second ad-hoc viewer in the
user Applications directory was backed up outside Applications. Keep the
signed host in `/Applications`; do not add a Finder custom icon to the bundle.
On a disposable copy that change invalidated strict signature verification.

The new converter reconstructs a 640 x 480 BGRA image from the 640 x 480
RAW10 Bayer buffer instead of reducing each 2 x 2 cell to a single pixel.
It reflects boundaries to preserve Bayer phase. This adds output samples,
not extra sensor field of view. The original driver policy requests one
sample every two seconds. The new **extension** requests two per second
with the warmup driver and targets eight per second only with the new
four-frame driver. These are scheduling targets, not measured throughput.

The USB video trial (`EF9F4FB6-88D6-3B60-B832-8ECC5CA1B730`) is still
`configfile /front-scene.cfg`. It retains single-image reads and the
manual rear ID probe. The signed extension alone can request four complete
frames after three startup frames from eight non-recycled slots. The
existing timeout, indicator, DMA halt and PCI restoration checks apply
before copyout. The extension rejects inconsistent batches, prefetches at
most one group and clears buffered frames on Stop. Bursts are not continuous
sensor readout; inter-burst gaps and motion cadence need a live test.

The video profile passed USB readback. A reboot alone does **not** upgrade
the installed extension. Confirm the activated build separately as above.
With the video trial loaded and all preview clients stopped:

```sh
ORCHARD_CAMERA_OUT=build/front-video-trial bash scripts/build_camera.sh tools
build/front-video-trial/front-field
sudo build/front-video-trial/front-field wide
sudo build/front-video-trial/front-field standard
```

Use one mode at a time, then open Preview. Standard is the verified 640 x 480
center window. Wide is an experimental centered 1280 x 960 window with
two-to-one binning and the same transport size. The switch only selects a
fixed mode; it does not power the camera. It resets on boot. If wide fails,
stop and select standard. `tools/update_front_scene.py video` stages this
USB variant, and `rear-id` restores the earlier confirmed combined profile.
Both require the verified Kingston and installed Ubuntu paths.

### Windows reference

Read-only inspection of this unit's Windows SetupAPI records identified
MSHW0150 (OV5693), MSHW0151 (OV8865), MSHW0152 (OV7251) and PCI 10de:1c20.
The three sensor INF packages reported 30.18305.6.5127. These identify the
matching family of firmware tables, not interchangeable macOS drivers. No
OEM packages, calibration blobs, personal logs or signing material are part
of the repository. Do not enable the IR illuminator as part of RGB testing.

**Why the close-up?** On this machine the current `standard` field covers
640 of the 2,592 active front columns (24.7%). The trial fields cover 1,280
(49.4%) and 2,560 (98.8%). The difference is in the source window, not
the preview window. These percentages are sensor widths, **not angles**.
The [CIO2 line layout](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.c#L94-L101)
rounds 50-pixel groups up to 64 bytes each. In unbinned mode those three
windows need 832, 1,664 and 3,328 bytes per input row.

Run `python3 tools/surface_orchard.py --check-framing /Volumes/Windows`
with the matching Windows volume already mounted. This reads three pinned
SKY pipe configuration files from DriverStore, without executing them,
loading a driver, changing the boot path or opening a camera. No raw data
is saved. The [reader](../tools/camera_framing.py) checks the fingerprint,
record count, layout and repeated output sizes. Unknown profiles are refused.

| Module | Repeated sensor dimensions | Source pairs in standalone 640 x 480 entries |
| --- | --- | --- |
| Front OV5693 | 2592 x 1944 | 2542 x 1922 (8), 2550 x 1938 (8) |
| Rear OV8865 | 3280 x 2464 | 3232 x 2432 (8), 3276 x 2450 (8) |
| Infrared OV7251 | 648 x 488 | 648 x 488 (8) |

These field meanings are **inferred** from the three files, not a documented
Intel ABI. They suggest a much wider Windows front view; they do not identify
the live pipeline chosen by a Windows application. The closest Orchard
candidate is `full`, pending physical capture. To compare, keep the screen
position and distance fixed and compare the same objects at the left and
right edges of the preview. There is no need to record or share a picture.

### Optical estimates

On this Surface, `./orchard optics /Volumes/Windows` independently checked
the three known SKY pipe profiles and the matching CPFF files in DriverStore.
The [reader](../tools/camera_calibration.py) uses only those six local files.
It checks hashes, container lengths, unique module records, geometry,
RAW10 range and shading-grid sizes. No Windows code runs, no camera starts,
and the driver files are neither copied nor included in a build.

[Intel's optics definitions](https://github.com/intel/ipu6-camera-bins/blob/main/include/ipu6/ia_imaging/ia_cmc_types.h#L480-L495)
give the units. Unlike a [newer IPU6 example](https://jetm.github.io/blog/posts/ipu6-aiqb-calibration/#the-aiqb-binary-format),
the three SKY files here start the AIQB record chain at byte 56 and have
a separate HALB section. The focal length and pixel pitch, together with
the maximum array dimensions, yield these **rectilinear estimates**:

| Sensor | Focal length / pitch | Profile H x V | Orchard H x V |
|---|---|---|---|
| OV5693 | 2.67 mm / 1.40 um | 68.4 x 54.0 | 67.7 x 53.4 degrees at full |
| OV8865 | 3.57 mm / 1.40 um | 65.5 x 51.6 | 64.2 x 50.4 degrees nominal |
| OV7251 | 1.24 mm / 3.00 um | 76.2 x 61.1 | No live video |

The angle is twice the arctangent of the half-span divided by focal length,
using the same units. Front standard is about 19.0 degrees horizontally,
wide 37.1, full 67.7. The rear profile includes 3,280 columns; relative to
the **3,264 active columns**, the 3,200-column nominal span is about one
degree narrower. These are not physical measurements. Distortion, sensor
boundaries and meeting-app cropping can change the view.

Each color profile has five lens shading grids and six
[lighting references](https://github.com/intel/ipu6-camera-bins/blob/main/include/ipu6/ia_imaging/ia_cmc_types.h#L568-L586).
The reader checks both matrices per reference for unit row sums, allowing
one Q16 step. The Q8 ratio interpretation is inferred, not a measurement
of the raw feed. No shading grid, focus command, illumination or sensor
configuration is applied by this check.

### Rear receiver test

Run `python3 tools/surface_orchard.py --test` on macOS. The rear fixture
uses memory in place of the PCI registers and DMA buffers. It exercises the
actual CIO2 receiver code on port 0, four lanes, with the
[OV8865 SVGA mode](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L1120-L1180)
and [360 MHz link and static colour bars](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L1320-L1333)
as reference settings. An 800 x 600 RAW10 frame fits in 150 pages at
1,024 bytes per line. A 1,632 x 1,224 frame would exceed the 2 MiB limit
in `FrameMemory.cpp`; the test does not raise that limit.

The fixture covers the fourth completed slot, short transfers, stop,
mirrored bars, a damaged sample and a black frame. The validator samples
eight distinct, horizontally uniform bars at twelve heights; it returns
only a Boolean, not an image. The host test and address/undefined-behaviour
sanitizers passed. This code is **not connected to a live rear sensor**.
The installed probe still reads the ID only. A verified OV8865 initialization,
pattern readback, physical capture and shutdown are needed before adding a
rear scene source to the signed extension.

### Rear pattern build

**2026-12-12, built and simulated only.** The optional `rear-bars` target
adds a one-use rear diagnostic to a separate unbinned trial build. Neither
the installed driver nor the Kingston front-scene profile was replaced. Neither normal
startup nor the viewer can request this test. There is no rear scene video,
IR access, actuator command, arbitrary register interface or image export.

The host recorder uses the [Linux v6.12 OV8865 driver](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c)
(Bootlin, GPL-2.0-or-later) for register data and calculations. The source
and generated table stay in the ignored build tree. The recorder verifies
the source hash before compilation and substitutes a recording bus for Linux
I/O. It selects the 19.2 MHz external clock, four lanes, 360 MHz link and
800 x 600 RAW10. It preserves masked updates. Both the hash of the 274-step
trace and the static pattern setting are checked before building the kext.
Changing the reference, output format or mode requires a new review.

From the project directory, with the pinned Voodoo dependencies and signed
camera extension already available, this builds and tests **without installing**:

```sh
mkdir -p build/rear-research
curl -fsSL -H 'Accept: application/vnd.github.raw+json' \
  'https://api.github.com/repos/torvalds/linux/contents/drivers/media/i2c/ov8865.c?ref=v6.12' \
  --output build/rear-research/ov8865.c
export ORCHARD_OV8865_SOURCE=build/rear-research/ov8865.c
export ORCHARD_CAMERA_SIGNED_EXTENSION="/Applications/Orchard Camera.app/Contents/Library/SystemExtensions/art.lazying.orchard-camera-viewer.front.systemextension"
ORCHARD_CAMERA_OUT=build/rear-bars bash scripts/build_camera.sh rear-bars
codesign --verify --strict build/rear-bars/OrchardFrontVideo.kext
build/rear-bars/rear-bars  # read-only, exit 77 on the regular driver
```

The gated driver requires one explicit administrator action while awake,
with the front stream closed and all capture resources idle. It checks the
indicator before releasing reset, validates the exact sensor before any
register write and again after reset, and reads back the mode in standby.
Only after verifying static bars does it request a six-slot receiver and
one short stream. It polls for the fourth complete frame, checks the
indicator and pattern again, stops, and verifies eight solid bars only
after DMA has halted. It does not return frame bytes or save a photo.
Unconfirmed reset or clock shutdown leaves the indicator requested on.
Unconfirmed shutdown blocks further captures. A physical trial still
requires the independent verified recovery path, saved work and an operator
at the machine; no diagnostic is run by the build or at boot.

The simulated sensor test injected failures across 304 bus operations and
575 indicator checks, including lost write acknowledgements. Wrong sensor
IDs, mismatched readbacks, receiver errors and shutdown faults were also
rejected. Address and undefined-behaviour sanitizers passed on the host
fixture. The test build passed signature verification and the two existing
continuous front variants rebuilt to their recorded hashes. **Not tested:**
real rear register acceptance, MIPI data, physical lamp and shutdown,
subsequent front-camera use, or sustained rear capture.

### Combined camera trial

The Kingston now also contains **`configfile /camera.cfg`**. This is an
optional entry, not a new default or a rename of `front-scene.cfg`. The
trial uses the unbinned sensor windows described above, the signed build
4 viewer/extension, a faster integer RAW10 reducer and the manual rear
colour-bar diagnostic. The GPU remains hidden. No camera starts at boot.

**Readback, 2026-12-12:** all 385 profile files matched the original scene
profile except the one camera executable (UUID
`2A54B276-7D3B-3659-9E05-35F0C3D373B1`). A second verification checked
the new folder, the preexisting unbinned profile, normal rescue and 1,042
recovery files. The five-second picker and Intel and Marvell configuration
match the camera baseline. The internal camera installer rejects the new
executable.

**Physical check, 2026-12-12:** the same-boot login observer identified
the packed driver and `wide`. The owner saw a wider picture in Orchard
Camera. Build 4 was active and the driver reported `stream stopped`,
with both rear diagnostics idle. The guarded selector then switched to
`full` while the camera was closed. Independent IORegistry readback
confirmed the new setting on this boot. No internal boot file changed.

The 640 x 480 viewer title describes the delivered image in every mode.
`python3 tools/surface_orchard.py` now shows the requested sensor window
and its percentage of the 2592 active columns. That ratio is not an
angular measurement. The previous stopped state survives a field change:
it cannot confirm delivery, colour, frame rate or shutdown for the newly
selected mode. A fresh preview in that mode is necessary.

With work saved, AC connected, a cool machine, the independent recovery
path and a person at the Surface, the intended order for **one** trial boot is:

1. Boot the Kingston, enter `configfile /camera.cfg` in GRUB and select macOS.
   Run `python3 tools/surface_orchard.py`. Look for `packed video and rear
   bars trial`, `wide`, active extension 4 and an idle rear pattern.
2. Open Orchard Camera and briefly preview Surface Front Camera. Confirm
   the white light, background in view and a moving image. Check actual
   frame rate, Stop, indicator off and `stream stopped`. There is no
   physical success implied by an advertised 24 fps.
3. **Only after clean Stop** on this installation, run `sudo -v` in the
   local terminal, then `python3 tools/surface_orchard.py --set-field full`
   to select the 2560 x 1920 sensor window. `wide` selects 1280 x 960 and
   `standard` the known framing of 640 x 480. Each is a new preview, not
   a restart. The command uses the verified daily selector for this boot
   only. It checks the driver, AC power, idle state and field readback.
   It does not open the camera, verify the LED or prove the last preview
   used a particular field. If the light stays on or shutdown is
   unconfirmed, shut down and do not retry.
4. With all camera apps closed, the rear tool without arguments reads
   status. Only for an attended hardware test, on the confirmed trial,
   `sudo build/rear-bars/rear-bars --probe` requests a **single** short
   sensor colour-bar check. Check the physical rear indicator and shutdown.
   Never treat a failed test as permission to bypass the light or frame
   validation. After a clean pass, recheck the front preview. No images
   are returned to the helper.
5. Restart normally to leave this profile. `configfile /normal.cfg` remains
   the separate rescue entry. The normal camera mode is still standard.

The packed reducer reads four adjacent 10-bit sites at once, removes each
32-byte block's six padding bits and accumulates the two Bayer phases
separately. Twenty complete test packets, including white, black and
random padding, matched the reference byte-for-byte. Sanitizer checks
passed. At around 2.4 GHz the host comparison measured 5.91 to 2.19 ms
for wide and 10.98 to 5.92 ms for full. A much slower sample under load
measured 94.15 to 43.60 ms for full, over the 41.67 ms frame budget even
before display processing. See [CPU limits](references/STALLS.md).
These CPU timings measure neither DMA nor delivered video rate.

The offline test and combined build also compile the production
`LiveDevice` start/read/stop path and receiver against in-memory PCI,
sensor, GPIO and DMA models. The same instance runs ten deliveries in
each mode, crossing the eight-slot boundary. The test checks the selected
window, warmup, band placement, timestamps and resource release, then
injects 24 setup failures and four input-sync failures. Empty and oversized
frames, light loss and a failed reset are rejected. A simulated failed
reset leaves the indicator asserted and reports unsuccessful shutdown.
This covers software handling, not actual sensor register acceptance,
electrical behaviour, DMA timing or physical indicator operation.

Maintainer commands after the [rear build](#rear-pattern-build), with the
exact installed signing identity and verified distinct mounts. No argument
other than explicit `--usb` writes to the stick. Existing entries are never
overwritten; use `--check` for the prepared one.

```sh
BUNDLE=build/rear-bars/OrchardFrontVideo.kext
python3 tools/stage_calibration.py "$BUNDLE"
python3 tools/stage_calibration.py "$BUNDLE" --usb "$KINGSTON" "$INSTALLED_UBUNTU"
python3 tools/stage_calibration.py "$BUNDLE" --check "$KINGSTON" "$INSTALLED_UBUNTU"
```

### Rear preview development before build 5

**Build 4 and earlier.** The released extension used only the front source.
Neither the rear ID command nor the pattern probe returns a scene. The
combined calibration boot cannot add a rear video device by itself.

The in-process CMIO fixture exercises one provider with separate persistent
device and stream IDs. Clients of the same camera share a connection. The
second camera gets busy until the first has closed. Removing one source
retires its stream without closing the other. The proposed rear scene packet
is 800 x 600, 1024 bytes per row of IPU3 RAW10, with a separate magic,
ordered host timestamps and a 300 ms freshness limit. Padding-only packets,
test patterns and front packets are rejected. The nominal 24 fps is a
fixture schedule, not a measurement. A synthetic red quadrant checks BGGR
and the 180-degree rotation after demosaicing, not physical colour accuracy.

The development viewer identifies each Surface source by UUID, limits the
format by sensor and fits the complete delivered image. One pending frame
per preview replaces outdated work when the UI is busy. Stop discards it.
There is one inactivity timer, not ten seconds of queued per-frame callbacks.
This fixture did not replace the installed notarized build 4.

```sh
export ORCHARD_CAMERA_OUT=build/rear-cmio
python3 tools/surface_orchard.py --test
bash scripts/build_camera.sh cmio
bash scripts/build_camera.sh viewer
```

These commands do not start a service or activate a device.

## Dual video trial

**2026-12-12, 24G720, Surface Book 2 15-inch.** On the calibration boot the
owner reported the wider picture, then nearly the full upper body after
selecting `full`. No independent frame-rate measurement for that window.
With the front stopped and no clients, a single attended rear pattern probe
reported **OV8865 bars verified**. The driver checked the fourth complete
800 x 600 frame, the eight bars, the indicator GPIO and teardown. The
helper received no scene or image. GPIO readback does not substitute for
checking the actual light.

**Software on the Surface.** The local development archive was rejected by
taskgated. The Developer ID export of that archive passed notarization,
stapler, designated requirements, Gatekeeper and distribution checks. The
previous build 4 app and a tested rollback ZIP are in a private directory.
Build 5 activated without restart. Relaunching the viewer after activation
restored front discovery. On this **calibration** boot the new extension's
inventory still reports no rear scene source, as intended.

**One attended trial boot.** The Kingston now has a new, optional
`configfile /video.cfg` on its GRUB command line. Do not select
`camera.cfg` for rear video. Save work, keep AC and the base attached and
remain at the Surface. This profile uses the Intel panel, the existing
radio and a five-second OpenCore picker. USB GRUB has a separate Ubuntu
default. No boot order, internal EFI or security policy was changed.

1. Select macOS. In this repo, run `python3 tools/surface_orchard.py`.
   Require `front and rear video trial`, full field, both camera states
   idle and viewer and extension 5. Use the signed viewer only.
2. Choose **Surface Rear Camera** in Orchard Camera, then Preview. Check
   the physical indicator, motion, orientation, brightness and the 800 x 600
   title and rate. Stop; check the indicator goes out, rear status becomes
   `stream stopped` and no client remains. Do not retry on a stuck light or
   unconfirmed shutdown. Shut down instead.
3. Only after a clean Stop, select **Surface Front Camera** in the same
   app. Check the full view, motion and Stop. Only one camera may stream.
   Selecting another camera stops the current preview. There is no IR
   capture, background camera or image upload. For rollback use the normal
   internal boot without the Kingston; the USB `normal.cfg` rescue also remains.

### What is different

The USB executable is SHA-256
`140d27eb34895cc7ce4a17cf1f22c5fc24d514f3e7260ca5e0c3bd81e7b81481`
(UUID `7D4645E7-A8F8-3ED7-A649-345469FB6241`). Only that file
differs from the 385-file scene baseline, so the old front-only OpenCore
comment is unchanged. The 1,042 recovery files, earlier camera entries
and normal rescue passed readback. An independent before/after inventory
of 4,625 existing SB2 files and root shortcuts matched. No existing entry
was replaced. This is **not** a normal-boot promotion.

The rear client uses connection 1, selector 3 and a distinct 614,448-byte
packet. The front client remains on connection 0, selector 2. Both use
the same signed sandboxed CMIO extension and exclusive controller. No rear
diagnostic commands are exposed on this boot. The receiver uses port 0,
four lanes and eight slots. While in standby the driver verifies the sensor
and the proven setup, disables the pattern and checks readback. For the
[OV8865 SVGA timing](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c)
the requested frame length is 2,400 lines at 1,250 clocks/line and 72 MHz.
The **target** is 24 fps, with fixed 20 ms exposure and 2x analog gain,
not automatic exposure or a measured video rate. The first three complete
frames are discarded. Indicator loss, bad DMA sync, invalid geometry or a
failed watchdog stop the stream. A failed shutdown blocks further capture.

The host simulation passed 48 rear frames, switch to full front, 320 bus
failure cases and 589 indicator failure cases. Native and CMIO fixtures
also passed AddressSanitizer and UndefinedBehaviorSanitizer. Two independent
kernel builds matched, 376 imports resolved and the earlier calibration
and daily drivers still built to their prior hashes. None of that verifies
actual rear scene delivery, the physical light, disconnect or sleep.

### Rear exposure experiment

**Host only.** Build 10's Enhanced option changes rendering. It cannot
recover clipped sensor values. The existing camera driver still uses 20 ms
and 2x. There is no exposure switch in Zoom, the viewer or the installer.
This separate experiment leaves both camera packets and the lens window
unchanged. No IR, focus, front sensor or timing registers are adjusted.

The [meter](../camera/include/RearMeter.hpp) samples green on 1,200
BGGR tiles of the 800 x 600 RAW10 image. It subtracts the same 64-level
pedestal as Enhanced, emphasizes the center, limits bright outliers and
has a dead band around the target. Two matching trends are required before
changing exposure. For simulated 50/60 Hz lighting it prefers whole
half-mains periods at 57,600 lines per second. Below one period at 1x,
shorter shutters can still show bands. Gain is limited to 1x through 4x.

The [sensor controller](../camera/include/RearExposure.hpp) uses the
[OV8865 group hold and delayed launch](https://www.pdapply.com/upload/OV8865_COB_DS_1.3.pdf#page=43)
and [manual gain encoding](https://www.pdapply.com/upload/OV8865_COB_DS_1.3.pdf#page=79).
It checks standby, group layout, real-gain mode, indicator and camera ID.
During a stream it groups just the five exposure/gain bytes, then waits
for three subsequent frames spanning at least 80 ms before readback.
Any failed transaction or mismatch ends capture, including a lost
acknowledgement after launch. No retry or arbitrary register interface.

Use the pinned OV8865 source from the next section. The optional
`ORCHARD_SENSOR_DEPS` from the camera builds adds unlinked kernel objects.

```sh
ORCHARD_OV8865_SOURCE=build/rear-research/ov8865.c bash scripts/build_camera.sh rear-meter
```

The [fixture](../tests/camera_rear_meter.cpp) passed ASan/UBSan for 960
RAW levels, 600,000 exposure inputs per profile, eight brightness stages,
one-frame flash rejection, rapid callbacks, late readback, 31 bus errors
and 42 indicator failures. The [live simulator](../tests/camera_live.cpp)
also exercised both profiles through startup, 48 rear frames, 12 interrupted
update positions, reset, and a full front switch. Both previous driver
executables rebuilt byte-identically. The experiment produces no kext.
Real response time, brightness, flicker and continuity remain unmeasured.

### Reproducing this trial

Use the [signing procedure](#installed-notarized-viewer-and-scene-trial-2026-12-03)
with an authorized team and the pinned OV8865 source above. On the recorded
installation only, `python3 tools/update_camera_app.py "$release/Orchard Camera.app"`
checks the active build 4 and candidate build 5 without installing. Add
`--install` only with all camera clients closed. It verifies a restored
ZIP and atomically swaps bundles. Choose **Enable Surface Cameras** in the
app menu, then quit and reopen it. Do not reinstall an already active build.

```sh
export ORCHARD_OV8865_SOURCE=build/rear-research/ov8865.c
export ORCHARD_CAMERA_SIGNED_EXTENSION="/Applications/Orchard Camera.app/Contents/Library/SystemExtensions/art.lazying.orchard-camera-viewer.front.systemextension"
export ORCHARD_CAMERA_OUT=build/dual-video
bash scripts/build_camera.sh dual-video
BUNDLE="$ORCHARD_CAMERA_OUT/OrchardFrontVideo.kext"
python3 tools/stage_calibration.py "$BUNDLE" --dual
python3 tools/stage_calibration.py "$BUNDLE" --dual --check "$KINGSTON" "$INSTALLED_UBUNTU"
```

On a new verified stick only, replace `--check` with `--usb` once from the
stopped, verified calibration boot. Other machines, teams or OS builds
must qualify their own profiles. Do not weaken the checks.

## Devices trial

On 2026-12-12 the owner confirmed live front and rear views on devices.cfg,
but reported poor image quality. AVFoundation advertised 640 x 480 front
and 800 x 600 rear BGRA at 24 fps. Both drivers reported `stream stopped`
with the full front field selected. This is not a rate measurement. A
single attended CAM3 standby request returned `OV7251 ID 0x7750 in standby`.
No emitter or IR image was requested. The subsequent [radio startup
panic](NATIVE-WIFI.md#startup-panic) retires that radio build. Use the
separate video profile for camera work with the previous radio.

The [optional lab](NATIVE-WIFI.md#combined-lab) reuses just the signed
camera executable from this experiment with the newer station radio.
It does not enable an infrared stream or the emitter. Registration of
CAM3 and a standby ID are not evidence of a camera with a verified
[privacy indicator](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/camera-privacy-controls).

Firmware SKC2 supplies clock D13 and reset F10, not a verified indicator.
The third 64 KiB GPIO resource is COM3 at 0xfdac0000, **not** COM2.
[Sunrise Point LP pin numbering](https://github.com/torvalds/linux/blob/v6.12/drivers/pinctrl/intel/pinctrl-sunrisepoint.c)
puts GPIO 130 in the I2C5_SDA-capable pad. If ownership, GPIO function,
direction, lock, idle level, provider, busy state or address differs, do
not repurpose that pad. The fixed [OV7251 identification](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov7251.c#L30-L33)
is 0x77 and 0x50 at 0x300a/b. Read the standby register only on a match.
No image DMA, emitter, exposure, stream writes or arbitrary I2C request.
Attempt reset and clock shutdown on all powered paths, and block the device
on unconfirmed shutdown. Sharing a bus does not make the RGB light valid for IR.

The read-only `python3 tools/trial_devices.py` check found a single Intel
I2C2 controller (9d62) with CAMF at 0x36, and I2C3 (9d63) with CAMR at
0x10 and CAM3 at 0x60, all 7-bit at 400 kHz. This checks the registered
VoodooI2C paths and control nodes, **not** a sensor response. The infrared
request refuses changed topology or ambiguous GPIO controllers before
calling the helper. The kernel checks device and pad state independently.

The matching Windows OV7251 MSHW0152 INF distinguishes a flash setting
from the sensor pipeline. It does not establish visible indication.
The [INT3472 GPIO definitions](https://github.com/torvalds/linux/blob/v6.12/drivers/platform/x86/intel/int3472/common.h#L17-L21)
identify 0x0c as clock and 0x00 as reset; SKC2 has no 0x0d privacy output.
Do not drive a flash as a substitute for the [Surface privacy light](https://support.microsoft.com/en-us/surface/camera/take-photos-and-videos-with-surface).
Similarly, the rear sensor's focus motor is separate from the stream.
This trial neither moves it nor makes camera registration depend on it.
An [IPU3 report on a 13-inch SB2](https://github.com/linux-surface/linux-surface/issues/2223)
describes a nonresponding motor blocking other cameras. That report is not
evidence that this 15-inch unit has a defective lens. Test focus using a
near and far object separately from image orientation and frame rate.

Set the signed-extension and pinned OV8865 variables as in the dual build;
unset `ORCHARD_CAMERA_OUT`, then run `bash scripts/build_camera.sh device-video`.
The standby simulator passed 11 injected failures. Rear simulation passed
48 frames, 320 bus faults and 589 indicator faults. The kext resolved
376 imports on 24G720. No live image or sensor operation ran during build.

### Infrared receiver simulation

`python3 tools/surface_orchard.py --test` now exercises both the standby-ID
fault cases and a [one-lane receiver fixture](../tests/camera_infrared_receiver.c).
It links the CIO2 code to simulated registers and buffers instead of the
IOKit client. No hardware activation, changes to the signed extension,
additional boot or image files. Kernel access on `devices.cfg` remains
limited to the standby check for this sensor.

The [INT347E bridge entry](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu-bridge.c#L64-L66)
uses a 319.2 MHz link. The [sensor timings](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov7251.c#L626-L681)
include the board's 19.2 MHz clock and 640 x 480 output. The bus format is
[monochrome Y10](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov7251.c#L1085-L1099),
not front or rear Bayer. Do not assume the 648 x 488 dimensions found in
Windows profiles are the transmitted frame size. At 832 bytes per packed
line, the fixture receives 399,360 bytes in 98 pages on port 2. It leaves
the other ports disabled, rejects incomplete and oversized descriptors,
stops before decoding and releases every allocation under 11 injected faults.

The [ISP](../camera/core/oc_isp.c) unpacks full-scale luminance directly to
BGRA, preserving row order. The test checked all 307,200 pixels against
independent rounding for all 1,024 intensities with nonzero padding and
unaligned output rows. Overlap and invalid sizes failed before writing.
The simulation passed with ASan and UBSan. No real black level, physical
orientation, privacy indication, illumination or IR exposure is inferred.
Do not expose a virtual IR camera on the basis of a synthetic picture.

#### IR clock verification

Do **not** reuse the earlier Linux clock table unchanged. A
[Surface Book 2 patch report](https://lkml.iu.edu/2611.1/17156.html)
describes three relevant problems. The only link in the firmware list is
entry 1 in the driver table, [not entry 0](https://lists.openwall.net/linux-kernel/2026/11/13/500).
The old [PLL1 ordering](https://lists.openwall.net/linux-kernel/2026/11/13/595)
gives the right final link but an out-of-range oscillator. The
[pixel array clock](https://lists.openwall.net/linux-kernel/2026/11/13/269)
is separate from CSI-2 bandwidth. Blanking must also follow the selected
frame interval. These are independent reports, not measurements on this unit.

The [timing model](../camera/core/oc_ir_timing.h) uses a 19.2 MHz input,
638.4 MHz intermediate oscillator, 319.2 MHz link and 48 MHz array clock
with 928 clocks per line. The receiver fixture repeats all buffer checks
at each mode. The [reference test](../tests/ov7251_reference.c) compares
both the timing and the sensor data against the pinned Linux v6.12 tables
and detects the three old clock discrepancies. It compiles declarations
and data only in a temporary directory, without producing a register script.

```sh
python3 tools/ov7251_profile.py "$LINUX_6_12/drivers/media/i2c/ov7251.c"
```

| Modeled fps | Frame lines | Blank lines | Exposure limit, lines |
|---:|---:|---:|---:|
| 30.0024 | 1,724 | 1,244 | 1,704 |
| 60.1443 | 860 | 380 | 840 |
| 90.4268 | 572 | 92 | 552 |

This is not a stream or a choice of safe exposure. The reported IR
emitter connection is not a visible camera-use indicator. The emitter,
capture and public camera endpoint remain disabled for IR.

#### Passive IR readback

The matching MSHW0152 Windows driver references an IR flash, not a
dedicated indicator GPIO. The Surface Book 2 [strobe report](https://lists.openwall.net/linux-kernel/2026/11/13/270)
connects that emitter to the sensor output controlled by SC_REG5. The
three reference modes start with the output pads disabled. Their nonzero
frame pattern alone does **not** mean that a light is on. Follow
[Microsoft's indicator guidance](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/camera-privacy-controls):
identify and verify a visible indicator independently before trying a
physical stream. Do not assume that the front RGB light covers CAM3.

The [readback checker](../camera/core/oc_ir_readback.h) compares a fixed
33-byte sequence of observations: identity, disabled pads on either side
of mode selection, both PLLs, output dimensions, line and frame lengths,
exposure and the reference strobe defaults. It repeats the mode and pad
checks at the end. The shorter output check is separate from full mode
qualification. Neither operation writes a register or accepts a list of
user-supplied addresses. Only a synthetic reader exists; a matching
snapshot cannot establish actual illumination or uninterrupted protection.

Use the reference command above or set `ORCHARD_OV7251_SOURCE` to the
same file for `bash scripts/build_camera.sh test`. ASan/UBSan passed
18 synthetic cases (three rates, three exposures, standby/stream)
and rejected 5,346 missing or single-bit-corrupt reads at every position.
The old PLL ordering and wrong stream state failed separately. The
standby-only kernel adapter has not been extended to read these registers.

#### White indicator and passive standby trial

The separate `ir-guard` build is staged only on the optional
[combined lab](NATIVE-WIFI.md#combined-lab), not on the normal boot.
It reserves CAMF and
CAM3 under the existing video lock, refuses a live camera or power
transition and replaces the old identification action in this variant.
It does not add IR capture to the app. The [interlock](../camera/include/InfraredSafety.hpp)
uses the front white indicator, not an illuminator. This follows
[Microsoft's guidance for RGB and IR](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/camera-privacy-controls)
and requires independent physical confirmation on this unit.

With the same signed extension and OV8865 inputs as the dual build:

```sh
bash scripts/build_camera.sh ir-guard
build/ir-guard/ir-guard
```

The second command observes only. On the standby-only boot it returned
77 with no request. Do not replace the running camera in place. On the
independently verified lab trial, with someone at the physical panel,
both lights off, work saved and no camera clients, an administrator can
request `--pulse` once. The request checks for idle sensor GPIOs and
cycles the white lamp alone for about 1.2 seconds. No I2C transactions.
If the light isn't visibly white, stays on or another light appears, stop.
GPIO readback is not proof. Only the person who saw it can confirm the
separate `--standby` prompt. Each check is single-use per driver instance.

The second action requires the indicator again, leaves the front RGB
sensor off and reads CAM3's ID, SC_REG5, MODE_SELECT and SC_REG5 again.
The two pad reads must both be zero and the mode must be standby.
No sensor register writes, frame buffers or illumination requests.
Check the lamp and RGB interlock between reads. Always attempt reset
and clock shutdown after starting power. Uncertain shutdown blocks the
camera service and does not request lamp-off. Stop and recover via the
normal boot, never repeat a failed or uncertain action.

Two local builds matched. Of 379 imports, 376 resolved to the pinned
Apple collection and three to the trial's VoodooSerial binary. The
[sanitizer fixture](../tests/camera_infrared_safety.cpp) rejected 196
single-fault cases including lost acknowledgements, 14 initially busy
states and five bad reads. The original `device-video` executable rebuilt
unchanged.

**Attended hardware check, 2026-12-14, binding-9 lab:** The owner
confirmed the white pulse. The driver recorded a completed indicator
cycle. One separate guarded standby operation then identified the OV7251
and reported zero for SC_REG5. No stream, frame DMA, scene capture or
illumination was requested. These results do not validate the lamp or
shutdown during capture. Do not repeat either single-use check on the
same boot or extend this observation to an untested camera build.

For comparison the rear OV8865 uses [automatic sizing, binning and subsampling](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L1120-L1151)
for its 800 x 600 output. The output width alone does not imply a centered
800-column sensor crop. Check the real framing, orientation and colour with
the attended rear preview; a test pattern cannot validate optics.

#### IR vertical pattern

**Attended result, 2026-12-14, 24G720, binding-11:** The owner saw
only the white indicator pulse and go out. Guarded standby confirmed
the OV7251 and disabled output pads. One pattern request completed
three warmup frames, accepted a 640 x 480 RAW10 frame with vertical
bars, and verified shutdown. The read-only helper confirmed the result
on the same driver instance. The owner confirmed both lights were off
and the panel was visible afterwards. No image was exported, no
illuminator was requested and no scene or CMIO IR device was tested.
Do not repeat this sequence on that boot.

The [test variant](../camera/kext/InfraredTrial.hpp)
can be built either as an unlinked object (`ir-pattern`) or as a signed
private lab driver and [one-shot helper](../camera/tools/ir_pattern.c)
(`ir-trial`). Neither command installs or activates the driver.
The [guarded standby build](#white-indicator-and-passive-standby-trial)
is for the earlier physical checks. A successful ID, white LED or test
pattern would not establish that a real IR scene is visible.

Use the pinned VoodooSerial and VoodooGPIO dependencies from the dual
camera build and the original Linux v6.12 camera source files:

```sh
export ORCHARD_OV7251_SOURCE="$LINUX_6_12/drivers/media/i2c/ov7251.c"
export ORCHARD_OV8865_SOURCE="$LINUX_6_12/drivers/media/i2c/ov8865.c"
bash scripts/build_camera.sh ir-pattern
# For the linked variant also set ORCHARD_CAMERA_SIGNED_EXTENSION as for ir-guard.
bash scripts/build_camera.sh ir-trial
build/ir-trial/ir-pattern
```

The no-argument helper is read-only; it returned 77 on the older guarded
boot. Two clean builds matched UUID `A71AFDC5-667E-3E38-B87D-48FA88123404`,
SHA-256 `3df9be0c8c6bff7439e5aa44793f05d5c1a5a8bb34edfc1e9bfdccb8160b5ab5`
and the same 379 kernel imports as the guarded standby driver. The
signature and property list were checked. The [paired lab](NATIVE-WIFI.md#binding-11-session-trial)
requires exactly this camera and station revision, not a live replacement.

On a separately verified, attended boot with work saved, camera clients
closed and the radio still detached, start with `./orchard check-lab-boot
--require-session`. Stop unless the camera is idle and the pattern locked.
For Wi-Fi only, skip the entire sequence. Otherwise an administrator must
be present for each explicit operation:

1. `python3 tools/trial_devices.py ir-pulse`: confirm the white indicator
   alone lit and went out. A prior boot's observation is not sufficient.
2. `python3 tools/trial_devices.py ir-standby`: the observer confirms
   the light at the prompt. Require a successful OV7251 standby read.
3. Only with that fresh confirmation, within 60 seconds, run
   `python3 tools/trial_devices.py ir-pattern` at a local terminal. Verify
   the indicator turns off. Stop on any unexpected light or status.
   A power transition or RGB capture cancels the pending test. Do not
   retry on an uncertain result or start another hardware experiment.

The pattern helper requests only a fixed vertical pattern. It cannot request an
exposure setting, a register change, an image or illumination. The
signed extension exposes only the two color devices on this boot.

The [reference tool](../tools/ov7251_profile.py) selects only the 30 fps
VGA standby data. It omits the output pad register and **all** strobe
settings, then checks the digest of 105 unique entries. Generated data
stays under `build/`. See the [sensor's vertical pattern control](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov7251.c#L993-L1013)
and [Surface strobe report](https://lists.openwall.net/linux-kernel/2026/11/13/270).
Nothing requests illumination. Immediately after software reset, before
programming the PLLs, check the idle output pads and the read-only
observations at 0x3b81, 0x3b8c and 0x3b8d against [table 7-9](https://dlscorp.com/wp-content/uploads/2019/02/ov7750_ov7251_csp3_rev1f_ds_2.12.pdf#page=88).
Never program these controls to correct a mismatch.

The first simulator incorrectly initialized PRE_ISP 00 to zero.
[Table 7-18](https://dlscorp.com/wp-content/uploads/2019/02/ov7750_ov7251_csp3_rev1f_ds_2.12.pdf#page=110)
lists 0x0c for 0x5e00. Check for 0x0c after reset and again just before
enabling bars. As in the [reference driver's read](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov7251.c#L1739-L1743)
and test control, change only bit 7 (0x0c to 0x8c), retaining the
pixel-order bits. These checks passed on the attended binding-11 boot.
Investigate any other value before use.

The one-shot path requires the white indicator trial and guarded standby
on the same instance. The request expires after 60 seconds, a color
capture or a power transition. It reserves CAM3, CAMF, CAMR and CIO2,
checks for inactive receivers and keeps the white indicator on until
reset, clock shutdown and DMA stop are confirmed. The [controller](../camera/include/InfraredPattern.hpp)
reads back identity, disabled output pads, clocks, geometry, exposure,
gain, pattern and stream state. A failed write can still have reached
the sensor. Cleanup attempts reset, clock-off and receiver shutdown
independently. Unconfirmed shutdown blocks the service.

Before starting CIO2 and again after confirmed shutdown, the pattern build
[checks the DMA mappings](../camera/include/InfraredMappings.hpp) for the
descriptor table, two scratch allocations, six image planes and their
six page lists. It synchronizes in the appropriate direction and compares
the prepared command, CPU memory, allocation length and every 4 KiB device
segment against the original allocation. These 597 pages must be disjoint
and within the receiver's 39-bit range. This checks the driver's mappings,
not isolation from other devices.

The [table check](../camera/include/InfraredFrame.h) uses the receiver's
own [descriptor layout](../camera/core/oc_fbpt.h) (compare
[Linux CIO2](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.h#L394-L423)).
Check all page numbers, including padding, six active slots, and the 26
unused slots. After stop, recount complete frames and compare the selected
slot's control, frame number, byte count and buffer with the original
observation. An incomplete first frame must not shorten the warmup.
`bash scripts/build_camera.sh test` exercises this without sensor sources
or hardware: 3,642 mapping faults, 176 pre-start and 156 post-stop faults
were rejected under ASan and UBSan.

**IR receiver ownership (2026-12-14, offline).** A successful idle sample
before configuring the sensor is not enough. The [receiver checks](../camera/include/InfraredReceiver.h)
repeat after preparing the buffers and again after resuming the receiver.
All 20 DMA channels and all four CSI inputs and backends must be idle.
Before enabling the test stream, after enabling it and after collecting
the frame, only channel 0 and input 2 may be active. Check the programmed
table address, one lane and disabled top-level interrupts. Compare the
[CIO2 start sequence](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.c#L435-L469)
and [DMA register layout](https://github.com/torvalds/linux/blob/v6.12/drivers/media/pci/intel/ipu3/ipu3-cio2.h#L219-L233).

After stop, confirm the halt and the exact table address before removing
that reference. Do not clear an unexpected pointer or free potentially
active buffers. The [memory-backed receiver](../tests/camera_infrared_receiver.c)
rejected 52 idle, 59 running and 58 post-stop changes, including a second
attempt to detach an already cleared table as a separate negative check.
These are sampled values, not evidence that the physical controller
will return the expected register values. Only the unlinked IR pattern
object contains these changes. No test light or camera was activated.

Three complete frames are skipped. The next descriptor must be complete,
observed 90 to less than 600 ms after the stream request and owned by the
CPU after shutdown. [Validation](../camera/include/InfraredBars.h)
checks a narrow eight-bar hypothesis; a different actual test pattern
could fail. No pixel export, preview, virtual device or face recognition.
The host simulator rejected 1,020 single-register reset mismatches
before the next write, 255 changed pre-pattern values before enabling
bars, 4,340 failed operations (including lost acknowledgements) and
1,440 read-bit changes. Four synthetic bar
arrangements passed; black, white, ramp, corrupted frames and all 399,360
shorter lengths failed. ASan and UBSan passed. The previous `ir-guard`
driver and helper still rebuilt byte-identically.

### One passive IR still

**2026-12-15: build 11 installed, hardware still pending.** Apple
notarized the app and extension. The distribution bundle and restored ZIP
passed the team, signature, stapled ticket, Gatekeeper and system policy
checks. The installer verified a private copy of build 10 before swapping
the apps. macOS enabled extension 11 without restarting; the previous
extension is inactive. On the existing pattern-only lab boot, discovery
advertised front 640 x 480 and rear 800 x 600 BGRA at 24 fps, Enhanced
on both, front normal and rear mirrored. No preview, light or meeting
was started. The IR source was correctly absent on this driver.

The [preview build](../camera/kext/InfraredTrial.hpp) is **not** an
illuminator, continuous IR video or face authentication. It reuses the
OV7251 standby, indicator, receiver and shutdown checks above. For a
passive exposure the driver never writes the pattern register. It requires
its reset value before and after starting the sensor and rejects a bar
result. It takes the fourth complete frame after three warmups. Only
after a confirmed stop, valid mappings and descriptor checks may it
copy a fresh, nonempty 640 x 480 RAW10 payload with row padding and
unused bits cleared. The [preview ABI](../camera/include/OrchardInfraredVideo.h)
uses a separate magic, connection and method. There is no file output.

The [kernel ticket](../camera/include/InfraredPreview.hpp) allows at most
one exposure within 30 seconds of local authorization and 60 seconds
of the pattern result, whichever expires first. Power changes and RGB
capture invalidate it. The [provider](../camera/cmio/FrontProvider.m)
uses [per-client authorization](https://developer.apple.com/documentation/coremediaio/cmioextensionstreamsource/authorizedtostartstream%28for%3A%29)
and checks the signed viewer identity and team again before opening.
The receiver is shared with RGB. The extension closes the input and
wipes the RAW10 buffer before passing the grayscale image to the viewer.
The 1 Hz advertised format is a transport for a single still, not a
streaming claim. The viewer stops the session after one sample. Clear,
camera switch, minimize and close all discard the displayed still.

**Reproduce offline:** set the same pinned sources and signed extension
as for `ir-trial`, then `bash scripts/build_camera.sh ir-preview`.
Two builds matched UUID `7D4EDBDD-3434-3886-9313-F5796E8C1FEC`, SHA-256
`94b4020e284574a2674e246e342386ce39b35acc890674615b1c315aafd729c2`
and the same 379 imports as the lab binary. The simulated passive profile
made 124 fixed writes; 4,326 operation faults and 1,440 read-bit changes
were rejected. The local helper rejected 25 bad property reads. The
three-camera provider tests used synthetic frames only. A passing
grayscale test does not establish brightness, focus, orientation or a
working physical preview.

**Original Surface only:** the [separate stager](../tools/stage_preview.py)
checks the existing protected lab files, camera build, helper hashes
and named recovery entries. Only its camera executable and configuration
change relative to the 385-file binding-12 lab. `prepare` checks the
private copy, `publish` only adds a missing entry, and `check` re-reads
the entry. No EFI default or automatic startup change. Do not use this
on the existing lab, the native Wi-Fi startup trial or a normal boot.

1. Only with the verified Kingston, someone at the physical panel, work
   saved, AC, attached base and independent network, select
   `configfile /preview.cfg`. With both lamps off and the cameras closed,
   run `./orchard check-preview-boot` and `./orchard cameras`. Stop on
   any mismatch. The Marvell controller must still be detached.
2. Follow the attended white pulse, guarded standby and vertical pattern
   sequence above **on this boot**. Use the local administrator terminal
   and its normal `sudo -v` prompt. Stop on any unexpected light or
   failed check. Do not retry or proceed to a different experiment.
3. If both lights are now off and the user wants a local still, run
   `python3 tools/trial_devices.py ir-still`. The confirmation is for
   this exposure only. In the signed Orchard Camera select **Surface
   Infrared Camera > Still** within the deadline. Observe the white
   indicator and verify it goes off. No IR light should be requested.
   Check the status with `python3 tools/trial_devices.py` after Clear.
   Do not start a radio test on an incomplete camera result.

#### Passive still contrast

**Viewer source, not in the installed build 11.** The first display is
the unmodified linear still. When that still has usable contrast, the
viewer offers Original and Enhanced for the same image. No additional
sensor request, light, frame or saved preference. This changes neither
the driver nor the front/rear processing used by meeting apps.

The [display converter](../camera/viewer/FirstVideoFrame.swift) checks
for a monochrome input, excludes 0.5% at each end of the histogram, caps
gain at 4x and skips nearly flat or already full-range images. It ignores
row padding. The synthetic viewer test covers padded rows, isolated
outliers, flat/colour inputs and reusing the original capture buffer
after creating both displays. This is display contrast, not black-level
calibration or evidence that the physical sensor sees a usable scene.

The viewer copies only the visible BGRA bytes from each row, never the
padding. Front and rear retain the newest complete frame while the UI
is busy. The infrared mailbox closes on the first valid delivery. Stop
or a camera switch discards pending frames immediately. Hiding,
minimizing or closing the window also stops capture. The session queue
removes the delegate, outputs and inputs after stopping, including
after delivery of an infrared still. Clear drops both display copies.
Opening the camera rechecks cancellation after access approval, during
configuration and before starting, including the infrared deadline.
The extension and driver remain responsible for hardware authorization.

To check the source with Xcode, XcodeGen and the matching SDK:

```sh
bash scripts/build_camera.sh test
python3 tools/check_camera_app.py
```

The [sample tests](../tests/camera_viewer_frame.swift) exercise real
Core Media buffers with synthetic pixels, including wrong sizes, late
delivery, a blocked UI and pool reuse. The [app check](../tools/check_camera_app.py)
generates an isolated Xcode project, builds both release targets with
signing disabled and checks the exact unsigned file list, metadata,
icon, embedded extension and x86-64 executable headers. The working
directory is temporary. Neither command requests camera access,
installs software or uses a developer account. Passing them is not
approval to distribute an update with the installed build number.

### Camera processing

**Build 10.** Enhanced now meters white balance over a wider range of
lighting on both sensors. It rejects high gradients and implausible pairs
of red/green and blue/green ratios, requires a majority near the two medians,
and holds the previous balance if too few patches agree. A single coloured
surface can still bias it. Rear Enhanced also looks for consistent darkening
towards the edges in all four quadrants of the 800 x 600 image. The
correction scales all three channels together in linear light, up to 1.5x
at the corners. It backs off in deep shadows. No extra frames are queued.
Original, Mirror, capture resolution, focus and field of view do not change.

To reproduce the offline checks with Xcode selected:

```sh
bash scripts/build_camera.sh test
python3 tools/check_camera_lighting.py /Volumes/Windows
```

The second command reads the [six pinned local profiles](#optical-estimates).
It synthesizes noisy RAW10 patches for six reference lights per colour
camera, then measures the R-G and B-G errors on neutral areas of the
8-bit image. The mixed chart gives a quarter of its patches a competing
colour. The result is RMS error in output levels across the four Bayer
phases, not a perceptual colour score or a test of physical skin tones.

| Neutral error | Build 9 | Build 10 |
|---|---:|---:|
| Front | 24.25 | 1.56 |
| Front, mixed chart | 30.65 | 1.59 |
| Rear | 21.56 | 0.95 |
| Rear, mixed chart | 25.71 | 0.96 |

The five rear [shading grids](https://github.com/intel/ipu6-camera-bins/blob/main/include/ipu6/ia_imaging/ia_cmc_types.h#L420-L444)
have four planes with a centre of 4096. The fixture assumes Q12 gains,
averages the planes without assuming a channel order, then simulates a
flat field with inverse shading. Centre-to-corner differences fell from
54.9-61.0 to 37.2-44.0 levels, down 28-32% on matched charts. The local
rear profile requests 0x16 for ISP control 0, without the [lens bit](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L410-L416).
That is not a sensor readback. Neither the grids nor the Windows driver
are inputs to the running app. Check the real result under even lighting
and compare with Original; a dark background can also resemble falloff.

The Intel four-pixel render path matched the scalar output and state
byte for byte over 3,232 synthetic conversions at -O3 and -Os. The
sanitized build also passed. In five alternating host runs the median
rear conversion time was 16.1 ms versus 19.0 ms with the same filters
in scalar code. This is processing time, not measured camera frame rate.
The notarized [build 10 archive](DISTRIBUTION.md) passed distribution
checks before and after extraction and a direct upgrade dry run from
build 8. Preflight declined to replace the open viewer. On December 13,
after both streams were stopped and the viewer quit normally, the installer
verified a private rollback copy and installed build 10. **Enable Surface
Cameras** activated extension 10 without a restart. macOS advertised front
640 x 480 and rear 800 x 600 BGRA at 24 fps, both Enhanced, normal front
and mirrored rear. This check used no preview or call and did not measure
live FPS. The boot drivers are unchanged.

**Build 9.** Rear Enhanced now suppresses colour noise before it is spread
to other pixels by interpolation. It compares the eight nearest samples
of the same colour in a 5 x 5 area, reducing the weight across changes
in either green or the colour difference. The previous luminance pass
still runs after tone mapping. The filter uses five rows of lookahead,
not five frames. It cannot restore clipped highlights or change lens
focus. Rear Original, both front modes, orientation, framing, exposure
and the camera driver are unchanged.

The [RAW10 comparison](../tests/camera_chroma.c) uses four Bayer layouts,
the same exposure and white balance, and the previous Enhanced pipeline
as its baseline. With simulated independent noise, RMS colour-difference
error relative to the noise-free baseline fell 46-48% in shadows, 43-46%
on a tinted field and 38-39% in the colour-step region. Hard colour steps
without noise were unchanged; one- and two-pixel stroke contrast remained
within 0.5%. In one 32-frame chart run, rear conversion used about
14.6 ms CPU per frame at -O3. These are fixture results, not a measurement
of the sensor, real video cadence or a live call. The deterministic front
test frames matched build 8 byte for byte. Apple notarization, the
stapled-ticket and distribution checks on the exported and restored
applications, and an upgrade dry run from active build 8 passed. The
[installation guide](DISTRIBUTION.md) includes the exact ZIP digest.
The open build 8 viewer was left alone. A build 9 conference call and
physical image comparison are not verified.

**Build 8.** Both devices now have a Mirror checkbox. The
front defaults to off, rear on. The setting affects the outgoing video;
the two cameras remember separate overrides in the viewer. After
[installing from the verified ZIP](DISTRIBUTION.md), the active provider
reported Enhanced with normal front and mirrored rear while the viewer
was closed. No reboot. The fixture compared all 307,200 front pixels
with their reflected positions in both quality modes. No change to the
sensor, front demosaic or rear processing.

**Build 7.** A fresh extension starts both Surface cameras in
Enhanced, even if the first client is a conference app. The rear also
starts with Mirror on. To change it, select Surface Rear Camera in
Orchard Camera and uncheck **Mirror**. This changes the outgoing image
as well as the viewer. Disable mirroring for text; some meeting apps
mirror only their own preview. The viewer remembers changes separately
per camera and restores them when that camera is selected. A freshly
started provider uses its built-in defaults until sent an override.

The installer restored and verified the previous signed bundle from
backup. Version 7 activated without restarting macOS. With the viewer
closed, a separate AVFoundation / CMIO reader verified two distinct
device mappings, both Enhanced and rear Mirrored. Opening the viewer
preserved these settings. This is not evidence of a live meeting,
optical focus or frame cadence. No changes to EFI, the kernel driver,
networking or automatic login are required for this app update. Rear
capture still requires a dual-video boot.

Rear Enhanced adds a seven-row local contrast pass on luminance only.
It suppresses fluctuations on flat areas, lifts mid-contrast detail and
leaves strong edges alone. Each change is limited to six display levels
and cannot push a channel out of range. Mirroring is applied after
demosaicing: combining it with the 180-degree mount correction avoids a
second full-frame copy. Neither affects front conversion. The original
20 ms rear exposure, gain and lens position are unchanged.

The [test fixture](../tests/camera_enhanced.c) showed 1.41x contrast on
faint stripes, 0.70x RMS noise on uniform patches, and no change at a
hard step. Some detail is intentionally boosted: the separate rear
monochrome chart's RMSE was 3.78 instead of 3.29 with build 6. On this
CPU, conversion at -O3 took about 6 ms front and 14 ms rear in that
test. These are synthetic, not real scene or end-to-end measurements.
The release and size-optimized builds produced identical output on
deterministic test frames. The orientation fixture verified the rear
corner markers at both mirror settings. Stream and ISP fixtures also
passed ASan and UBSan.

#### Build 6 comparison

Notarized build 6 added **Original / Enhanced** in Orchard Camera. Pick the
Surface camera in the viewer. You can change the mode without pressing
Preview. Select that same device in the meeting app. Settings apply to the
device, not a window or a virtual copy. A conferencing service may still
crop, apply effects or compress the stream. No call in Zoom or Tencent
Meeting was used to qualify this build.

The [extension](../camera/cmio/FrontProvider.m) exposes one read/write
string via Apple's [custom Core Media IO property bridge](https://developer.apple.com/videos/play/wwdc2022/10022/?time=1665).
The [viewer](../camera/viewer/CameraQuality.swift) accepts only the two known
Surface IDs, queries the global `oisp` selector, reads the value back and
remembers successful choices separately. Build 6 starts with Original in
a fresh provider until the viewer sends a preference. Selecting Original
leaves the previous bilinear image path intact.

[Enhanced](../camera/core/oc_enhance.c) meters near-neutral, unclipped
samples. It balances the Bayer mosaic in linear light, interpolates green
along both axes with gradient-weighted second-order correction, interpolates
R-G and B-G differences, and rolls off highlights before sRGB encoding.
This is a bounded CPU filter, not neural reconstruction or lens autofocus.
Through build 9 only three gain values survive between frames; build 10
also tracks the strength of the rear correction. A mode change, discontinuity
or stop resets them. The original output size, rear rotation, timestamps,
camera permissions and kernel protocol do not change.

The instrumented dual camera trial had an idle viewer and no clients. The
installer verified both signed releases, restored and checked a private ZIP,
then exchanged the app bundles. **Enable Surface Cameras** activated build 6
without restarting macOS. Reopen the viewer after replacement; Refresh alone
can retain the previous property inventory. Build 5 may be listed as
terminated pending removal. The active build is the one marked activated
and enabled. Both distinct devices reported Enhanced through
`python3 tools/surface_orchard.py --check-cameras`. The owner saw an
improvement on the front and a smaller difference at the rear.

The [synthetic detail test](../tests/camera_enhanced.c) measures error in
8-bit RGB levels against a known monochrome target. On this Intel system
at -O2, over 32 runs:

| Size | Original / Enhanced RMSE | CPU ms per conversion |
|---|---:|---:|
| 640 x 480 | 15.20 / 3.67 | 2.42 / 6.11 |
| 800 x 600 | 13.70 / 3.29 | 3.95 / 10.18 |

These numbers measure one chart, not optical resolution, skin colour,
sensor cadence, meeting quality or end-to-end latency. The C and CMIO tests
also passed ASan and UBSan. Run `bash scripts/build_camera.sh test`, then
`build/camera/test-enhanced --time` (adjust for `ORCHARD_CAMERA_OUT`).

For rear framing, use `python3 tools/ov8865_profile.py /path/to/ov8865.c --check`
with the pinned Linux v6.12 file. The [SVGA profile](https://github.com/torvalds/linux/blob/v6.12/drivers/media/i2c/ov8865.c#L1120-L1151)
uses automatic boundaries, a 3/1 horizontal step pair with 2x subsampling
and a 5/3 vertical pair. Each output pair spans eight site pitches per
axis. The nominal span is 3200 x 2400 versus 3264 x 2448 active, about
98.04% on each axis. This is not a measured optical field of view. The
viewer fits the complete frame; it does not establish the exact sensor
crop origin or whether another mode could include more at the edges.

### Lower CPU cost in build 6

The [user-space ISP](../camera/core/oc_isp.c) now unpacks the first 24
sites in each 25-site IPU3 block in groups of four. The last site never
consumes the six padding bits. On Intel/Clang, the interior of each Bayer
row uses four-wide floating-point operations. The same reflected scalar
edges, white balance, black level, matrix, gamma and output geometry remain.
This does not change the kext, sensor controls, orientation or camera ABI.
The signed extension 5 had the original conversion.

Run `bash scripts/build_camera.sh test` and then
`build/camera/test-isp-rows --time` (adjust for `ORCHARD_CAMERA_OUT`).
The [fixture](../tests/camera_isp_rows.c) checks a separate bit reader
at every width 1 through 2,592, then compares scalar and batched processing
on four Bayer layouts, tiny crops, offset buffers, padded rows and both
video sizes. Both timed paths in the fixture use the new unpacker. Results
matched byte for byte at -O2, -Os and under ASan/UBSan. The monochrome
receiver, CMIO and viewer simulations also passed.

A separate -O2 comparison linked the earlier unpacker **and** earlier
interpolation under renamed symbols. In three runs of 32 alternating pairs
on this SB2, median process CPU time per synthetic front frame went from
10.22 to 2.77 ms and rear from 15.87 to 4.22 ms. All output bytes matched.
This measurement excludes camera access, rotation, scheduling and display.
It establishes neither live FPS nor an effect on the already installed app.
Use a separately signed and tested extension update, not a binary change
inside the installed bundle.

## Bridge GPIO check

**2026-12-19, 24G720.** On [Bridge](FUSION.md#bridge-hardware-results)
the station was linked, `OrchardCameraMapState` was `rgb-ready`, and
the front status changed to `GPIO not idle`. That error occurs before
the live path enables the indicator, clock, reset or frame DMA. It can
mean failure to map a GPIO bank **or** a failed pad check. The provider
was present with the expected INT344B name and three 64 KiB ACPI
resources. That does not establish mapped addresses or pad levels.
Rear was idle. The Wi-Fi link stayed active. Do not treat a color
grant or matching extension as evidence of video.

With the same signed extension, pinned sensor inputs and 15.2 SDK as
the mapped audit build, use `bash scripts/build_camera.sh mapped-gpio`.
This separate build checks each ACPI descriptor and its first uncached
kernel page using [CPU physical segments](../camera/mapper/GpioPage.hpp).
It never substitutes a hardcoded address for a failed lookup. The
existing pin ownership, direction, lock, idle, indicator and frame
mapper checks still apply. Front and rear failures distinguish resource,
mapping, reset, clock and indicator checks.

The host test passed three banks and 54 rejections; the built kext
resolved 385 Apple and three serial imports. No new imports. It has
not been installed or tested with a live sensor. The installed Bridge
and daily drivers are unchanged.

## Camera maps on a future compute boot

**2026-12-16, offline only.** On this Surface the running compute boot
had a dedicated mapper for the GTX but none for CIO2. The working
dual-video profile uses a different DMA policy. Do not transplant the
camera kext to a compute profile. No camera, PCI state or boot profile
was changed to perform the following check:

```sh
bash scripts/check_camera_mapper.sh
```

The script checks the recorded CIO2 source hash, takes a private copy
of the actual layout builder, excludes capture and register access, and
compiles [the adapter](../camera/mapper/CameraMapper.cpp) for the Intel
15.2 kernel SDK. It checks both objects' exports and direct imports.
It builds no kext and provides no client for running on hardware.

[The host test](../tests/camera_mapper.cpp) links the same sources to
simulated IOKit with ASan and UBSan. The three front fields, rear and IR
pattern layouts use 123 mappings and 18,233 pages in total, one ring at
a time. The full 2560 x 1920 layout peaks at 51 mappings and 12,499
pages. Checks cover the segmented frames, inactive slots, list padding,
dummy pages, descriptor offsets, non-overlap, and 54,699 address checks
over three passes. The test rejected 32 initial binding faults and 46
lifecycle or table errors, and exercised partial cleanup at all 123
allocation positions.

A future caller would need an idle, exclusively owned CIO2 in D0,
bus mastering off, a live device-specific mapper, a serialized worker
and a generation that changes on power transitions and detach. The
test does not establish that CIO2 can get that mapper or that DMA,
image capture, sleep or concurrent GPU operation would work. In
particular, this does not promote IR from the pattern test to preview.

**Later combined candidate:** The opt-in [fusion profile](FUSION.md)
links these checks into a separate `mapped-video` build. The [manual
gate](../camera/mapper/CameraGate.inc) requires released GTX inventory.
[Capture](../camera/mapper/MappedCapture.inc) binds a fresh retained mapper
per open, rechecks the live table and pages before bus mastering, and
does not use a physical-address fallback. The host suite repeats all
five layouts on the capture ABI and rejects 24 additional faults.
This does not change the regular dual-video driver or authorize a photo.

### Video call recovery

**2026-12-31, build 15, plain 24G720.** The signed viewer and extension
passed app distribution and ticket checks before and after restoring
the ZIP. The updater backed up and restored build 14 for verification,
exchanged the app and verified the new files. The matching extension
activated without a restart. `./orchard cameras` then reported front
640 x 480 and rear 800 x 600 at 24 Hz, Enhanced on both and only the
rear mirrored. The plain camera driver does not publish an IR stream.
No camera was opened for this check. A call with the new version remains
untested.

The extension now marks one discontinuity after a coalesced timer event
in a running live stream, even if successive kernel reads have consecutive
numbers. It performs one read, never a backlog of exposures. The viewer
keeps a selected device when the list changes, prefers the Surface front
camera for a new selection and drops delayed error notifications belonging
to earlier previews. Dedicated infrared mode still has no color fallback.
The host tests cover both color inputs, zero and many timer expirations,
switching inputs and stale session notifications. No new sensor settings,
extension permissions or changes to the 300 ms kernel watchdog.

**2026-12-21, 24G720, normal boot.** A WeChat call froze on build 11.
The CMIO stream logged activity through client disconnect. The driver
later reported a stopped stream. Neither observation establishes that fresh
frames reached the remote party. There was no matching camera extension
crash. An earlier encoder crash belonged to another app.

The notarized viewer and extension were upgraded first to build 12 and
then to build 13 on the original Surface. Both activated without restart.
The private build 12 rollback archive restored and verified before the swap. No
kernel extension or EFI change. The viewer and extension must match.
With the viewer closed, `./orchard cameras` reported 640 x 480 front and
800 x 600 rear at 24 fps, Enhanced on both and only the rear mirrored.
This enumerates formats, not sensor throughput. A live call is still needed.

* [Live reads](../camera/cmio/FrontPump.m) can encounter the kernel's
  nonblocking lock before the exposure starts. Skip at most two busy
  timer slots within 150 ms, flag the next frame as discontinuous, and
  stop on persistent contention. Never reopen the camera, repeat a frame,
  retry a failed exposure or lengthen the 300 ms driver watchdog.
* The [color pool](../camera/cmio/FrontSamples.m) grows on demand to six
  surfaces instead of three. This is a memory bound, not six queued frames.
  Return the latest sample after pressure clears. A sustained failure or
  terminal read error produces a diagnostic without images or client names.
* `bash scripts/build_camera.sh test` covers both directions, holding all
  six surfaces for 25 more ticks, releasing them, brief and persistent lock
  contention, invalid reads and one-shot IR. These are host fixtures.

**Build 13.** The Intel path reconstructs green and filters rear chroma
for four same-color Bayer sites at a time. It only loads the populated
sites, uses the same reflected borders and arithmetic order, and leaves
incomplete groups to the scalar loop. There is no change to camera
exposure, optics, sensor format, white-balance policy or privacy controls.
Output and balance state matched byte for byte over 3,232 generated
cases including the scalar path, prior build, -O2, -O3, -Os and a
separate address/undefined-behavior sanitizer run.

Run `bash scripts/build_camera.sh call-timing` for a camera-free
[host timing test](../tests/camera_call_timing.m). It uses the release
optimization level, synthetic RAW10 fields and actual Core Video surfaces.
The client retains the four previous samples while requesting a fresh one.
On this Surface, three runs per build in balanced order, 120 scheduled
slots per side per run, gave these median per-run results:

| Enhanced, milliseconds | 12 median | 13 median | 12 p95 | 13 p95 |
|---|---:|---:|---:|---:|
| Front | 6.07 | 4.08 | 7.24 | 5.03 |
| Rear | 16.42 | 13.31 | 19.06 | 16.69 |

Neither version missed a 41.67 ms slot in those runs. This measures
conversion and sample creation only, excluding the receiver, hardware
read, client encoder, display and network. A live WeChat call on build
13 is unverified. Do not use these samples as a physical frame rate.

For a video-call retest, keep the viewer closed. Distinguish your local
preview, the other person's received picture and their video on your
screen. If only their video freezes, that alone says nothing about
outgoing capture. Do not restart the extension during a call.

#### Rear detail processing

**Included in build 15.** The [rear detail
pass](../camera/core/oc_enhance.c) now evaluates four overlapping
7 x 7 luminance windows at a time on SSE2. Partial windows and the
last one to three ungrouped columns use the scalar path. All three
color channels get the same change limited by the darkest and
brightest channels. No change to the camera mode, field of view,
front processing, mirror setting or exposure.

`bash scripts/build_camera.sh test` compares 3,845,378 pixels across
all 794 supported widths against a [direct calculation](../tests/camera_enhanced.c).
It includes 58,819 shifts limited by channel headroom, varied alpha,
misalignment and row padding. The 3,232 synthetic conversions also
matched the prior source, the size-optimized build and the scalar build.
The direct test passed AddressSanitizer and UndefinedBehaviorSanitizer.

On this Surface (24G720, Xcode 16.2), repeating the Core Video test
above in ABBA/BAAB order gave these medians of four runs per version.
A is the same checkout before the detail change; B includes it. Host
load differed from the earlier builds, so compare within this table.

| Enhanced, milliseconds | A median | B median | A p95 | B p95 |
|---|---:|---:|---:|---:|
| Front 640 x 480 | 5.29 | 5.38 | 5.62 | 5.71 |
| Rear 800 x 600 | 18.26 | 15.04 | 19.22 | 15.83 |

Each side generated 480/480 samples per version without late or skipped
slots. This measures host processing, not sustained hardware delivery,
the cause of a call freeze or an improvement in picture quality.

Run `./orchard camera-call` soon after a freeze. This checks the current
driver state and three minutes of local video and graphics events on this boot.
`--minutes N` accepts 1 to 60. It neither connects to a camera nor reads
any chat history. No images, client names or raw messages are printed.
Records are separated by executable ID for builds 11 through 15, even
if macOS identifies a build by its export location. Replaying the
earlier call window counted 113 activity records from build 11 alone,
without matching graphics errors. Replaying the first 12 seconds of the
[later display incident](references/STALLS.md#intel-display-watchdog)
found 12 graphics recovery messages and no stream activity. Multiple
messages can describe one restart attempt. Neither window proves a cause.

A timeout can persist in the registry after a stream closes.
A recorded error does not, by itself,
identify which app was using the camera. Code 77 means a problem or
missing evidence. Zero means build 12 through 15 activity with no recognized local
fault in the window, not a successful video call.

### Unused IR approval

**2026-12-16, original isolated build.** The original mapped driver checks
the deadline on capture, not with a background timer. An unused approval
can therefore remain `armed` even though it no longer permits a capture.
The original seal requires either no IR test or a verified pattern with
no approval or a completed exposure. This can prevent radio testing.

With the same pinned sensor inputs and signed extension as `mapped-video`,
run `bash scripts/build_camera.sh mapped-expiry` to build the separate
candidate. It additionally requires `orchard,cio2-expired-seal` in the
personality and at start. The dedicated `mapped-expiry` binary is not
the USB or daily driver. Later station video builds include its closure
logic, with additional identity and mapping checks.

**2026-12-17, audit handoff.** In the [manual sequence](FUSION.md),
`seal-expired` is limited to the pinned `mapped-audit` generation with
both the expiry and station-video markers. It uses the same
`CLOCK_UPTIME_RAW` as the [one-still helper](../camera/tools/ir_pattern.c),
not wall time or the Python process epoch. It requests only the existing
`SealCIO2Trial` operation. A live grant, changed deadline, failed exposure,
busy camera, unconfirmed GTX release or early radio prevents the handoff.
No change to the ordinary login path, IR illuminator or capture lifetime.

On an explicit close, the [gate](../camera/mapper/CameraGate.inc) checks
the private ticket and published deadline under the capture lock. Both
must agree, the ticket must have expired unused, and indicator, standby
and pattern must have succeeded. After cancellation the deadline must be
gone and the status must say `expired` before publishing `sealed`. No
additional sensor request, timer, permission renewal or automatic radio
start is introduced. A busy owner or unconfirmed stop blocks closure.

The [host comparison](../tests/camera_expired_seal.cpp) includes both
builds of the production gate with simulated IOKit, clock and cancellation.
It covers three deadline boundaries, four normal/error outcomes and 32
refusals, including an inconsistent `tested` state and a private armed
ticket. Two candidate bundles matched byte for byte; the executable SHA-256
was `15cd1da1bacdccfcf5d0bfd5680099135c277d47947f7de3e276f666338ecb85`.
All 386 Apple and three VoodooSerial imports matched the Fusion build.
This does not demonstrate camera operation, a successful hardware seal,
or a Wi-Fi handoff.
