# Surface Book 2 field guide

Test machine: 15-inch Surface Book 2, Intel x86-64, macOS 15.7.7 build
24G720, Darwin 24.6.0. These are results from one machine, not a universal EFI.
The earlier [investigation](INVESTIGATION.md) records the state before driver
attachment. **Use this guide for the subsequent hardware test.**

## Daily reference

For daily use, turn on the Surface normally on AC, without Volume Down
or a GRUB command. If the firmware picks USB first, remove the Kingston
while powered off. [Early Wi-Fi startup](NATIVE-WIFI.md#early-normal-startup)
on the internal profile no longer waits for sign-in unless a previous
early attempt was interrupted. Keep Camera closed until the radio
starts. Use [the normal checks](NATIVE-WIFI.md#normal-station-recovery)
after sign-in. The tools below are **not** startup requirements.

`./orchard startup` on a daily profile checks the current boot's
one-shot claim separately from station registration and the native
link flag. A claim precedes attachment and is **not** proof of
firmware completion. A registered Wi-Fi port may be unlinked. An
active link need not have a usable address. Check `./orchard wifi-link`
for IPv4. A failed camera or Bluetooth check can still make the overall
report incomplete. Never repeat firmware startup to fix a join.

The original private checkout now has a reference at
`private/daily-24G720`. A developer preparing a future everyday
profile should start from a disposable copy of this reference and
account for every change. It contains this machine's private identifiers
and firmware. Never publish, redistribute, or copy it onto another Mac.
It is not a whole-disk backup, an installer or an independent boot disk.

| Command | Scope |
| --- | --- |
| `./orchard check-defaults` | Installed jobs, viewer and [Bluetooth system file](references/STALLS.md#bluetooth-system-file). Checks the internal EFI only with an explicit read-only `--efi` mount. |
| `./orchard after-restart` | Compare a new plain boot with the [private pre-maintenance marker](references/STALLS.md#after-maintenance). No automatic actions. |
| `./orchard daily-base` | Private reference only. No mounted boot volume required. |
| `./orchard daily-base --compare /path/to/EFI/OC` | Read a proposed OpenCore directory and identify differences from the automatic startup set. Does not edit any file in it. |
| `./orchard daily-base --new-guarded plain` | Prepare the [internal typing candidate](DAILY-USE.md#plain-boot-input) plus Work and native USB references. No EFI write. |
| `./orchard daily-base --prepare` | Reconstruct once from pinned local inputs if absent. Never repairs or replaces an existing copy. |
| `./orchard daily-base --new next` | Prepare private copies of the three automatic profiles together. Does not copy the running trial, overwrite a workspace or edit boot media. |
| `./orchard daily-base --rehearse` | With separate Kingston and internal Ubuntu mounts, read the rescue kit and exercise the actual recovery code on a temporary private copy. No writes to either volume. |

For a new everyday change choose a short lowercase name. All three copies
are local and contain private boot identifiers. Only the config plists
are writable. Review each separately; a changed file requires review,
not a new automatic startup exception.

```sh
./orchard daily-base --new next
./orchard daily-base --compare private/everyday-next/internal/EFI/OC
./orchard daily-base --compare private/everyday-next/usb/SB2/work
./orchard daily-base --compare private/everyday-next/usb/SB2/native
```

The local `work.cfg` and `native.cfg` shortcuts must each point directly
to their own loader. The builder now requires the complete private work
reference as well as the native one. It will not substitute a manual
station or GPU trial if the typing guard is missing. Only the three
copied OpenCore configurations are editable. The ordinary internal
profile remains unchanged; the USB typing guard still needs a physical
test. To rehearse all three comparisons in a disposable directory on
the original checkout, run `ORCHARD_REHEARSE_DAILY=1 python3 -B -m unittest discover -s tests -p test_daily_base.py`.

On 2026-12-16 the installed ordinary station helper matched a clean
rebuild, and the read-only internal EFI check passed both daily loaders
and the 401-file OpenCore set. All eight comparisons passed on the
internal EFI and both new copies. The internal partition was unmounted.
Of 22 observed Kingston OpenCore configurations, only the native copy
had the automatic station marker. The dispatcher checks hardware and
the matching driver pair, not the GRUB filename. The diagnostic and
rescue configurations remain distinct; in particular `normal.cfg` is
not the ordinary internal macOS boot.

The comparison reads the folder containing `config.plist`, not the
GRUB shortcut. The USB-only marker selects the known `native.cfg`
layout with its original bundle names; no USB marker selects the internal
reference with the two aliased bundles. USB copies containing the
standalone Type Cover driver are checked against the exact work
projection. Simultaneous marks are refused.
Feature lines help locate regressions. Only an exact complete tree can
return 0; a legitimate change still needs its own review. The check does
not grant automatic startup to test builds, validate a new OS build or
verify an EFI loader outside the checked folder. The recorded daily copy
and the physical Kingston native profile passed. The combined Fusion
folder returned 77 as intended.

**2026-12-16 local:** The copied 401-file OpenCore tree and both
loaders matched the internal readback. This includes the normal
station marker, the active Wi-Fi and dual video bundles, Bluetooth
support, touch dependencies, the previous fallback bundles and the
five-second picker. The rehearsal restored the previous configuration,
interrupted the next activation after replacement, confirmed automatic
rollback, then successfully activated the exact normal profile, all on
disposable files. These tests do not establish bootability on a different
macOS build. Keep build and hardware gates in place across upgrades.

## Automatic USB

For the original Surface and Kingston only: `configfile /work.cfg` goes
straight to the five-second OpenCore picker. No second menu, GPU request
or manual station command. Keep AC, the base, the original USB and active
independent en1 connected as the primary route. On this Surface, Work
can [start Wi-Fi before login](NATIVE-WIFI.md#early-usb-startup).
Sign in within three minutes with Camera closed for the login fallback.
The daily camera extension makes both color cameras available on demand.
Use `./orchard startup`, `./orchard wifi-link` and `./orchard typing`.
Confirm Bluetooth audio, each RGB preview, touchscreen, keyboard, dragging
and gestures. A successful file check is not proof of a join.

The [builder](../tools/stage_work.py) starts with the exact 385-file
native station reference. Only the Type Cover selection in `config.plist`
and the three signed standalone driver files differ. The previous nested
plugin stays on disk but is not selected. No change to radio firmware,
launch jobs, GPU visibility, DMA policy, camera extension or internal EFI.
This is **not** the mapped station, IR or NVIDIA experiment. The original
`native.cfg` remains the USB fallback. For everyday use without the USB
or independent network adapter, boot internal macOS normally on AC.

From the original private checkout only:

```sh
python3 -B tools/stage_work.py prepare
python3 -B tools/stage_work.py review
./orchard daily-base --compare private/camera-work-1
```

With the separately mounted, verified Kingston and read-only internal
Ubuntu backup, the explicit `publish` action adds a new entry only;
`check` repeats readback without writing. Neither changes the startup
disk. In the isolated [GRUB test](NVIDIA-RESEARCH.md#grub-path-check)
add `--work` to check both shortcuts. Seven synthetic starts selected
the expected loader and kept the saved variable record intact.
No drivers or private firmware run inside that test.

**2026-12-17, physical USB readback (24G720).** The additive install
verified all 388 work files. Both checks of the 1,042-file recovery
set and rollback helpers passed. The 391-file go and next profiles,
385-file native station and older entries were preserved. Internal
startup was not changed. The owner confirmed automatic association,
Bluetooth audio, dual RGB and touch on the native reference. The
combined work profile still needs its own physical login and typing test.

## What actually happened

**2026-12-16, combined preparation:** [fusion.cfg](FUSION.md) is the
single attended path for inventory-v1, CIO2 mapping, RGB/IR and the
binding-18 station clock. It does not share a Wi-Fi owner with the
mapper-only companion. Two driver builds matched; the host failure tests
and seven virtual GRUB cases passed. On a physical Fusion boot the
[revised login check](FUSION.md#first-fusion-logins) and live observer
agreed on the initial GTX phase, with the camera and radio waiting.
Run `./orchard check-fusion-boot`, not the separate compute or lab commands.
For automatic Wi-Fi and normal RGB service, still boot directly.

**2026-12-16 local, direct startup recheck:** From the still-running
physical-v2 boot, read-only verification of the internal ESP matched all
401 OpenCore files, both loaders, the five-second picker and the exact
normal-station configuration. The previous internal fallback and Kingston
recovery files passed. The ESP was unmounted without a write. The installed
camera release and the existing radio, camera, touch and menu jobs checked
out. The updated menu passed eight local checks, including the AppKit
menu, late automatic join and isolated GPU builds. It was staged and read
back for next login with a verified backup. No restart, radio action or
camera capture. These are file and service checks, not a normal login test.

The additional `pair.cfg` entry has the inventory-v1 driver and a
mapper-only companion. It is **not** a daily profile. The original
`compute.cfg` remains physical-v2; its two requests on this boot are
spent. Neither of these entries has a working onboard station.

**2026-12-15, compute.cfg:** The Intel panel, independent en1 route,
system mapper and GP106 PCI identity were present. The [first attended
request](NVIDIA-RESEARCH.md#first-compute-boot) stopped before BOOT0.
No PCI decode change was issued and there was no device memory test.
The original build is retired. Do not retry on the same boot.

This entry intentionally omits the Marvell and camera trials. It does
not indicate that normal startup preferences were lost. For daily use
boot the internal macOS entry, not the GPU test. The [Apple AirDrop
item](NATIVE-WIFI.md#airdrop-menu-bar) was made visible in Control Center
settings. No AWDL interface or iPhone transfer was verified.

The first compute boot also loaded the older auxiliary `OrchardCamera`
driver. An attached legacy driver with zero clients is **not** a working
dual-camera installation. The preflight checks for open legacy and video
clients. `./orchard doctor` and `./orchard startup` now recognize the
isolated GPU driver by its UUID, service and Microsoft endpoint markers.
The latter exits 77 instead of auditing it as a daily installation.
The installed Orchard menu shows `GPU test: built-in Wi-Fi off` on the
two recorded compute builds. It does not offer station joins, read saved
networks on open or schedule AirPods reconnects on that profile. Network
and Bluetooth settings are still available. Neither the label nor the
USB filename authorizes a hardware test.

**2026-12-15, native.cfg and normal installation:** The owner confirmed
automatic Wi-Fi after login without selecting a network, both Orchard
Camera previews, Bluetooth audio and touch. The first Marvell join passed
six interface-bound HTTPS samples twice, with independent en1 still first.
This qualifies the tested pair, not AirDrop or sleep recovery.

The [normal station installation](NATIVE-WIFI.md#normal-station-recovery)
added two parallel bundles and selected the same five files as the USB
trial. It changed one internal configuration, preserving the five-second
picker, original bootloaders, Intel display and old bundles. A separate
start marker selects the normal helper through the existing one-shot job.
No job reload or firmware operation was part of installation. The exact
rollback was rehearsed on a copy. Recovery files on the Kingston and
the internal EFI were verified again after a read-only remount of the EFI.
**Pending:** first ordinary boot, actual automatic startup without the
Kingston, an open-network transfer, switch Off readback and resume.

**2026-12-15, binding-12 lab:** [Three joins, two deliberate disconnects,
two complete traffic checks](NATIVE-WIFI.md#binding-12-live-traffic).
Automatic reconnection worked after requesting On. Off dropped the link
but did not read back as Off. The separate USB adapter remained first.
No AWDL interface. The passive GTX disappeared from PCI enumeration
between login and the resumed station test. No GPU reset was attempted.
No normal startup change or new IR test in this run.

**2026-12-14, normal boot read-only audit:** The recorded ESP had
all 385 expected front-only files, with 11 additional files outside
the injection directories. The five-second picker, radio and front
startup jobs, viewer and active extension 10 passed their checks.
Normal boot still has the continuous front camera with standard field
and the count-only Marvell driver. No EFI write. Use the separate
[dual profile qualification](DISTRIBUTION.md#promote-dual-video)
before replacing that camera executable.

**Wi-Fi boot check:** [Binding-12](NATIVE-WIFI.md#binding-12-recovery-trial)
keeps `lab.cfg`. Verify the running version after boot with
`./orchard check-lab-boot --require-recovery`. Do not confuse the
one-shot Apple power preference with attaching or starting the radio.

**2026-12-14, binding-11 hardware:** [IR test bars and shutdown passed](CAMERA.md#ir-vertical-pattern)
before the single radio startup. [Apple Wi-Fi listed networks](NATIVE-WIFI.md#binding-11-hardware-result)
but association did not complete. No AWDL or CUDA. Keep the independent
connection first. Do not issue a second attach or firmware start.
The normal dual-camera rehearsal and exact rollback passed on private
copies only; the lab is **not** the normal video qualification profile.

**2026-12-14, optional lab media:** [Binding-11 and the IR pattern driver](NATIVE-WIFI.md#binding-11-session-trial)
passed readback on the Kingston. No automatic startup or default change.
Check the running pair with `./orchard check-lab-boot --require-session`.
For Wi-Fi only skip every IR step. For both, the [attended white-light,
standby and pattern sequence](CAMERA.md#ir-vertical-pattern) must precede
radio attachment. Never carry over a previous boot's indicator result.
On any ambiguity stop. Rollback to the previous verified pair with
`python3 tools/stage_lab.py rollback-session` on the original checkout.

**Restart handoff (2026-12-14):** At the end of the binding-9 run the
native interface had no link or IPv4 lease. The independent en1 service
was first and passed a bound HTTPS test. Leave it first. The new
Orchard menu was staged without restarting the live one. On the next
attended `lab.cfg` boot, close Camera, verify the running pair and
inspect `python3 tools/trial_devices.py status` before any request.
Do not restart services or attach a controller that is already attached.
After the optional guarded IR sequence and a separate manual radio start,
use the Apple menu and test the connection with
`./orchard wifi-link --https --sustain` and a separate rejoin.
Keep real AirDrop, GPU execution and IR preview marked unverified.
No experimental peer or mapper implementation is installed.

The Kingston FAT volume and installed Ubuntu partition can shadow one
another on case-insensitive mounts. Verify both physical identities
before operating on a path. After the two mounts were separated,
Spotlight was busy indexing the installed Linux filesystem. Indexing was
disabled for that volume only; the macOS and Kingston settings were left
enabled. To reverse this on the original machine, first verify the
distinct installed Ubuntu mount using `front_frame_on_mount.volumes()`
and use `sudo mdutil -i on` with **only that verified path**. Do not
reuse a path from before reboot or infer a disk identity from case.
The observed reduction in load is not a diagnosis of panel blackouts.

**2026-12-14, binding-9 lab:** One [native Apple-menu join and HTTPS
transfer](NATIVE-WIFI.md#binding-9-live-traffic) succeeded. Traffic
subsequently stalled despite an active link. The independent USB service
was moved ahead of the native trial; both services remain enabled. No
internal EFI change. The [infrared interlock](CAMERA.md#white-indicator-and-passive-standby-trial)
passed one witnessed white-light pulse and a separate guarded OV7251
standby read, not video. Bluetooth was powered; no AWDL interface. The
GTX was visible on PCI only.

**2026-12-14, binding-8 lab:** Apple Wi-Fi was initially off as designed.
After manual startup and power-on the Apple menu had seven enabled rows.
The chosen AP advertised both WPA and WPA2. The station rejected this
before contacting the router. Do not infer an incorrect password.
See [the binding-9 command tests](NATIVE-WIFI.md#binding-9-wpa2-trial).
Bluetooth was powered, but there was no `awdl0` or AirDrop transfer.
The subsequent [channel fix](NATIVE-WIFI.md#binding-10-channel-trial)
is an offline result, not evidence that this AP lacked a DS parameter
or that a native connection passed traffic.

**2026-12-14, binding-7 lab:** [Apple's join path](NATIVE-WIFI.md#binding-8-join-trial)
returned unsupported before MLAN started a connection. No Marvell IP or
AirDrop transfer. A separate [black panel after display idle](references/DISPLAY-WAKE.md#join-investigation-2026-12-14)
was reported. Do not restart the radio or cycle the panel repeatedly.

**2026-12-13, binding-7 lab:** [The Apple menu showed network rows](NATIVE-WIFI.md#binding-7-boot-2026-12-13)
after a manual attach, start and power-on. CoreWLAN cached 21 access
points across both bands. A normal boot still uses the earlier driver.
Do not treat this scan result as association, IP traffic or AirDrop.

**2026-12-13, binding-6 lab:** The owner reported a black panel before a restart
and confirmed a visible desktop afterwards. Do not infer the cause from
the boot profile. The [display notes](references/DISPLAY-WAKE.md) distinguish
physical evidence from software readback. Following one manual attach
and firmware start, the Apple menu opened and the live Wi-Fi service
powered on. [CoreWLAN still saw no access points](NATIVE-WIFI.md#apple-scan-handoff).
Bluetooth was powered; no AirDrop link. The replacement Kingston
`lab.cfg` contains the next scan and IR guard builds, not a GPU driver.
The normal boot, default route and working daily service were not changed.

At 19:48 (UTC+8) on the same binding-6 boot, the display woke in
software but the physical panel was black. The owner confirmed recovery
after one [temporary display refresh](references/DISPLAY-WAKE.md).
No system sleep, restart, boot edit, GPU command or service restart was
required. The trigger has not been isolated.

**2026-12-12 update:** the owner confirmed front and rear video on the
devices trial. CAM3 returned the OV7251 standby ID; no IR image was taken.
The original native station panicked at controller startup.
[Do not attach that radio](NATIVE-WIFI.md#startup-panic). The earlier
Ethernet-style daily radio and its startup jobs have not been replaced.

**2026-12-12, camera boot:** [Orchard Camera](CAMERA.md#normal-front-repair)
delivered a real front picture after sensor warmup. The installed
[signed viewer and extension build 3](CAMERA.md#installed-build-3) produced
640 x 480 at 2.0 fps on the existing USB boot. The owner also confirmed
Wi-Fi, Bluetooth and touch input. No radio, touch, GPU, Windows or display
configuration was changed by the front executable update. A normal boot
still needs a preview check. The physical rear sensor returned its ID;
neither rear nor IR delivered video.

**Later the same day:** [Build 4 and the continuous USB trial](CAMERA.md#continuous-front-trial)
supersede the four-frame experiment on the Kingston. The existing warmup
driver still ran at 2 fps after the app update. At that point normal
startup still used warmup. The trial retained the same GRUB shortcut and was
not a GPU test. After the trial boot, the standard centre crop delivered
278 frames in a short check at around 24 fps. Both larger binned modes
reported descriptor faults. The subsequent [unbinned field trial](CAMERA.md#unbinned-field-trial)
is staged on USB, not tested on the sensor. The GTX was absent from PCI,
and the Marvell service still appeared as Ethernet with no AWDL interface.

**Normal startup update:** the [continuous camera executable](CAMERA.md#normal-continuous-startup)
was subsequently installed on the internal ESP. The tested one-shot job
selects the working crop only on the matching driver. The USB-only wider
build is excluded. Five-second picker, radio and Intel display settings
were unchanged. Readback passed; normal-boot verification remains pending.

**Combined camera candidate:** the separate [camera.cfg entry](CAMERA.md#combined-camera-trial)
on Kingston keeps the original `front-scene.cfg` and `normal.cfg` intact.
It combines unbinned front windows, a bit-exact faster reducer and one
explicit rear pattern diagnostic. Readback and offline checks passed.
The owner later booted this profile, saw a wider picture and stopped the
preview. Both the login observation and the idle driver reported `wide`.
At `full` the owner subsequently saw nearly the whole upper body. The rear
OV8865 passed the physical test pattern with clean shutdown. The active
notarized viewer and extension are now both build 5. The next
[video.cfg trial](CAMERA.md#dual-video-trial) has full front and rear live
interfaces, one at a time. A chart is **not** proof of a rear scene. No
GPU or radio experiment is included in that entry.

The Windows device installation history included PCI 10de:1c20. On this
macOS camera boot the device was absent under the base bridge, so the CUDA
probe did not submit GPU commands. The Marvell service appeared as Ethernet
and no AWDL interface was present. No AirDrop or Universal Clipboard transfer
was verified. Check [Apple's Universal Clipboard requirements](https://support.apple.com/en-gb/102430)
separately from Bluetooth audio or a working Internet connection.

**Intermittent stalls:** a later slowdown coincided with four samples at
402 MHz with PROCHOT reported. A normal-looking `pmset -g therm` did not
rule this out. See the [measurements, Spotlight change and reversal](references/STALLS.md).
The particular component responsible for the limit is unknown. No firmware
or thermal protection change was made.

| Step | Observation | What it does not prove |
| --- | --- | --- |
| Independent recovery | Owner booted Ubuntu live and saw PASS; the checker verified backup files and internal boot files | A full macOS system-volume restore |
| Marvell PCI | Experimental driver attached to 11ab:2b38; BAR2 mapped, 1 MiB | A connected network |
| Firmware | Physical card accepted 723,540 bytes in 2,762 blocks, zero retries, ready status 0xfedcba00 | Sleep/wake or long-term stability |
| Bluetooth | USB 1286:204c appeared after firmware; bluetoothd opened the composite device; macOS reported powered-on USB controller and GATT/HID/audio services | Pairing, working audio, or AirDrop |
| Wi-Fi | MLAN initialized, found 24 BSS entries, associated using WPA2-Personal on channel 36; DHCP supplied an address | Other security modes or roaming |
| Data path | Marvell-owned en5: six interface-bound gateway pings returned, zero loss; HTTPS returned 200 with that interface's local address | Speed benchmark, all-day reliability, or automatic reconnect |
| Touch | Existing BigSurface 1.1.0 / HID 1.0.0 stack plus rebuilt IPTSDaemon connected to panel 045e:0020. First finger report passed through HID; owner confirmed touch worked | Pen tilt, edge accuracy, palm rejection under all conditions |
| GPU | Intel Metal training passed. No GTX 1060 OpenCL device in this boot | Native NVIDIA execution or CUDA |

No credentials, BSS names, peer names, IP/MAC addresses or firmware table dumps
are needed to reproduce these checks. Never send Wi-Fi passwords in a support
thread. The local join prompt and menu do not save the passphrase.

At the end of the session a second interface-bound HTTPS request also returned
200. macOS had selected the Marvell interface as its default IPv4 route after
association; no network service order was manually edited. USB rollback
contents and the normal EFI passed readback. Rollback logic was unit-tested;
the destructive restore was deliberately not run on the newly installed EFI.

## Installed components

| Location | Purpose |
| --- | --- |
| Internal ESP: EFI/OC/Kexts/MarvellW8897Kext.kext and EFI/OC/config.plist | Verified normal-boot radio bundle and one Darwin-limited OpenCore entry |
| /Library/Application Support/SurfaceOrchard/Radio | Root-owned admin client, pinned firmware, one-shot startup script |
| /Library/LaunchDaemons/art.lazying.surface-orchard.radio.plist | Run the startup check once; already-registered core is left alone |
| /Library/LaunchDaemons/art.lazying.surface-orchard.camera-field.plist | Set the approved front camera field once on the exact continuous build; no capture |
| /Library/Application Support/SurfaceOrchard/Camera | Root-owned field selector and build check |
| ~/Library/Application Support/SurfaceOrchard/{Touch,Menu} | User-mode touch processor and native menu utility |
| ~/Library/LaunchAgents/art.lazying.surface-orchard.{touch,wifi-menu}.plist | Start those two user jobs at login, no crash loop |
| Kingston: SB2/{undo.py,radio-before.plist,radio-rollback.json} | Guarded recovery command, original private plist, checksums |

The normal EFI was installed, read back, and unmounted. A subsequent normal
boot is not yet recorded here. No OS upgrade, Bluetooth injector, GPU power
override, input-monitoring permission change, or keystroke logger was installed.
To stop automatic firmware startup without changing EFI, boot out the radio
launch daemon and move its plist out of /Library/LaunchDaemons; this does not
undo firmware already running. To disable driver injection use the USB rollback.

For maintainers, the normal-boot tools take the following inputs. BUNDLE and
VALIDATOR must be the tested kext and matching OpenCore validator. BACKUP
is the private known-good EFI directory; STAGE is a new private directory.
Use identifiers from the actual machine's recovery manifest, not from another
owner. This project's installer intentionally rejects a different driver hash.

```sh
python3 tools/stage_test_efi.py --backup "$BACKUP" --kext "$BUNDLE" \
  --validator "$VALIDATOR" --output "$STAGE"
python3 tools/enable_normal_radio.py prepare "$USB" "$BACKUP" "$STAGE/EFI" \
  "$VALIDATOR" "$ESP" "$PARTUUID"
# Only after a live trial, verified rollback, and explicit owner approval:
sudo python3 -B tools/enable_normal_radio.py install "$USB" "$BACKUP" "$STAGE/EFI" \
  "$VALIDATOR" "$ESP" "$PARTUUID"
```

The system radio service uses the reviewed files under `radio/`. Install its
script, the tested marvell_fwupload client and the pinned firmware in the
root-owned Radio directory above (root:wheel, directory and executables 0755,
firmware 0644). Install the plist in /Library/LaunchDaemons as root:wheel 0644,
then bootstrap it in the system launchd domain. Verify its exit status and
/var/log/surface-orchard-radio.log. With a running core, it must exit without
a second hardware request. Never run a persistent root daemon out of a Git
checkout, user-writable Homebrew path, or the USB.

## Reproduce in stages

1. Inspect the hardware and keep a separate, actually booted recovery route.
   Use [the USB preparation notes](SETUP-CHECKPOINT.md) and [trial instructions](HARDWARE-TRIAL.md).
   Do not copy another machine's OpenCore config, identifiers or raw EFI.
2. Build with `bash scripts/build_marvell.sh`. The build does not install
   anything. Trial-start the exact artifact; confirm PCI attachment first.
   `unsupported / no-grounded-reset-semantic` is an attach-time annotation;
   do not issue register resets or infer firmware state from it. Check the live
   client's result instead.
3. With work saved, request a single firmware upload using the built
   `marvell_fwupload` and the hash-checked project firmware. Inspect Bluetooth
   **before** starting MLAN. A repeat while firmware is resident should say
   already-ready, with no second transfer. Use the client's `--start-core`,
   `--status`, `--scan`, and `--scan-status` for separate milestones.
4. Join a WPA2-Personal network you may use. On this installation the Orchard
   menu provides **Join WPA2 Network** and **Scan Nearby**. Alternatively:
   `python3 tools/join_local.py "/Library/Application Support/SurfaceOrchard/Radio/marvell_fwupload"`.
   Wait for `--connect-status` to report associated, then resolve the interface
   **from this controller** with `--interface`. It is not always en5.
5. On macOS, substitute the returned name for IF in these commands. Leave
   the fallback network attached:

   ```sh
   IF=$("/Library/Application Support/SurfaceOrchard/Radio/marvell_fwupload" --interface)
   ipconfig getifaddr "$IF"
   ping -n -q -b "$IF" -S "$(ipconfig getifaddr "$IF")" -c 6 "$(ipconfig getoption "$IF" router)"
   curl -4 --noproxy '*' --interface "if!$IF" --max-time 12 -so /dev/null \
     -w 'HTTP %{http_code}; local %{local_ip}\n' https://www.apple.com/library/test/success.html
   ```

   The optional [port-bound HTTPS probe](NATIVE-WIFI.md#verify-station-traffic)
   performs the interface checks without printing local addresses. It also
   works with the separate native trial, which has no legacy menu client.
6. Native Wi-Fi menus and AWDL are **not** part of this daily driver. The radio currently
   exposes an Ethernet-style interface. The Orchard menu is a separate AppKit
   status item, not a modification of Control Center. It reads its own
   controller and requests scans/joins via a fixed local admin client. On a
   machine without noninteractive authorization those actions fail; **do not
   grant blanket passwordless sudo** to make this work.

## Touch and input

The original companion was disabled and linked to a missing Homebrew fmt 9
library. `bash scripts/build_touch.sh` builds the upstream
[IPTSDaemon v1.4](https://github.com/Xiashangning/IPTSDaemon/tree/v1.4)
from pinned sources; GSL, spdlog and inih do not need separate runtime installs.
Existing Surface model presets under /usr/local/iptsd are required. The build
rejects dependencies outside Apple's system libraries. Our changes cap finger
reports, reject incomplete/flat frames, and report the first accepted finger
once without logging coordinates. Check for [a second active client](#touchscreen-ownership)
even if the login job is running.

Test the resulting OrchardTouch executable under the logged-in user, tap a
blank area, then stop the test before running
`python3 tools/install_touch.py /path/to/OrchardTouch`. Never run two touch
processors at once. The installer also handles OrchardWiFi for a first install.
Use `bash scripts/build_menu.sh` for the current menu, then
`python3 tools/update_menu.py build/OrchardWiFi` for an existing installation.
See the subsequent [daily-use checkpoint](DAILY-USE.md).

Both run as login agents, not root. To stop one, use
`launchctl bootout gui/$(id -u)/art.lazying.surface-orchard.touch` or substitute
`wifi-menu` for `touch`. Move its matching plist out of ~/Library/LaunchAgents
to prevent the next login launch. No global event tap, touchpad click filtering,
mouse-axis reversal, or gesture remapping was installed by this work.

### Touchscreen ownership

**2026-12-26, plain boot.** The system launch daemon was enabled again.
Despite a missing library at its recorded path, the old daemon loaded
fmt 9 from another local directory. The touchscreen driver had two
open clients, one each for IPTSDaemon and OrchardTouch. The
[input wait and processing flags](https://github.com/Xiashangning/BigSurfaceHIDDriver/blob/f1aab181c3050602780a7ef34b3a123928a4d53f/BigSurfaceHIDDriver/IPTS/IntelPreciseTouchStylusDriver.cpp#L220-L264)
are shared. Stopping [either client](https://github.com/Xiashangning/BigSurfaceHIDDriver/blob/f1aab181c3050602780a7ef34b3a123928a4d53f/BigSurfaceHIDDriver/IPTS/IntelPreciseTouchStylusUserClient.cpp#L85-L118)
can drop the device back to single touch. This could affect touch
reliability. It does not establish the cause of a display or system stall.

On this machine the exact older executable and plist were checked, as
were the running OrchardTouch login job, signature, binary and both
client identities. Only the future launch of the old system job was
disabled with `launchctl disable system/com.xavier.IPTSDaemon`.
Both running clients remained open. No plist, driver or EFI was removed.
For rollback the matching administrative action is
`launchctl enable system/com.xavier.IPTSDaemon`, **only** when reverting
to the old processor instead of the login agent. Do not start both.

`./orchard check-defaults` checks the login job and system launch policy.
After an ordinary login, `./orchard touch` and `./orchard startup` also
check for the single built-in MEI panel and exactly one processing
client belonging to that login process. Neither opens the device nor
records touches. Until a fresh login after restart, a disabled legacy
job can still own a live client. Confirm tapping, dragging and release
on the panel separately. This is not the Type Cover palm guard.

## Recovery and upgrades

The wireless installer uses two explicit phases: **prepare** on the verified
Kingston, then **install** on the identified internal GPT ESP. It checks the
baseline, tested kext contents, loader hashes and rollback copy. It adds one
Kernel.Add entry and one kext, not a whole replacement EFI. The normal entry is
limited to Darwin 24.6.0. The one-shot radio launch daemon also checks build
24G720 and the loaded driver UUID; it does not repeatedly retry, join a network,
select a default route, or install a kext. Another build or host requires
separate qualification, not editing out the checks.

**Rollback:** Boot the prepared Kingston via Volume Down + Power, choose
**Try Ubuntu**, open a terminal, and run:

```sh
sudo python3 -B /cdrom/SB2/undo.py
```

It identifies the internal FAT ESP by PARTUUID and verifies the known loaders
and before/after config hashes. It restores **only** the old plist; the unlisted
kext is then inert. It refuses an unrelated configuration. Shut down, remove the
USB, and boot normally. The earlier read-only recovery checker expects the old
config; a mismatch after intentional installation is expected until rollback.
This is **not** a rollback for a macOS OS update. Keep the USB private: it
contains a machine-specific config. A normal cold boot and sleep/wake are
separate acceptance tests from EFI readback.

Before an OS upgrade, retain a verified data/system backup and recovery boot,
and restore or disable experimental injections. Test a separate volume/boot
copy first. Repeat firmware, Wi-Fi traffic, Bluetooth pairing, finger input,
palm/typing, sleep/wake, Intel compute and default-route tests. Do not enable
the new build automatically. Apple silicon instruction translation does not
supply an Intel kernel, a Surface firmware interface or a Pascal GPU driver.

On this machine two mounted volumes both called Ubuntu shadowed each other.
Always verify bus type, device and GPT identity, not just the name. The installer
stopped before writing when the path resolved to the wrong disk. Do not force
unmount a busy recovery drive or publish a raw disk image.

In this session only Spotlight had open handles on the shadowing Linux
volume. Its indexing was disabled, the indexing worker was gracefully
restarted, and the volume was unmounted without force and subsequently mounted
at /Volumes/Surface-Installed-Ubuntu. The USB remained /Volumes/ubuntu.
No change was made to indexing on the macOS system or data volume.

See [Apple's explanation of Rosetta](https://developer.apple.com/documentation/apple-silicon/about-the-rosetta-translation-environment):
the translator runs Intel applications on Apple silicon and excludes kernel
extensions. A future Apple-silicon-only OS on this Intel hardware is a different
virtualization or emulation project, not an upgrade this driver enables.
