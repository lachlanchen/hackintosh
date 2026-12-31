[English](README.md) · [العربية](i18n/README.ar.md) · [Español](i18n/README.es.md) · [Français](i18n/README.fr.md) · [日本語](i18n/README.ja.md) · [한국어](i18n/README.ko.md) · [Tiếng Việt](i18n/README.vi.md) · [中文 (简体)](i18n/README.zh-Hans.md) · [中文（繁體）](i18n/README.zh-Hant.md) · [Deutsch](i18n/README.de.md) · [Русский](i18n/README.ru.md)

![Surface Orchard: the Surface Book 2 hinge and an orchard drawn as circuit traces](assets/surface-orchard.jpg)

# Surface Orchard

## Surface Book 2 drivers now available

**December 21, 2026.** The [driver source, patches and build scripts](https://github.com/lachlanchen/hackintosh/tree/surface-book2-drivers/surface-orchard)
are now available for macOS Sequoia. We verified the following on one 15-inch Surface Book 2 running
macOS 15.7.7 (`24G720`):

- **[Marvell 88W8897 Wi-Fi](docs/NATIVE-WIFI.md#normal-station-recovery):** Apple's Wi-Fi menu listed networks. WPA2 join, automatic reconnect and internet traffic worked.
- **[Bluetooth and touch](docs/FIELD-GUIDE.md):** AirPods reconnected automatically, audio played and the touchscreen responded to finger input.
- **[Front and rear cameras](docs/CAMERA.md):** both streamed color video in Orchard Camera, one at a time, with a wider front view and Enhanced processing.

This is a **source release**, not a universal installer. The checkout does not
include a ready-to-boot EFI, proprietary firmware or the [signed camera app](docs/DISTRIBUTION.md).
The [typing guard](docs/DAILY-USE.md#plain-boot-input) is a USB trial.
On [Auto](docs/FUSION.md#auto), the Mac discovered an iPad and an iPhone
in Finder after the [Bluetooth startup fix](docs/DAILY-USE.md#bluetooth-at-boot).
On [Ready](docs/FUSION.md#ready), the iPad also discovered the Mac.
Native transfers failed **in both directions**. [Bluetooth advertising](docs/DAILY-USE.md#continuity)
was active but the Apple peer Wi-Fi interface was absent.
No AirDrop transfer, Universal Clipboard,
infrared video or GTX 1060 CUDA workload is confirmed.

**Original Surface, macOS 24G720.** Plain boot retains the original
drivers but has an intermittent [Bluetooth integrity problem](docs/references/STALLS.md#mesh-and-plain-restart).
Use the verified Clean entry for maintenance. Do not retry Peer, Run, Visit or Steady. The last [Steady
record](docs/references/STALLS.md#steady-desktop) ended after network
service publication and before a confirmed peer pair. No panic or
blocked thread was confirmed for that freeze.

**December 31: [Receipt](docs/FUSION.md#receipt).** The paired Kingston
now has `configfile /receipt.cfg` with Pulse as fallback. Receipt adds
the experimental peer transmit queue changes. The GTX driver reads
status only. Neither test starts automatically. USB readback passed;
physical stability, two-way AirDrop and GPU compute are not verified.

**December 31: [Pulse](docs/FUSION.md#pulse).** The optional Kingston
profile keeps the automatic Wi-Fi, Bluetooth, camera and input setup
and adds a new bounded AirDrop receive path. No automatic GPU or peer
test. The normal internal loader is unchanged. AirDrop transfer,
Universal Clipboard, CUDA and passive infrared preview remain unverified.

**December 31: [Retry](docs/FUSION.md#retry).** Optional Kingston entry
`configfile /retry.cfg`, with Signal as rollback. It includes the tested
[peer selection fix](docs/NATIVE-WIFI.md#repeated-master-selection) and
retains the daily device policy. No physical Retry transfer or CUDA result yet.

**December 30: [Signal](docs/FUSION.md#signal).** The optional Kingston
entry is `configfile /signal.cfg`, no second key. It keeps Carry's daily
device configuration and tests [direct Apple peer timing](docs/NATIVE-WIFI.md#following-an-elected-peer)
on an already joined station. The GTX status reader is unchanged.
This is not a CUDA driver, a verified transfer or a required restart.

Two newer source changes are not installed by Signal: the
[AirDrop radio candidate](docs/NATIVE-WIFI.md#repeated-master-selection)
preserves an identical pending peer selection, and the
[GTX context check](gpu/gp106/InstanceWindow.inc) rejects changed GPU page
tables before handing off a saved context. Neither is a hardware success claim.

**December 30: [Carry](docs/FUSION.md#carry).** For the preceding optional
Marvell trial, use `configfile /carry.cfg` at Kingston GRUB, with no
second key. For daily use, stay on normal macOS. Carry keeps Wave as
rollback and changes only the radio executable in its boot payload.
The [two-frame fix](docs/NATIVE-WIFI.md#overlapping-peer-output)
passed host tests. A real AirDrop file or Universal Clipboard paste
has not been confirmed. CUDA is not enabled by this entry.

**December 30: [Wave](docs/FUSION.md#wave).** This optional USB
station handles [radio metadata on peer frames](docs/NATIVE-WIFI.md#translated-data-with-radio-metadata)
and slows cancelled retries. Automatic Wi-Fi and Bluetooth startup
do not require a GTX or peer test. [Hotspot 17](docs/DAILY-USE.md#iphone-hotspot)
rechecks an absent iPhone name once. The [GP106 upload worker](docs/NVIDIA-RESEARCH.md#gp106-upload-barriers)
matched 196 reference traces offline. It is not active on either boot.
No confirmed Wave boot, hotspot join, AirDrop file or CUDA operation.
The newer [GTX scheduler mapping handoff](docs/NVIDIA-RESEARCH.md#scheduler-mapping-handoff)
is an offline object. It does not run during normal or USB startup.

**December 30: [Near](docs/FUSION.md#near).** This optional USB build
keeps the shared native Wi-Fi, USB Bluetooth, RGB camera and input
configuration. It adds [bounded first peer admission](docs/NATIVE-WIFI.md#first-peer-entry)
and fixes the size check on wrapped IPv6 frames. [Hotspot 15](docs/DAILY-USE.md#iphone-hotspot)
recognizes this station. The original Kingston and matching desktop
helpers passed readback. This is not yet a physical Near boot result.
The [GTX PCI decode tests](docs/NVIDIA-RESEARCH.md#nested-pci-decode)
are a separate offline build, not a CUDA driver installed by this entry.

**December 29: [Send](docs/FUSION.md#send).** The Marvell driver
now matches [peer transmit completions](docs/NATIVE-WIFI.md#matched-tx-completion)
to the submitted frame. In three host tests, each went from 0/64 to
64/64 second packets submitted. This is not a verified AirDrop transfer.
The new station shares automatic Wi-Fi and Bluetooth startup with
the previous USB build. [Hotspot 13](docs/DAILY-USE.md#iphone-hotspot)
recognizes it. No live Send boot yet.

**December 29: [Burst USB build](docs/FUSION.md#burst).** The
[peer driver](docs/NATIVE-WIFI.md#bounded-second-frame-handoff) now
retains a second frame while the first leaves the port. On the host
the second frame passed in 128/128 pairs, previously 0/128. This is
**not** a completed AirDrop transfer. The original Kingston and the
matching desktop helpers passed readback. No physical Burst boot yet.
The [startup tools](docs/DAILY-USE.md) now share a single list of
supported radio builds. The [Hotspot app](docs/DAILY-USE.md#iphone-hotspot)
includes the new driver. On plain boot, six real HTTPS checks used
the same Marvell Wi-Fi connection over two minutes. This was not an
iPhone tether or proof of pre-login association.

**December 29: [Reply](docs/FUSION.md#reply).** A [receive lock and a
transmit handoff](docs/NATIVE-WIFI.md#reply-peer-traffic-in-both-directions)
dropped replies even when the peer had already been discovered. Two
full driver host tests now pass 64/64 cases each, previously 0/64.
This USB build retains Flow's camera, Bluetooth, touch, typing guard
and GTX status components. **Not yet tested on hardware.** AirDrop
file delivery, Universal Clipboard and CUDA remain unconfirmed.

**December 29: [Flow prepared](docs/FUSION.md#flow).** New USB-only
code moves the peer address change outside the port lock, accepts
full-size incoming IPv6 packets and checks two more GTX power fields
without starting firmware. This is a tested build, **not** a working
AirDrop or CUDA release. Two subsequent plain boots passed Marvell
HTTPS via the login fallback. Bluetooth connected at the transport
layer but the [Apple service integrity check](docs/references/STALLS.md#bluetooth-plugin-isolation)
still blocks a hardware trial. The optional [Hotspot app](docs/DAILY-USE.md#iphone-hotspot)
can now check a named network before requesting its password.

**December 29: [Join, three physical starts](docs/FUSION.md#join).**
The owner confirmed Wi-Fi and Bluetooth. On restart the Marvell station
passed interface-bound HTTPS on channel 44, Apple Bluetooth was powered,
and both color cameras were registered on demand. Two desktops
[froze](docs/references/STALLS.md#join-desktop). Do not repeat the
Join peer request; the launcher now blocks it. An independent
[GTX power-controller measurement](docs/NVIDIA-RESEARCH.md#wake-and-join)
returned 64 KiB each for instruction and data storage. The station
still passed HTTPS afterwards. This is **not** a CUDA run. Join and
Wake remain USB trials on the original private media, not replacements
for the internal loader. On a desktop with a released limits
sample, [compare the private board window](docs/NVIDIA-RESEARCH.md#compare-with-a-released-sample)
without powering the GTX again.

**[Wake, physical boot](docs/FUSION.md#wake).** The owner confirmed
Wi-Fi and Bluetooth working after startup. Bound HTTPS passed. Apple
peer setup stopped before AWDL; the [GTX status](docs/NVIDIA-RESEARCH.md#wake-and-join)
changed after 1,161 microseconds, not a CUDA result.
[Camera 15](docs/CAMERA.md#video-call-recovery) is installed
and active on this machine. No new IR image or call was confirmed.
Plain boot retains the internal EFI and [separate startup safeguards](docs/DAILY-USE.md#join-files).
The [new baseline check](docs/FUSION.md#join) rejects changes to the
390 shared boot files even when a new trial has its own manifest. It
does not change the older manual or recovery entries.

**December 29: [Host Bluetooth powered on](docs/FUSION.md#host).**
On the real Surface, both USB views matched. After recovery from the
first BlueTool timeout, macOS selected the USB controller and reported
power on. The Apple service still verified. Native Marvell Wi-Fi passed
HTTPS on channel 36 and both enhanced camera formats were registered.
The [one-shot startup helper](docs/DAILY-USE.md#host-bluetooth)
is installed for Host and Wake, not yet proven at cold start.
The normal EFI has not been changed. Local Handoff checks passed,
but no clipboard or AirDrop transfer follows from these results.

**December 29: [Port results](docs/FUSION.md#port).**
Native Wi-Fi was on before login. After a later [traffic interruption](docs/NATIVE-WIFI.md#association-without-traffic),
a rejoin restored six of six Marvell-bound HTTPS samples. Both
enhanced camera formats were available on demand. The internal Bluetooth
controller appeared, but macOS did not power it on. Host changes the
USB compatibility match only. The [deferred-login update](docs/NATIVE-WIFI.md#deferred-login)
is installed for plain boot and USB Work with verified rollback copies.
It still needs a daily boot test. Manual diagnostics and archived boot
profiles do not acquire automatic startup from this change.

**December 27: [plain-boot radio startup verified](docs/NATIVE-WIFI.md#station-readiness).**
The updated helper waited through a console change and published native
Wi-Fi at 51 seconds. Apple's switch was on. Six of six HTTPS requests
bound to the Marvell interface succeeded on one join over two minutes.
The Bluetooth USB device and connected HCI transport appeared. This is
not a pairing or audio test. Both color cameras were registered and
one touchscreen client was active. This boot did not test USB Work,
enhanced palm rejection or live video.

**December 27: [Clean boot results](docs/references/STALLS.md#clean-result).**
Without BlueToolFixup, Apple's Bluetooth service passed strict verification
and no new bus errors were found. Wi-Fi passed six HTTPS requests.
Bluetooth did **not** power on: macOS selected PCIe despite a connected
USB controller. Work and plain boot still select the suspect plugin.
Do not interpret working audio there as a successful integrity check.
[Mesh](docs/FUSION.md#mesh) selected USB and passed six Marvell HTTPS
checks. A direct HCI command reached the real Bluetooth chip, but
macOS left it powered off. The owner reported a subsequent blackout.
On the [HCI boot](docs/FUSION.md#hci), the Marvell gate stopped
before mapping. Neither the Wi-Fi port nor the Bluetooth USB device
appeared, so this boot could not test the new controller match.
Bluetooth on this machine depends on the combo card's firmware.
The color camera service, touchscreen client and typing guard remained
available. On [Start](docs/FUSION.md#start), native Wi-Fi joined
automatically and passed Marvell-bound HTTPS, but Bluetooth stayed off.
The Surface stalled during preflight. After the plain restart the card
stopped before firmware and the Kingston failed its filesystem check.
The [December 28 Kingston repair](docs/references/STALLS.md#kingston-repair)
passed filesystem and boot-file checks without formatting. The subsequent
[Combo USB boot](docs/FUSION.md#combo) reached macOS. Native Wi-Fi passed
HTTPS after login, and both Bluetooth USB interfaces appeared automatically.
Bluetooth remained **off**. A [pre-login power job](docs/DAILY-USE.md#pre-login-wi-fi)
is installed for testing. On [Twin](docs/FUSION.md#twin) both USB labels
matched and native Wi-Fi joined automatically and passed bound HTTPS.
Bluetooth did not power on. Apple reported a missing capability when
creating AWDL. **No AirDrop or Universal Clipboard transfer verified.**
[Port](docs/FUSION.md#port) is a Kingston-only Bluetooth compatibility
experiment, not a daily driver or an internal EFI update. The separate
[plain firmware startup fix](docs/NATIVE-WIFI.md#station-readiness)
has not been installed. The next [plain boot after Twin](docs/NATIVE-WIFI.md#deferred-login)
timed out waiting for login before either radio started. The December 29
installation addresses that wait, not a failed firmware transfer.

On the [Work boot](docs/NATIVE-WIFI.md#early-usb-startup), Wi-Fi
published at 103 seconds and passed a bound HTTPS request. The owner
reported Wi-Fi and Bluetooth came on automatically.

On the [second Clean boot](docs/NATIVE-WIFI.md#station-readiness),
startup timed out before any recorded firmware request. Neither radio
came up. Faster registry readers for plain and USB binding-12 startup
were installed and verified alongside their backups. The next boot
has not demonstrated a timing fix. The separate
[peer interface change](docs/NATIVE-WIFI.md#desktop-peer-startup)
and [GTX power check](docs/NVIDIA-RESEARCH.md#single-open-power-visit)
remain build results.

One Instant Hotspot attempt
timed out over Bluetooth before Wi-Fi authentication. The new
[Orchard Hotspot app](docs/DAILY-USE.md#iphone-hotspot) offers a manual
WPA2 join and an optional confirmed switch with an active backup route.
Build 9 also checks WPA2/WPA3 transition advertisements on Wake and Join.
It is installed on the test Mac; a phone association remains unverified.
It does not repair Apple Continuity. No kernel driver or USB
profile was replaced by the startup update.

**December 22:** two matching physical GTX 1060 ROM reads completed
and PCI was released. The [offline review](docs/NVIDIA-RESEARCH.md#surface-board-window)
found nested NVIDIA records. The [December 26 comparison](docs/NVIDIA-RESEARCH.md#direct-word-comparison)
verified 4,032 instruction words including padding, 324 initial data
words and 5,347 table and script words on the host, **not** execution
on the GTX. Keep the image private. Relay replaces the
board reader with a [status-only check](docs/NVIDIA-RESEARCH.md#controller-status).
The separate [one-open power reader](docs/NVIDIA-RESEARCH.md#single-open-power-visit)
now builds against 24G720 without the host training-memory test. It is
not installed, part of Relay, or a working CUDA driver.
The [GTX check](docs/NVIDIA-RESEARCH.md#controller-status),
[passive IR still](docs/CAMERA.md#independent-passive-infrared) and
[peer request](docs/NATIVE-WIFI.md#desktop-peer-startup) are separate
attended actions, not proof of computation, a real scene or delivery.
[AirDrop and paste tests](docs/DAILY-USE.md#check-receipt-on-an-ipad-or-iphone)
require actual receipt on the other device. The last iPhone paste failed.
For a video freeze, see [Camera 15 and the read-only call check](docs/CAMERA.md#video-call-recovery).
For a frozen desktop, see the [Intel display watchdog](docs/references/STALLS.md#intel-display-watchdog).
On December 21 a plain boot restarted after a two-minute WindowServer
stall. The earlier WeChat call did not show the same graphics errors.

**Tested AC boot:** [`configfile /auto.cfg`](docs/FUSION.md#auto)
on the prepared Kingston goes directly to OpenCore. No A or T key. The
Wi-Fi powered on automatically and cameras opened independently of the
GPU. Bluetooth audio and iPhone hotspot discovery worked after controller
selection. The controller fix is now staged in the shared macOS startup
script; the controller was powered on the later plain boot. Sensors stay off
until requested by an authorized app.

**Camera-only change:** [Plus](docs/FUSION.md#plus) keeps Auto's startup
and adds a [locally approved passive infrared still](docs/CAMERA.md#independent-passive-infrared).
The earlier sensor test pattern passed; a scene is not yet confirmed.
Use `./orchard infrared` for status without activating any camera.

Read the [setup and rollback guide](docs/FIELD-GUIDE.md) and
[hardware results](#current-checkpoint) before changing a boot configuration.

## Quick start

Clone the driver branch and run the read-only hardware check:

```sh
git clone --branch surface-book2-drivers --single-branch --recurse-submodules https://github.com/lachlanchen/hackintosh.git
cd hackintosh/surface-orchard
./orchard
```

See the [build instructions](#reproduce) and [hardware acceptance record](docs/ACCEPTANCE.md)
for driver development.

For a Surface with the qualified Orchard camera driver already active,
place the verified `OrchardCamera-15.zip` in Downloads, then run:

```sh
./orchard install-camera
```

Use `./orchard install-camera --check` to test readiness without installing.
To check the ZIP alone, even without a camera driver, use `./orchard verify-camera`.
The separate [camera-only kit](docs/DISTRIBUTION.md#camera-only-kit) includes
the app and `./install-camera --install` for owners without a source checkout.

Open **Orchard Camera > Enable Surface Cameras**. After macOS activation,
quit and reopen the viewer. Run `./orchard cameras` to confirm both
settings on a dual-video boot. [Install, verification and rollback](docs/DISTRIBUTION.md).
This is the signed camera app and extension, **not** an EFI installer.
It cannot add an absent sensor driver, NVIDIA support or Apple peer Wi-Fi.

Already have the per-user Orchard menu? `./orchard install-menu` builds
and stages the [menu update](docs/DISTRIBUTION.md#orchard-menu) for next login.
Read-only checks: `./orchard startup` (normal profile), [`./orchard wifi`](docs/NATIVE-WIFI.md#native-service-check),
[`./orchard graphics`](docs/references/STALLS.md#before-another-hardware-request),
[`./orchard pressure --seconds 15`](docs/references/STALLS.md#system-file-pressure),
[`./orchard bluetooth --seconds 45`](docs/references/STALLS.md#bluetooth-service-restarts),
[`./orchard battery`](docs/BATTERY.md#check-the-current-boot), [`./orchard typing`](docs/DAILY-USE.md#type-cover-typing-guard), `./orchard audio`, `./orchard gpu`
and `./orchard airdrop`. See [checking the independent video fallback](docs/DISTRIBUTION.md#boot-checks).

**Surface panel black after wake, remote desktop still working?**
Save work and run [`./orchard panel --restore`](docs/references/DISPLAY-WAKE.md)
**once** from the desktop session. The wrapper checks Intel graphics for
12 seconds before a mode change. Video may briefly flash. Without
`--restore`, `./orchard panel` only checks the recovery modes. No sudo
or restart. If it fails, do not repeat it.

**Everyday boot on the recorded Surface.** Power on normally, without
Volume Down or a GRUB command. Use internal macOS at the five-second
OpenCore picker. The USB shortcuts `normal.cfg` and `daily.cfg` are
**older recovery and development profiles**, not the internal default.
If Wi-Fi is disabled after an ordinary power-on, run `./orchard wifi`.
For `normal-count-only`, shut down and physically unplug the Kingston
before powering on. Its fallback `EFI/OC` also contains the legacy
Ethernet-style radio. A matching driver alone cannot identify the boot
disk. Switching Wi-Fi on at login cannot replace the loaded driver.
The installed binding-12 station, combo Bluetooth support and dual color
video passed readback. The owner confirmed automatic Wi-Fi, both previews,
touch and Bluetooth audio on the separate `native.cfg` boot.
**Ordinary login verified on 2026-12-18.** With the Kingston disconnected
at power-on, the normal station started, joined at 5 GHz and passed six
Wi-Fi-bound HTTPS requests over two minutes. The independent adapter
remained the default route. That test used the login-timed helper.

**2026-12-19, plain boot:** the installed [early station helper](docs/NATIVE-WIFI.md#early-normal-startup)
can start the radio before sign-in, as soon as the hardware is ready.
Both plain boot and USB Work now wait for a delayed Marvell driver
before consuming their single startup attempt. The [login menu](docs/DISTRIBUTION.md#orchard-menu)
checks for a stable Apple Wi-Fi service before asking for power.
On December 21 the [startup and first-join checks](docs/DAILY-USE.md)
passed after login. The exact pre-login association time is unknown.
Connect AC and leave Camera closed
until the radio starts. Neither the
Kingston nor the independent adapter is required for daily startup.
Use `./orchard check-normal-boot` for a local check. For the optional
six-sample traffic test, before a manual join, use
`./orchard check-normal-boot --sustain-direct` if Marvell Wi-Fi is
already the default, or `--sustain` instead if en1 is the default.
Keep the backup adapter connected for remote access. Do not switch
routes to run a test. [Recovery and limits](docs/NATIVE-WIFI.md#normal-station-recovery).
No GPU, AWDL or infrared experiment is enabled on normal boot.

**GTX PCI status:** `./orchard gpu --query-gpu=name,pci.bus_id,pcie.link.width.current --format=csv`
reports [cached Mac PCI fields](docs/NVIDIA-RESEARCH.md#cached-pci-queries)
only. It does not supply `nvidia-smi`, NVML or CUDA.

**Check what is installed without rebooting:** run `./orchard check-defaults`
as the desktop user, even from a GPU test boot. It checks the recorded OS,
normal radio dispatch, Wi-Fi menu, touch agent, camera job, viewer, active
extension and the Apple Bluetooth system file. A failed system check
returns 77 even if all the login jobs are present. This does not turn
off any devices. Optional `--efi "/Volumes/NO NAME"` also checks the two loaders
and the exact 401-file original or 407-file input profile **only if** that is the existing read-only
internal EFI mount. It does not mount anything, choose a boot device or
power on hardware. A pass without `--efi` covers the installed services,
not the boot disk. Repeat the live checks above after an ordinary restart.
The check distinguishes the menu's daily Wi-Fi power preference from
the running profile. An explicit opt-out or unrecognized setting
needs review; the check never changes it.

**Touchscreen:** `./orchard touch` checks whether OrchardTouch alone
is processing the panel, independently of Wi-Fi. A running agent by
itself is not proof. See [duplicate clients and recovery](docs/FIELD-GUIDE.md#touchscreen-ownership).
Use `./orchard typing` separately for the Type Cover palm guard.

**Before another test boot:** `./orchard check-defaults --usb /Volumes/ubuntu`
also checks the mounted Kingston's EFI loaders, GRUB configuration, Work,
Proof, Step, Bridge, Dock and One files and eleven menus that default to Work.
GRUB itself still defaults to Ubuntu. No internal Ubuntu mount is needed for
this basic check. For [Run](docs/FUSION.md#run) add `--run` with both
original recovery volumes mounted separately. A successful preflight is
not a substitute for the recovery and live checks after login.
Read `./orchard results` from any boot to see the last
[local GPU and radio result](docs/FUSION.md#local-results).
Do not reboot or repeat firmware startup just to recover that output.

**Future changes:** use the [private daily reference](docs/FIELD-GUIDE.md#daily-reference),
not a GPU or recovery entry, as the starting point for this machine.
`./orchard daily-base` verifies it without mounting a disk.
`./orchard daily-base --new next` creates a private workspace in
`private/everyday-next`: `internal/EFI/OC` for direct startup,
`usb/SB2/work` with `usb/work.cfg` for typing protection, and
`usb/SB2/native` with `usb/native.cfg` for the original USB fallback.
The driver files are read-only and the configuration plists are separate
editable copies. Never publish the workspace or copy a test driver into it. Before
using a proposed daily profile, run `./orchard daily-base --compare /path/to/EFI/OC`
on the original checkout. This compares the station, camera, Bluetooth,
touch, network fallback, memory mapping, picker and complete files
against the recorded daily profiles. It never installs or selects one.

**Plain boot and typing protection:** the [internal input candidate](docs/DAILY-USE.md#plain-boot-input)
keeps the automatic radio and both cameras. On the original checkout,
`./orchard daily-base --new-guarded plain` builds a separate private workspace
once. Review it with `./orchard daily-base --compare private/everyday-plain/internal/EFI/OC`.
This is not an install. The 2026-12-20 internal readback still selected
stock input. Check the running driver separately with `./orchard typing`.

**Automatic USB setup with the typing guard:** [work.cfg](docs/FIELD-GUIDE.md#automatic-usb)
uses the native station and dual color camera drivers, with no GPU
prerequisite. There is no second menu. On this Surface the installed
[USB helper](docs/NATIVE-WIFI.md#early-usb-startup) can start the radio
before sign-in on AC with the Kingston, active primary en1 and the Work
typing guard. Sign in within three minutes for fallback and Wi-Fi power.
For standalone daily use, start internal macOS normally.

**Which boot?** On this Surface, plain internal macOS (Kingston disconnected)
is the daily choice for automatic native Wi-Fi, Bluetooth firmware, both
color cameras and touch. Use AC. With the
Kingston, `configfile /one.cfg` and **no further key** selects the checked
`work.cfg` after five seconds. This adds typing protection and needs the
separate network adapter. Sign in within three minutes. Both paths make
the cameras available without starting a stream.

**Historical manual test only:** [One](docs/FUSION.md#one). Cold
boot with the base, AC, Kingston and separate adapter connected. In GRUB
press `c`, enter `configfile /one.cfg`, then press **T** within five
seconds. Select macOS, sign in and leave Camera closed. This entry
adds a [GTX board comparison](docs/NVIDIA-RESEARCH.md#one-board-comparison),
[Marvell peer discovery](docs/NATIVE-WIFI.md#one-peer-driver) and a
[Bluetooth USB match](docs/references/STALLS.md#dock-and-one) to the mapped camera tests.
It deliberately waits for the hardware checks before starting Wi-Fi.
It does **not** provide CUDA, AirDrop or automatic devices at power-on.
Use **A** or wait for Work. Older menus used **A** for tests.

**Stay on the same test boot:** at the Surface, `./orchard devices`
checks the [One or Dock handoff](docs/FUSION.md#foreground-device-handoff)
without starting hardware. After a clean GTX release use `./orchard devices --finish`;
to give up an untouched GTX instead use `./orchard devices --skip-gtx`.
Both close unused IR for this boot. Do not use either after a blackout
or failed request. Plain and Work boots do not need this command.

**[Physical Dock result](docs/FUSION.md#dock-hardware-results):** macOS powered the
native station. Both color cameras became available after successful Wi-Fi
scanning **without requiring a network join**. The Bluetooth USB device
appeared, but the system service kept restarting. No AirDrop transfer.

**Previous diagnostics:** [Bridge](docs/FUSION.md#bridge) checks
the GTX firmware layout and revised Marvell startup. Press `a` within
five seconds **only** for this test. It holds Wi-Fi, Bluetooth firmware and
RGB service until the ordered manual checks. Never use this branch as a
daily EFI. On the [physical Bridge boot](docs/FUSION.md#bridge-hardware-results),
native Wi-Fi passed six HTTPS checks after a manual join. Both RGB
cameras were released, but front streaming later failed its GPIO check.
Bluetooth did not power on. No Apple peer interface
or CUDA computation. The updated helper now applies the daily Wi-Fi power
preference after successful attended station startup, not at power-on,
and can grant camera access after a clean join. Use ordinary macOS or
the Work default for automatic daily devices.

The CFG itself does not disable cameras or Wi-Fi. Work uses the daily
drivers. The manual entry uses different drivers that check device
memory ownership before accepting the next request. Its Wi-Fi switch
cannot start firmware. On a successful manual One, Dock, Bridge, Step or Proof boot, see
[return to Wi-Fi and cameras](docs/FUSION.md#return-to-wi-fi-and-cameras)
for the same-session handoff. A stopped trial cannot switch drivers at login.

**Previous test:** `configfile /max.cfg` opens the
[manual audit entry](docs/FUSION.md#direct-test-shortcut) without a
second keypress. The five-second OpenCore picker remains. This is not
the automatic Wi-Fi profile. On the recorded Surface its station
failed before firmware upload; do not retry it for the handoff fix.

Orchard's **AirDrop in Finder** opens Apple's existing window. The
peer status line does not enable AirDrop. Opening Finder, a Wi-Fi icon
or an attached Bluetooth device is not evidence of a transfer.

**Earlier Kingston menu: [go.cfg](docs/FUSION.md#timed-menu).** Only after
the media check passes, use `configfile /go.cfg` at GRUB. The five-second
default is the existing automatic Wi-Fi and dual-camera boot. Press
`a` during the menu only for an attended **All devices** experiment.
Keep the base, AC and independent network connected. On that path
Wi-Fi must wait for GTX and camera checks. It is not an automatic
station, a CUDA driver or a working AirDrop link. Regular internal
macOS needs no USB and no command.

**Do not repeat the old [all.cfg](docs/FUSION.md#all-devices) test.**
GP106 identified correctly, but the first host mapping stopped before
allocation. The replacement checks the exact device mapper, then
can survey engine paths, conditionally inspect board layout, check
the camera and passive IR, and test a separate firmware radio role.
No boot launches a GPU workload, captures an image or starts a peer link.

**Do not repeat the manual [next.cfg](docs/FUSION.md#extended-timed-menu)
test.** The real GP106 passed the 12-page memory check but needed
initialization. Its separate board read did not confirm release.
The manual choice called **All devices** leaves camera and Wi-Fi
blocked in that case. It is not an all-features daily setup. The
[queue ownership tests](docs/NVIDIA-RESEARCH.md#carrying-the-original-mappings-into-the-queue)
remain separate from the boot driver. No CUDA or AirDrop transfer yet.

**Original Fusion testing paused after a [physical panel blackout](docs/references/DISPLAY-WAKE.md#fusion-identification-2026-12-16).**
Use ordinary macOS. Do not repeat the test or promote `fusion.cfg` to
everyday startup. Fusion required AC, the attached base and the independent
USB network. The [test order](docs/FUSION.md) explains why the **Wi-Fi
icon can be off** on this profile. `./orchard wifi` reports the current state.
The trial did not demonstrate CUDA or AirDrop.

**Built-in Wi-Fi off on compute.cfg or pair.cfg?** The GPU driver uses a different
memory-mapping configuration. The compute test deliberately omits the
Marvell and dual-video drivers. Use ordinary macOS for automatic startup.
`./orchard startup` checks the selected normal or native marker and
returns 77 on a recognized compute boot. It never starts a radio.

**GTX 1060 progress:** [the two attended checks](docs/NVIDIA-RESEARCH.md#physical-v2-on-the-surface)
passed on the Surface on 2026-12-15. The chip ID was read and PCI state
restored. The second check mapped, compared and released the training
image. This tests host memory mapping, not GPU execution or CUDA. Use
`./orchard gpu` for results. Do not repeat a request. The
[three-stage size reader](docs/NVIDIA-RESEARCH.md#three-stage-capacity-experiment)
remains offline. The [firmware and engine inventory](docs/NVIDIA-RESEARCH.md#firmware-and-engine-inventory)
and [8897 host mapper](docs/NATIVE-WIFI.md#isolated-radio-mapper-bundle)
passed file verification on a separate Kingston entry, not hardware tests.
The latter cannot connect Wi-Fi on a compute boot. A newer private
[combined reader](docs/FUSION.md#engine-domain-rehearsal) checks
whether the framebuffer and copy-engine domains are enabled. It does
not replace the installed driver or turn the GPU on.

**Offline driver work:** the [copy command check](docs/NVIDIA-RESEARCH.md#isolated-copy-experiment)
and [engine routing checks](docs/NVIDIA-RESEARCH.md#engine-routing) run
without a reboot or access to the GTX. The [Wi-Fi peer interface](docs/NATIVE-WIFI.md#virtual-interface-handoff)
is also isolated. These checks do not enable CUDA or AirDrop.

**Optional USB profiles.** On the recorded Kingston only, save work,
connect AC and the independent USB network adapter, then press `c` at GRUB.
Choose **one** command below. The five-second OpenCore timer starts after GRUB.
For the [automatic startup trial](docs/NATIVE-WIFI.md#native-startup-trial),
keep the Kingston inserted, sign in promptly and leave the cameras closed.
Wait one minute without choosing a network. Run `./orchard check-native-boot`
for a local check or `./orchard check-native-boot --sustain` to also
test the first connection with six Apple HTTPS requests over two minutes.
**Do not issue a manual attachment or firmware request on this profile.**
For the manual lab instead, verify the Kingston from the original private
checkout with `python3 tools/stage_lab.py check-recovery`. **After login**, run
`./orchard check-lab-boot --require-recovery` to verify the running driver.
The same shortcut was used for older versions. Neither check starts the radio.

| Goal | GRUB command | What to expect |
| --- | --- | --- |
| Current manual checks | `configfile /bridge.cfg`, then A | [Bridge](docs/FUSION.md#bridge). No key selects automatic Work after five seconds. |
| Previous manual checks | `configfile /pace.cfg`, then A | [Timed board comparison](docs/FUSION.md#timed-board-comparison). ROM walk completed but controller startup stopped before firmware. |
| Previous manual checks | `configfile /link.cfg`, then A | [Retained mapper](docs/FUSION.md#retained-radio-handoff). GTX ROM comparison timed out before the radio test. |
| Previous combined tests | `configfile /max.cfg` | Same drivers as `audit.cfg` then A. Manual startup; known radio attachment failure. |
| Automatic fallback or manual checks | `configfile /audit.cfg` | [Automatic work by default](docs/FUSION.md#station-or-board-audit). The optional manual entry allows either station-first or GTX checks. |
| Automatic USB with typing guard | `configfile /work.cfg` | [One automatic station attempt](docs/FIELD-GUIDE.md#automatic-usb), dual RGB, Intel display and Type Cover guard. Requires the recorded USB and independent adapter. No GTX experiment. |
| Test Wi-Fi on login | `configfile /native.cfg` | [One automatic startup attempt](docs/NATIVE-WIFI.md#native-startup-trial), native station, dual color cameras and normal Intel graphics. Automatic join and bound traffic verified. |
| Native Wi-Fi development | `configfile /lab.cfg` | [Binding-12 lab](docs/NATIVE-WIFI.md#binding-12-recovery-trial). Manual radio, dual RGB video, guarded IR test and passive GTX visibility. Keep the independent adapter connected. |
| One attended IR still | `configfile /preview.cfg` | [Preview trial](docs/CAMERA.md#one-passive-ir-still) only after USB verification. Run `./orchard check-preview-boot` first. Manual radio, no IR illumination, hardware result pending. |
| Inspect the GPU and radio mapper | `configfile /pair.cfg` | [Attended inventory](docs/NVIDIA-RESEARCH.md#firmware-and-engine-inventory). Independent network required. Check `./orchard check-compute-boot --inventory` first. No Wi-Fi, combo Bluetooth, dual cameras or CUDA on this entry. |
| Qualify the GTX manually | `configfile /compute.cfg` | [On site only](docs/NVIDIA-RESEARCH.md#two-step-gpu-qualification). Independent network required. No automatic GPU probe, Marvell Wi-Fi, combo Bluetooth or camera trial. Run `./orchard check-compute-boot` first. Not CUDA. |
| Qualify both cameras for normal startup | `configfile /video.cfg` | [Both RGB cameras](docs/CAMERA.md#dual-video-trial) with the previous normal Marvell and Bluetooth startup. |
| Orchard network list | `configfile /daily.cfg` | [Manual scan-list radio](docs/DAILY-USE.md#dual-video-with-network-names), not native Wi-Fi. |

The [first lab boot](docs/NATIVE-WIFI.md#first-lab-boot-2026-12-13) reached
IEEE80211 registration and Bluetooth audio routing, but CoreWLAN did not
bind. With [binding-6](docs/NATIVE-WIFI.md#apple-scan-handoff) CoreWLAN
recognized the active, powered interface and the Apple menu opened.
Firmware returned scan records but the Apple list was empty. With
[binding-7](docs/NATIVE-WIFI.md#binding-7-boot-2026-12-13), CoreWLAN cached
21 access points and Apple's menu showed seven network rows. An actual
join returned unsupported before reaching firmware. The
[binding-8 join trial](docs/NATIVE-WIFI.md#binding-8-join-trial) passed
Apple preflight and verified three station address changes on hardware,
but rejected a mixed WPA/WPA2 access point before contacting it.
The [binding-9 WPA2 trial](docs/NATIVE-WIFI.md#binding-9-wpa2-trial)
selects only WPA2-CCMP on that type of network. On the [live test](docs/NATIVE-WIFI.md#binding-9-live-traffic)
Apple's menu joined, obtained a lease and passed one bound HTTPS test.
**Traffic then stopped while still associated, and rejoining failed.**
Keep the independent adapter first. Do not install this trial on normal boot.
The [binding-11 trial](docs/NATIVE-WIFI.md#binding-11-session-trial)
includes the channel fix, partial scan handling and a receive timer fix.
On the [attended test](docs/NATIVE-WIFI.md#binding-11-hardware-result)
Apple showed networks, but the firmware reported association failures.
Do not install binding-11 on normal boot.
**[Binding-12 live result](docs/NATIVE-WIFI.md#binding-12-live-traffic):**
Apple's menu joined the saved 5 GHz network, rejoined after a deliberate
disconnect and reconnected automatically after Off/On requests. Six
Marvell-bound HTTPS samples over two minutes passed on both the first
and third connections. All six samples passed again nearly two hours
after the automatic rejoin. Off dropped the link but still read On.
The [binding-13 fix](docs/NATIVE-WIFI.md#binding-13-power-candidate)
passes the disconnect-first replay offline. It is not in a boot profile.
Use `./orchard wifi --review-service` to compare Apple's generated
Wi-Fi settings with the saved service without changing either.
Apple's power switch is separate from firmware
startup. Recheck a fresh join with `./orchard wifi-link --https --sustain`.
Do not activate the older radio in `station.cfg`.
The original `devices.cfg` radio caused a kernel panic at attach. Do not start it.
No entry enables AirDrop or CUDA. The [Apple menu bar item](docs/NATIVE-WIFI.md#airdrop-menu-bar)
is visible, not proof of peer networking. The [first compute boot](docs/NVIDIA-RESEARCH.md#first-compute-boot)
reached the desktop with a system mapper, but stopped at BAR0 before
reading the chip ID. Do not repeat a failed request. Neither `gpu.cfg`
nor `aperture.cfg` is that profile.
The [infrared pattern test](docs/CAMERA.md#ir-vertical-pattern) passed
on that USB, not a scene preview. [Peer timing tests](docs/NATIVE-WIFI.md#peer-availability-windows)
are offline only.

On the original private checkout, [`./orchard review-normal-video`](docs/DISTRIBUTION.md#normal-video-rehearsal)
tests a full-width front and rear camera upgrade and rollback **on copies only**.
The separate [`./orchard review-normal-native`](docs/NATIVE-WIFI.md#normal-boot-rehearsal)
checks an alternate driver pair and configuration-only rollback, also on copies.
The [older camera-only upgrade](docs/DISTRIBUTION.md#promote-dual-video)
does not apply to the station pair. No private EFI or firmware is in the package.
See [what works without a restart](docs/DAILY-USE.md#what-works-without-a-restart)
for the current camera, Wi-Fi, phone sharing, graphics and IR boundaries.

## Surface Book 2 camera fix

**Front camera LED flashes but the picture is black?** On the tested OV5693,
waiting for the fourth complete sensor frame after each power-up produced
a visible scene. The owner confirmed it in Orchard Camera. Notarized
[build 4 with the continuous USB driver](docs/CAMERA.md#continuous-front-trial)
delivered **640 x 480 at 23.9 to 24.1 fps** after settling, in the standard
centre crop. The [previous normal startup](docs/CAMERA.md#normal-continuous-startup)
retains that executable and its standard-field selector as a fallback.
The promoted pair selects the full front field instead.

**Only your face is visible?** The verified crop uses just **24.7% of the
front sensor width**. The matching [Windows profile](docs/CAMERA.md#windows-reference)
suggests nearly the full width even for a 640 x 480 output. Both binned
wider modes failed before delivery.
On the recorded Kingston [camera.cfg](docs/CAMERA.md#combined-camera-trial),
the owner saw a wider picture at `wide` (1280 x 960), then nearly the full
upper body after selecting `full` (2560 x 1920, 98.8% of active width).
All modes deliver a 640 x 480 preview. The full-window rate is not measured.
With the original Windows volume already mounted, run
`./orchard optics /Volumes/Windows` to compare [estimated lens coverage](docs/CAMERA.md#optical-estimates)
without opening a camera.

**Rear camera:** the owner saw both live cameras with notarized build 5 on
the devices trial. AVFoundation advertised 800 x 600 rear and 640 x 480
front, both at 24 fps. Both stopped cleanly. The physical infrared sensor
answered with ID 0x7750 in standby. The [white indicator and guarded
standby test](docs/CAMERA.md#white-indicator-and-passive-standby-trial)
passed. The lab captured and validated a 640 x 480 sensor-generated
IR pattern. Build 11 adds a separate, [locally authorized still](docs/CAMERA.md#one-passive-ir-still)
for a matching test driver only. No IR scene has been verified yet.

**Processing for video calls:** [Orchard Camera 15](docs/CAMERA.md#video-call-recovery)
starts both cameras in Enhanced, with adaptive white balance, rear colour
noise reduction and rear edge-brightness correction. **Mirror** defaults to off on the front
and on for the rear. Use Original / Enhanced or uncheck Mirror for readable
documents. The extension processes RAW10 before sending video to any client.
In Zoom or Tencent Meeting choose
**Surface Front Camera** or **Surface Rear Camera**; the viewer can stay
closed. Build 12 tolerates brief capture lock contention and clients retaining
several frames. Build 13 keeps that behavior and reduces Enhanced processing
time on Intel. Build 15 reports timer overruns, speeds up the rear detail
pass and isolates errors when switching cameras. A live WeChat call
has not been verified on this release.
Run `./orchard cameras` to read
the modes and video formats without starting a capture. This app update
doesn't add rear-camera hardware support to an older front-only boot.

**Do not attach the original devices.cfg radio.** That build caused a
[kernel panic during startup](docs/NATIVE-WIFI.md#startup-panic).
The reader and helper now block it. For cameras with the existing radio,
the independent [video.cfg profile](docs/CAMERA.md#dual-video-trial)
on this Kingston keeps the older Wi-Fi driver.
On the [binding-6 boot](docs/NATIVE-WIFI.md#apple-scan-handoff)
macOS recognized and powered the Wi-Fi interface and opened the Apple menu,
but CoreWLAN had no networks. Binding-7 addresses that path, not AirDrop.
After activation use `./orchard wifi`, then `./orchard wifi-scan --cached`
or `./orchard wifi-scan` for one Apple scan. These print counts, never SSIDs.
After joining in the Apple menu, [`./orchard wifi-link`](docs/NATIVE-WIFI.md#verify-station-traffic)
checks the active native link and IPv4 locally. Add `--https` only to
test a real transfer through that port. Keep Ethernet connected.
The [reproducible station candidate](docs/NATIVE-WIFI.md#station-binding-candidate)
is a separate manual trial. `./orchard verify-station "$WIFI"` checks a
locally built kext without loading it or publishing a boot entry.
For a locally built GP106 probe, see
[`./orchard verify-gpu "$KEXT"`](docs/NVIDIA-RESEARCH.md#offline-driver-checks).

From the Surface Orchard directory on Intel macOS, with Python 3.10+:

```sh
python3 tools/surface_orchard.py            # read-only: camera, radio, touch, GPU and AWDL
python3 tools/surface_orchard.py --check-cameras  # compare AVFoundation formats, without starting video
python3 tools/surface_orchard.py --check-startup  # daily driver and login checks, no EFI mount
python3 tools/surface_orchard.py --check-restart "$KINGSTON" "$INSTALLED_UBUNTU"  # read only, never restarts
python3 tools/surface_orchard.py --check-gpu  # read-only mapper evidence, 77 expected on normal boots
python3 tools/surface_orchard.py --check-gpu-firmware /Volumes/Ubuntu/lib/firmware/nvidia/gp106  # offline, no GPU access
python3 tools/surface_orchard.py --check-airdrop  # local Wi-Fi, AWDL and Share menu; no transfer
python3 tools/trial_devices.py               # gate and sensor status only
python3 tools/surface_orchard.py --check-framing /Volumes/Windows  # optional, matching mounted Windows installation
./orchard thermal                     # five one-second CPU limit samples (admin)
python3 tools/surface_orchard.py --test     # Xcode host fixtures, no hardware capture
python3 tools/surface_orchard.py --preview  # open the verified installed app idle
```

After joining a network, `python3 tools/surface_orchard.py --test-wifi-https`
optionally sends a [Marvell-bound IPv4 test](docs/NATIVE-WIFI.md#verify-station-traffic)
to Apple. A working USB adapter alone cannot satisfy it.

**Already have the original Orchard camera driver?** See the
[guarded normal-boot repair and rollback](docs/CAMERA.md#normal-front-repair).
The repair is for the recorded installation, not an EFI installer. New machines
need their own verified recovery media, wiring, signed camera extension and
trial. Do not substitute someone else's boot files or disable camera privacy.
The wider experiment remains USB-only. No complete EFI or OEM driver is
distributed.

## Objective

Make the built-in Marvell Wi-Fi, Bluetooth, and NVIDIA GPU usable inside macOS,
including GPU model training. Switching to another OS is outside this project's
scope. A build or a successful probe is not proof that a driver works.

## Initial findings (2026-11-26)

- PCI Wi-Fi: Marvell 88W8897 / AVASTAR, `11ab:2b38`, originally without an
  attached driver.
- Bluetooth: historical hardware logs identify Marvell USB `1286:204c` on port
  1-6. The device was absent before Marvell firmware startup.
- Intel integrated graphics has an Apple Kaby Lake accelerator attached.
  A Metal compute kernel and MPSGraph training test both passed on this machine.
- Historical hardware logs identify NVIDIA `10de:1c20`. It was absent on the
  original normal boot and later enumerated on an opt-in macOS trial.
- A Realtek USB adapter is already providing a separate network interface.

## Development boundaries

Keep experiments outside the installed boot configuration until their behavior
and rollback are understood. Record source revisions, build commands, and actual
test outcomes. Preserve a recovery boot path before testing a kernel extension.
Do not publish credentials, machine serial numbers, complete EFI configurations,
wireless credentials, or raw personal logs.

## Research sources

- [Experimental Marvell macOS port](https://github.com/samjay22/MarvellW8897)
- [Surface Book 2 hardware notes](https://github.com/linux-surface/linux-surface/wiki/Surface-Book-2)
- [NVIDIA's last macOS CUDA installation guide](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
- [NVIDIA open kernel module requirements](https://github.com/NVIDIA/open-gpu-kernel-modules#compatible-gpus)
- [Apple's current PyTorch requirements](https://developer.apple.com/metal/pytorch/)

CUDA 10.2 targeted macOS 10.13; it is not a supported CUDA stack for macOS 15.
NVIDIA's published open kernel modules target Linux and Turing-or-newer GPUs.
These are constraints to investigate, not evidence of a completed GPU driver.

## Current checkpoint

| Area | Verified | Not yet achieved |
| --- | --- | --- |
| Intel GPU | 4,096 compute outputs checked; 200-step MPSGraph training converges | General-purpose framework compatibility or large-model performance |
| Built-in Wi-Fi | Apple menu list, WPA2, DHCP, rejoin, pre-login publication on [Port](docs/FUSION.md#port) and [six HTTPS checks on internal boot](docs/NATIVE-WIFI.md#normal-station-recovery). | Consistent pre-login join, iPhone hotspot data, live open-AP transfer and wake |
| Bluetooth | Owner observed AirPods reconnect. [Host](docs/DAILY-USE.md#host-bluetooth) powered the USB controller. Plain boot reported a connected HCI transport. | Plain-boot service integrity, repeated cold starts, audio and wake on Pulse |
| [Battery](docs/BATTERY.md) | One pack published on macOS; optional read-only historical Windows two-pack comparison | Live base-pack telemetry and accurate whole-device percentage |
| Touchscreen | Physical finger report accepted; owner confirmed on-screen response; login service installed | Pen and palm behavior across sleep/wake |
| [Touchpad while typing](docs/DAILY-USE.md#type-cover-typing-guard) | Combined USB boot reports the 400 ms guard enabled. The automatic `work.cfg` also includes the plugin. | Physical typing, click, drag and wake tests; internal daily driver unchanged |
| AirDrop and Universal Clipboard | Bidirectional discovery on earlier trials. No verified AWDL interface on plain boot. [Receipt](docs/FUSION.md#receipt) includes the experimental [transmit receipt fix](docs/NATIVE-WIFI.md#delayed-pcie-transmit-completion). | Physical Receipt boot, native transfers both ways and cross-device paste |
| Internal display | Intel drives the panel. A mode switch recovered a black panel after wake. [Graphics preflight](docs/references/STALLS.md#intel-display-watchdog) caught the recorded restart loop in replay. | Preventing another WindowServer hang, reliable wake |
| [Internal cameras](docs/CAMERA.md) | Owner saw both live colour cameras, wider front view and Enhanced processing. Build 15 active with both formats on plain boot. OV7251 test bars passed separately. | Build 15 video calls, front full-window rate and a passive IR scene |
| NVIDIA/CUDA | [GP106 identified](docs/NVIDIA-RESEARCH.md#cached-pci-queries) at PCIe Gen 3 x4. [Join](docs/NVIDIA-RESEARCH.md#wake-and-join) measured controller storage, not VRAM. The [nested PPWR port](docs/NVIDIA-RESEARCH.md#nested-port) is offline only. Normal boot keeps the GTX off. | Trusted board firmware, physical VRAM measurement, GPU command completion, NVML and CUDA training on macOS 15 |

The Intel test is a small linear-regression model, not an LLM benchmark or a CUDA
implementation. Metal reports the spoofed device name `Intel(R) UHD Graphics 617`;
the boot configuration and historical PCI identity must be considered separately.

## Reproduce

Use the installed Xcode 16.2 at `/Applications/Xcode.app` with its matching SDK.
The scripts use `DEVELOPER_DIR` locally; they do not change `xcode-select`.

```sh
git submodule update --init --recursive
python3 -m unittest discover -s tests -v
python3 tools/audit_hardware.py --output results/hardware.json
bash scripts/test_gpu.sh
bash scripts/test_sgemm.sh --intel-validation
bash scripts/build_marvell.sh
```

The Marvell build archives pinned upstream sources to a fresh `build/marvell.*`
directory, applies our patch there, and compiles the kext and command-line clients.
It never installs or loads the driver. Consult
`results/marvell-build-verification.json` for the exact artifact location.
Even status queries through the patched user client require administrator privilege.

## Saved work

- `patches/0001-controlled-bringup.patch`: kernel compilation flags, opt-in
  firmware startup, and privilege checks for the experimental Marvell driver.
- `patches/0002-validate-retry-requests.patch`: reject oversized firmware-helper
  requests before interpreting the retry bit. Regression and fault-injection
  tests run with AddressSanitizer and UndefinedBehaviorSanitizer.
- `patches/0003-firmware-input-descriptor.patch`: accept an exact firmware image from an
  IOKit out-of-line descriptor, then transfer only the embedded bytes. Raw MMIO
  methods are disabled during the trial.
- [Train a local dataset with Metal](docs/METAL-TRAINING.md): fit and export a
  linear regression model, or run the native GPU self-test. Verified on the
  Intel GPU; not GTX 1060 training or CUDA.
- `gpu/sgemm.hpp`: a host-buffer matrix multiplication API with cuBLAS-style
  column-major layout and transpose semantics on OpenCL. The default probe
  requires a GTX 1060; Intel validation is explicit. This is not a CUDA runtime.
- [GPU investigation](docs/NVIDIA-RESEARCH.md): disassembled power-off table,
  numerical tests, and the remaining requirements for CUDA execution.
- [Black panel after wake](docs/references/DISPLAY-WAKE.md): the tested Intel mode
  recovery, its readback and physical confirmation, and the checks that did not fix it.
- [USB hardware suite](docs/references/USB-SUITE.md): one opt-in comprehensive
  boot, Wi-Fi-only and GPU-only alternatives, and a read-only login check.
- [Daily-use checkpoint](docs/DAILY-USE.md): installed Wi-Fi password window,
  AirPods reconnect selection, network-list trial, Type Cover typing guard,
  and two isolated test boot folders. Build results are not hardware passes.
- `tools/` and `tests/`: allowlisted audit and artifact verification.
- `docs/INVESTIGATION.md`: evidence, limitations, and test sequence.
- `results/`: local logs and reports, excluded from Git.
- `private/efi-2026-11-26/EFI`: private backup of the working boot files,
  excluded from Git. A backup folder is not a tested recovery USB.
- `private/marvell-test-efi-2026-11-26`: offline candidate only. It preserves the
  baseline boot settings, including existing validation findings; not deployed.

The recovery kit has also been copied and checksum-verified at
`/Volumes/Ubuntu/home/lachlan/SurfaceBook2-Recovery-2026-11-26`. Its checker can
verify EFI read-only from Ubuntu. The owner reported PASS after a live UEFI boot.
See [USB trial and AirDrop requirements](docs/HARDWARE-TRIAL.md) for the next test.

Third-party code remains attributed to its upstream authors and retains its
applicable licenses. This project adapts their Marvell work; it does not claim
to have independently authored the firmware or NXP MLAN implementation.

GitHub transfers must use HTTPS or SSH via `ssh.github.com:443`. Pull before
pushing to an existing remote branch. Never publish `private/` or unreviewed logs.

## Support

Support [Lachlan Chen](https://github.com/lachlanchen)'s independent hardware work:

<!-- support:start -->
[![GitHub Sponsors](https://img.shields.io/badge/GitHub-Sponsors-EA4AAA?style=for-the-badge&logo=githubsponsors&logoColor=white)](https://github.com/sponsors/lachlanchen)
[![LazyingArt Support](https://img.shields.io/badge/LazyingArt-Support-0EA5E9?style=for-the-badge)](https://chat.lazying.art/donate)
[![PayPal Support](https://img.shields.io/badge/PayPal-Support-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://paypal.me/RongzhouChen)
[![Stripe Support](https://img.shields.io/badge/Stripe-Support-635BFF?style=for-the-badge&logo=stripe&logoColor=white)](https://buy.stripe.com/aFadR8gIaflgfQV6T4fw400)
<!-- support:end -->
