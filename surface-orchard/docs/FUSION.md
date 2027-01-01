# One boot for three attended tests

## Receipt

**December 31, 24G720, original Surface and paired Kingston only.**
Receipt is staged on the USB; no physical Receipt boot has been verified.
Save work and shut down with the base, AC, independent network adapter
and Kingston attached. Hold Volume Down while powering on. In GRUB
press `c`, enter `configfile /receipt.cfg`, press Return and choose
macOS. No second hotkey. Sign in promptly and leave Camera closed.
For the previous USB profile use `configfile /pulse.cfg`; for the
unchanged internal loader disconnect Kingston while powered off.

This successor to Pulse
keeps the same GTX status reader and all daily device files. Only the
Marvell executable changes. It combines [direct timing and delayed
transmit receipts](NATIVE-WIFI.md#delayed-pcie-transmit-completion).
The updated clients recognize both builds. The USB readback verified
the direct shortcut, the five-second OpenCore timeout, both profiles,
the 1,042 recovery files and rollback helpers. Seven virtual firmware
boots checked selection and fallback, not the physical display or drivers.

After the [private rehearsal](NATIVE-WIFI.md#private-receipt-clients),
review the signed helper pair and the existing rollback chain on the
original desktop without swapping files:

```sh
python3 -B tools/stage_reply.py --receipt prepare --radios "$ASAN_BUILD" "$TSAN_BUILD"
python3 -B tools/flow_startup.py --receipt review "$POWER" "$BLUETOOTH"
python3 -B tools/update_hotspot.py --from-version 22 "$APP_A" "$APP_B"
```

Preparation does not publish a shortcut. After the separate installation
and publication, run `./orchard check-defaults --usb "$KINGSTON" --receipt`
on the new boot to verify pairing. Preserve the Pulse fallback and Hotspot 22
backup. File review on plain boot is not a hardware permit: require a clean
Bluetooth service check and an attended desktop before live trials.
No GPU compute workload, native peer transfer or panel stability is
established by these checks.

**January 1, 2027, before the first physical Receipt boot.** On the
original desktop, `python3 -B tools/stage_reply.py --receipt check`
verified both Kingston profiles, the recovery pair and rollback files.
The separate `check-defaults --usb "$KINGSTON" --receipt` audit passed
the startup files, jobs, viewer, extension and trial helpers but returned
77 on the plain boot: the live Apple Bluetooth signature did not verify.
No recent current-boot SIGBUS or APFS read errors were reported. The
present plain boot loads BlueToolFixup; Receipt and Pulse disable it.
Do not assume that the next boot will pass. Repeat the audit there
before hardware tests. See [plugin isolation](references/STALLS.md#bluetooth-plugin-isolation).

On this desktop the paired AirDrop test and CUDA launcher now use the
same nonblocking lock as GTX status, peer startup and infrared. Run
one at a time. Wait for [post-release display observation](references/STALLS.md#intel-display-watchdog)
to finish before the next operation. No delay or lock was added to
everyday device startup. These changes are in the desktop tools; the
staged boot files do not need replacing.

## Pulse

**Original Surface Book 2, 24G720, paired Kingston only.** At the
Kingston GRUB prompt, press `c`, enter `configfile /pulse.cfg`, press Return,
then choose macOS. No second hotkey. Keep the base, charger and separate
network adapter attached. Ordinary internal boot and `retry.cfg` remain
available. Do not replace the internal EFI with the Pulse profile.

Pulse keeps 391 of Retry's 392 boot files, including OpenCore, the
automatic station policy on AC, independent HS06 Bluetooth startup, RGB
cameras on demand, touchscreen, Type Cover typing guard and the GTX
status reader. The one replacement is a new Marvell executable for
[direct embedded schedules](NATIVE-WIFI.md#direct-embedded-schedules).
The startup helpers recognize both station identities. The Bluetooth
helper waits through the existing first BlueTool startup before checking
driver identity, rather than exiting when the new driver is not yet
visible. The existing platform, integrity, power and first-failure
checks still apply. No GTX, AirDrop or infrared capture is started at boot.

Seven virtual firmware paths passed, and the address and thread sanitizer
builds produced byte-identical Marvell executables. This is not a physical
boot or proof of successful Bluetooth audio, hotspot association, AirDrop
transfer, Universal Clipboard, infrared preview or CUDA.

To verify the prepared entry use `python3 -B tools/stage_reply.py --pulse check`.
After boot, use `./orchard check-defaults --usb "$KINGSTON" --pulse`.
Check normal Wi-Fi, Bluetooth and camera availability before any attended
hardware work. If the system signature does not verify, keep using the
working station and do not run a live peer or GTX test. The desktop
rollback is `python3 -B tools/flow_startup.py --pulse restore`; the USB
fallback is `retry.cfg`. Hotspot 22 has its own verified app rollback
through `tools/update_hotspot.py --from-version 21 --restore`.

## Retry

**Original Surface Book 2, 24G720, paired Kingston only.** For the next
AirDrop test, use `configfile /retry.cfg` at Kingston GRUB, press Return
and choose macOS. There is no second hotkey. `configfile /signal.cfg` is
the preceding USB entry; ordinary internal boot is unchanged.

Retry replaces **one of Signal's 392 boot files**: the Marvell executable.
Apple can [repeat its peer selection](NATIVE-WIFI.md#repeated-master-selection)
without cancelling an identical pending request. The matching desktop
catalog keeps prior station identities. Automatic station and independent
Bluetooth startup, RGB cameras available on demand, touch and typing guard
use the existing policy. This is not evidence that every device worked on a
physical Retry boot. The GPU reader is still status-only, not CUDA. No
automatic peer request, infrared light or GPU launch.

On this machine the maintainer prepares `--retry` with the same workflow
as Signal below, using two `--peer-repeat` radio builds. The next-launch
desktop update retains Signal's menu and signed helpers. For desktop rollback
use `python3 -B tools/flow_startup.py --retry restore`; for the separately
versioned Hotspot app the update/restore pair is `--from-version 19`.
Do not install a private EFI or vendor firmware from another machine.

After an attended boot, first run the Signal health and link checks below.
A failed integrity check or a missing peer interface is not a reason to
restart the working station. Once the actual peer interface is ready,
`./orchard share-test airdrop --round-trip` uses Apple's chooser and checks
for the exact file coming back. It reports aggregate bytes on the same
bound Marvell peer separately during the chooser and return wait, when
available. No packet capture, address lookup or credit for unrelated traffic.

**December 31 readback:** The original Kingston passed publication and
an independent readback of Retry, Signal and 1,042 recovery files. Seven
virtual GRUB paths kept the stored test boot arguments unchanged. The
installed next-launch helpers and Hotspot 20 passed verification. On the
current plain boot the station passed bound HTTPS; the full
`./orchard check-defaults --usb "$KINGSTON" --retry` check returned 77
because the system Bluetooth integrity check failed. The media passed;
stay on plain boot for daily use and do not start a live peer or GPU
trial from that result. No Surface reboot or iPad transfer was tested.

## Signal

**Original Surface Book 2, macOS 24G720 and paired Kingston only.**
At Kingston GRUB press `c`, enter `configfile /signal.cfg`, press Return
and select macOS. No second hotkey. Keep AC, the keyboard base and the
separate network adapter connected, sign in promptly and keep Camera
closed during hardware checks. Previous USB entry: `configfile /carry.cfg`.
For the ordinary internal boot, power off and remove the Kingston.
Signal does not replace either path or select itself at power-on.

Signal replaces just the Marvell executable among Carry's 392 files.
The [peer change](NATIVE-WIFI.md#following-an-elected-peer) defers the
probe until a sync request, pairs two firmware clocks and follows one
direct election. It is not evidence of an iPad receiving a file. The
ordinary station, USB Bluetooth recovery, RGB camera services, touchscreen
and typing guard do not wait for a peer or GPU test. Camera availability
does not mean automatic capture. The [power-lines reader](NVIDIA-RESEARCH.md#flow-power-lines)
remains status-only. There is no new automatic GPU or IR request.

Before a live trial check `./orchard startup`, `./orchard bluetooth --health`
and a station-bound `./orchard wifi-link --https`. A service integrity
failure, recent bus error, blackout or missing recovery device blocks
the trial. Use `./orchard airdrop` for observation. Peer history is
specific to the loaded driver; record an actual received file separately
in each direction and pasted content separately for Handoff.

Private reproduction: add `--peer-intent --peer-latch --peer-follow` to
the Carry build flags. Use two independently compiled radio directories
and rebuild the two signed startup helpers from this catalog.

```sh
python3 -B tools/stage_reply.py --signal prepare --radios "$R1" "$R2"
python3 -B tools/stage_reply.py --signal private
python3 -B tools/flow_startup.py --signal review "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --signal upgrade "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --signal verify
python3 -B tools/stage_reply.py --signal publish
python3 -B tools/stage_reply.py --signal check
./orchard check-defaults --usb "$KINGSTON" --signal
```

The desktop rollback is `tools/flow_startup.py --signal restore`, returning
to Carry's three files. Hotspot 19 is independent: `tools/update_hotspot.py
--from-version 18` selects its update and restore pair. None of these
commands installs private firmware from GitHub.

**December 30.** Two complete builds produced the same driver; the
thread and address/undefined sanitizer runs passed. 944 regression
tests and seven synthetic GRUB starts passed. Signed startup helpers
and the next-launch menu passed readback; the Hotspot update and
retained rollback pair verified. The ordinary desktop still failed the
Apple Bluetooth service signature check. No live peer or GTX request.

The physical Kingston passed complete readback of Signal, Carry,
the boot chain, 1,042 recovery files and rollback helpers after one
publication. The command is available; a real Signal boot, radio-clock
measurements, transfer and paste are still unverified. No internal EFI
or firmware boot order change.

## Carry

**Original Surface, Kingston and macOS 24G720 only.** Carry is the optional
USB test of [overlapping peer output](NATIVE-WIFI.md#overlapping-peer-output).
Wave remains the previous entry. Carry replaces only the Marvell executable
in Wave's 392-file OpenCore payload. The native station, USB Bluetooth, RGB
cameras and input configuration do not wait for an AirDrop or GTX experiment.
It does not turn the cameras on, select a different normal boot, enable CUDA,
or automatically start a peer interface.

After successful USB publication and readback, the optional Kingston command
is `configfile /carry.cfg` at GRUB. There is no second hotkey. Keep the
keyboard base, charger and independent network adapter connected. For daily
internal boot, remove the Kingston while powered off. A verified USB entry
is not a reason to reboot a working desktop or to retry a previous freeze.

Private rebuild: keep Wave's switches and add `--tx-overlap`. Use two
separately built radio directories and the corresponding signed power and
Bluetooth helpers:

```sh
python3 -B tools/stage_reply.py --carry prepare --radios "$R1" "$R2"
python3 -B tools/stage_reply.py --carry private
python3 -B tools/flow_startup.py --carry review "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --carry upgrade "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --carry verify
python3 -B tools/stage_reply.py --carry publish
python3 -B tools/stage_reply.py --carry check
./orchard check-defaults --usb "$KINGSTON" --carry
```

`tools/flow_startup.py --carry restore` returns the desktop files to their
Wave versions. Hotspot 18 adds Carry's UUID; its separate update/restore
pair is `--from-version 17`. Neither tool starts the radio. Check Bluetooth
service integrity and recovery on the actual boot before any hardware
trial. AirDrop requires an actual received file, and Universal Clipboard
requires pasted content; discovery alone verifies neither.

Preparation results: two independent radio builds and signed helper
builds matched, 937 regression tests passed, and seven synthetic GRUB
starts preserved the saved test boot arguments. On the original plain
desktop, the file-only power, Bluetooth and next-login menu update passed
readback without restarting the services. Hotspot 18 passed readback and
the separate rollback check; it did not join a phone during preparation.

**Original Kingston readback:** the first publication synced the shortcut
and then timed out querying the volume identity. Publication was not
repeated. A separate read-only `--carry check` passed on the physical
stick: Carry, Wave, boot chain, menus, 1,042 recovery files and rollback
helpers. The publisher now retries only that final read-only identity
query once on timeout, then still verifies the complete payload. A changed
device, repeated timeout or failed readback remains a stop condition.

## Wave

**December 30, 2026. Original Surface, Kingston and 24G720 only.**
Use `configfile /wave.cfg` at GRUB, no second key. This is an optional
USB test, not a required restart. Keep AC, the keyboard base and the
independent adapter attached. Sign in promptly without sleep. The
previous entry is `configfile /near.cfg`. For internal startup, power
down and remove the stick. Do not select an older manual GTX test
expecting automatic radio startup.

Wave retains 391 of 392 [Near](#near) files. Only the station
executable differs. The [shared desktop](DAILY-USE.md) keeps automatic
native Wi-Fi and the Host Bluetooth check independent of GPU,
camera or peer tests. Front and rear cameras are available on demand.
The typing guard is still USB-only. No IR capture, AWDL interface
request or GTX test runs automatically. GTX remains a power status
build, not the [separate upload worker](NVIDIA-RESEARCH.md#gp106-upload-barriers).

Wave [checks translated radio headers](NATIVE-WIFI.md#translated-data-with-radio-metadata),
bounds [standby and cancellation](NATIVE-WIFI.md#peer-session-gate)
and records time rejection classes, not frame contents. These are
host results. Do not repeat the [Join request](references/STALLS.md#join-desktop).
A physical Wave start, peer timing, AirDrop delivery and iPhone paste
are unconfirmed.

For a private rebuild, keep the Near switches and add
`--tx-drain --try-publish --try-session --rx-quality --rx-info`. Use two independent
builds and follow the [Send sequence](#send) with `--wave` instead of
`--send`. Retain the original recovery files, previous station, both
signed helpers and menu rollback. `tools/flow_startup.py --wave restore`
returns to the matching Near set. The separate [Hotspot 17](DAILY-USE.md#iphone-hotspot)
update uses `--from-version 16`. Do not mix binaries from different pairs.

Two station builds matched byte for byte. All 934 regression tests
passed. Seven synthetic firmware starts preserved the test variable
record. Both desktop checks passed after the file-only update.
The original Kingston passed publication and a separate readback,
including the Wave and Near payloads and 1,042 recovery files.
The running legacy plain desktop still failed the Apple Bluetooth
signature check. No live hardware request was authorized by these results.

## Near

**December 30, 2026. Original Surface and 24G720 only.** Near is a
single station executable change from [Send](#send). It adds
[bounded first peer admission](NATIVE-WIFI.md#first-peer-entry) and
checks [wrapped peer frames](NATIVE-WIFI.md#wrapped-peer-frames)
before the original Marvell receiver strips their outer header.
The [shared startup path](DAILY-USE.md) accepts this station whether
or not the passive GTX and camera services have published. There is no
peer request, camera capture or GPU test at startup. This is not a
confirmed fix for a freeze, a transfer or an iPhone paste.

**Original Kingston:** `configfile /near.cfg`, no letter. Keep the base,
AC and the independent network adapter attached, sign in promptly and
leave the cameras closed for startup checks. The previous USB choice
remains `configfile /send.cfg`. For the normal internal path, power
down and remove the USB. No change to boot order. These are private
entries, not universal installers. Do not start a peer or GTX test
based only on a successful disk check. In particular, do not repeat the
[Join request](references/STALLS.md#join-desktop).

Use `--rx-envelope --try-entry` after the Send switches. Build the
radio twice and use the same checks as [Send](#send), replacing
`--send` with `--near`. For rollback retain the Send
station, signed power and Bluetooth helpers, menu and original recovery
files. The separate [Hotspot 15](DAILY-USE.md#iphone-hotspot) updater
accepts `--from-version 14`. No change to internal EFI is required.
Never copy this station into an earlier configuration or copy one
startup helper without its matched partner.

Two independent station builds matched. Rebuilding without the new
admission switch reproduced the preceding RX envelope binary. All 930
regressions passed, and seven virtual firmware boots left the synthetic
boot arguments unchanged. On the original Mac the matched power helper,
USB Bluetooth helper and menu were updated without restarting services.
Use `tools/flow_startup.py --near restore` to restore the Send set before
reverting its files; do not pair that older set with the Near station.
Hotspot 15 was independently verified with its version 14 backup.
Publication and independent readback verified both USB entries, the
1,042 recovery files and the rollback helpers. Six Apple HTTPS samples in two minutes returned 200 on
the same Marvell join on plain boot. This was not a hotspot or peer
test. The plain-boot Bluetooth signature failure still blocks live tests.

## Send

**December 29, 2026. Original Surface and 24G720 only.** This is
Burst with one station binary replaced. [Matched TX completion](NATIVE-WIFI.md#matched-tx-completion)
keeps the first and second peer frames in order across different PCIe
completion timings. Three cases which lost all 64 second packets on
Burst now submit all 64 in the host driver test. This does **not**
confirm an iPad transfer, a cross-device paste or a fix for the
previous physical freezes.

**Original Kingston only:** `configfile /send.cfg`, no additional
letter. For plain boot, shut down and remove the stick. The USB entry
keeps the [shared startup path](DAILY-USE.md) for native Wi-Fi and
Host Bluetooth. RGB cameras remain available on demand. Touch and
the 400 ms typing guard do not depend on peer or GPU success. Neither
an AirDrop interface request nor a GTX experiment runs at startup.
The GTX component is for status only; CUDA is not installed by Send.
Infrared capture remains off.

**Private build:** retain the Burst build switches, add
`--tx-receipt` and build into two separate directories. Check the
matching power and Bluetooth helpers before replacing either one:

```sh
python3 -B tools/stage_reply.py --send prepare --radios "$R1" "$R2"
python3 -B tools/stage_reply.py --send private
python3 -B tools/flow_startup.py --send review "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --send upgrade "$POWER" "$BLUETOOTH"
python3 -B tools/flow_startup.py --send verify
python3 -B tools/stage_reply.py --send publish
python3 -B tools/stage_reply.py --send check
./orchard check-defaults --send --usb "$KINGSTON"
```

Use `tools/flow_startup.py --send restore` for the retained matching
helper set. The [Hotspot app](DAILY-USE.md#iphone-hotspot) has a
separate rollback. No service reload is needed to verify the files.
The last check also inspects the **running** Mac. A signature failure
is a stop condition for live trials even when the USB checks pass.
Leave the independent adapter, base and charger connected. Sign in
promptly and check `./orchard startup` on the new desktop.

Two independent station builds matched. All 926 regressions passed.
Seven virtual firmware runs preserved the synthetic boot argument
record. Neither those runs nor reading back the files boots macOS.
Publication and a second, independent readback verified Send, Burst,
the 1,042 recovery files and the USB rollback helpers. After the
desktop update, six Apple HTTPS samples over two minutes still used
the same Marvell connection on ordinary boot. No iPhone join tested.

## Burst

**December 29, 2026. Original Surface and 24G720 only.** Burst changes
one of Reply's 392 files. The station can now keep a [second peer
frame](NATIVE-WIFI.md#bounded-second-frame-handoff) while the first
leaves the port. The other 391 files, including the passive GTX
status driver, are unchanged. **No live transfer, Clipboard, CUDA
or infrared video result.** There is no automatic peer or GTX request.

The [shared station list](DAILY-USE.md) keeps Wi-Fi, the Host Bluetooth
startup path and Hotspot in sync. Color cameras are available on demand;
touch and the 400 ms USB typing guard do not wait for a peer, camera
or GPU operation. The old Join peer request is still disabled.

**Original Kingston only.** The shortcut is `configfile /burst.cfg`;
no second letter. Check `./orchard check-defaults --burst --usb "$KINGSTON"`.
An integrity error, storage fault or display failure blocks hardware
tests even if the USB files verify. Keep the keyboard base, charger
and independent adapter connected. Sign in promptly. Check
`./orchard startup` on the new desktop before any attended operation.
For the internal boot, power off and remove the stick.

**Private build procedure.** Add `--burst` to the Reply build (keep
`--reply`). Build two separate folders and verify before publication:

```sh
python3 -B tools/stage_reply.py --burst prepare --radios "$R1" "$R2"
python3 -B tools/stage_reply.py --burst private
python3 -B tools/flow_startup.py --burst review "$POWER" "$BLUETOOTH"
```

On the reviewed machine, `--burst upgrade` uses the same helper paths.
`--burst verify` and `--burst restore` take no paths. Each previous
menu and signed helper pair must match. The update changes files only.
`tools/stage_reply.py --burst publish` requires the existing Reply
entry and checked startup set. Use `--burst check` to read back without
publishing. Seven synthetic firmware runs retained the original boot
argument record. They did not run macOS or the radio.

The two independent station builds were byte-identical. All 922
regressions passed with the Burst executable on the original desktop.
The menu, power and Bluetooth helpers and their old copies verified
without reloading any service. USB publication matched the complete
prior SB2 inventory plus Burst and preserved every earlier shortcut.
A separate readback verified both entries, the 1,042 recovery files
and rollback tools. The [plain system integrity issue](references/STALLS.md#plain-desktop-december-29)
still applies. Media checks are not a hardware-test permit.

## Reply

**December 29, 2026. USB only, 24G720.** No physical boot yet.
The [peer fixes](NATIVE-WIFI.md#reply-peer-traffic-in-both-directions)
change one of Flow's 392 files: the station executable. All 391 others,
including its GP106 status driver, are identical. Bluetooth and Apple
Wi-Fi startup, RGB camera availability, touch and the 400 ms typing
guard do not depend on an AirDrop, infrared or GPU test. This does
not retrofit obsolete manual trials or enable capture at startup.

On the **original Kingston** only: `configfile /reply.cfg` at GRUB.
No second letter. Keep AC, keyboard base and the separate network
adapter connected. The picker waits five seconds. For ordinary boot,
power down and remove the Kingston. No change to the internal EFI or
to the recovery boot order. As on Flow, check `./orchard startup` and
`./orchard check-defaults --reply --usb "$KINGSTON"` first. Stop on
an integrity error, storage fault or blackout. The old Join peer
request remains disabled.

**Maintainers, private workspace only.** Use the Flow radio build
with `--reply` added. Keep both independently built bundles. Neither
client nor the startup checker accepts a Flow client as a Reply client.

```sh
python3 -B tools/stage_reply.py prepare --radios "$R1" "$R2"
python3 -B tools/stage_reply.py private
python3 -B tools/flow_startup.py --reply review "$POWER" "$BLUETOOTH"
```

Only on the reviewed machine: the separate `--reply upgrade` action
takes the same paths. `--reply verify` and `--reply restore` take no
paths. Backups retain the Flow menu and both signed helpers. A partial
change restores the previous set; no live reload. Keep the new set
while using Reply. `stage_reply.py publish` requires a complete
startup set and the verified original Flow entry. `stage_reply.py check`
rechecks media without publishing. The seven synthetic firmware cases
preserved the stored argument record. They do not run macOS drivers.
On the original desktop, all 919 regression tests passed. The updated
signed helpers and previous copies were verified without service
reload. After publishing, the entire SB2 file inventory matched the
old tree plus Reply. All preceding shortcuts, Flow, the 1,042 recovery
files and rollback helpers passed revalidation. This is a file result,
not a sign-off on the running plain system's Bluetooth daemon.

## Flow

**December 29, 2026, 24G720. Prepared, not yet booted.** The Kingston
and desktop have been read back. The normal boot choice is unchanged.
The [plain startup](DAILY-USE.md) again passed Marvell traffic but
the Apple Bluetooth signature check failed. This blocks hardware
trials. Publication of files is not clearance to submit a request.

Flow preserves 390 of 392 Join files. Its two changes are the
[peer interface and receive path](NATIVE-WIFI.md#flow-peer-registration)
and [GP106 status reader](NVIDIA-RESEARCH.md#flow-power-lines). Wi-Fi,
USB Bluetooth, camera services, touch and the USB typing guard retain
their own startup paths. Do not wait for AirDrop, GTX or the infrared
sensor to use them. RGB cameras are available on demand; no capture,
infrared illumination, peer start or GPU probe is scheduled.

**Original recovery media only.** The direct shortcut is
`configfile /flow.cfg` at Kingston GRUB, no letter after Return.
The five-second picker selects macOS. For internal boot, power off
and remove the Kingston. Preserve the earlier entries for recovery;
do not retry a failed peer start on Join. Inspect
`./orchard startup` and `./orchard check-defaults --flow --usb "$KINGSTON"`
before any attended test. An invalid signature, storage fault or
display failure is a stop, not a reason to force a retry.

**Maintainer reproduction, private workspace only.** Use the Join
radio recipe with `--flow` added (keep `--child-id`) and build
`bash scripts/build_gp106.sh power-lines`, each twice with the 15.2
SDK. Use distinct output folders:

```sh
python3 -B tools/stage_flow.py prepare --radios "$R1" "$R2" --boards "$G1" "$G2"
python3 -B tools/stage_flow.py private
python3 -B tools/flow_startup.py review "$POWER" "$BLUETOOTH"
```

The original desktop uses the signed power and Bluetooth helpers and
the pinned menu. The separate `upgrade` action takes the two paths
above. `verify` and `restore` take no paths. The exchange leaves the
running jobs untouched. Only after review does `stage_flow.py publish`
add a new shortcut and folder. Verification covered the prior Join
tree, 1,042 recovery files and rollback tools. All seven virtual
firmware cases preserved a synthetic stored argument record. No
physical boot, peer traffic, training or imaging result follows from
those tests.

## Join

**Three physical starts, December 29, 24G720.** The original Surface
reached the desktop three times. See [startup results](DAILY-USE.md#join-files)
and [the two stalls](references/STALLS.md#join-desktop). Do not repeat
the Join peer attempt. The launcher allows observation only on this profile.

**Original media only.** Join was selected with `configfile /join.cfg`.
No A or T. To return to the previous profile, use
`configfile /wake.cfg`. For internal boot remove the stick while powered off.
If the display blacks out or a request stalls, stop hardware tests; do not
replay requests or count a cached result as a new measurement.

Join uses 390 of the 392 [Wake](#wake) files unchanged, including the
picker and OpenCore settings. The two replacements are:

- [Marvell](NATIVE-WIFI.md#association-evidence): admit a fresh station
  association by its matching connected event instead of assuming a
  fixed count of earlier radio events. No automatic peer request.
- [GP106](NVIDIA-RESEARCH.md#wake-and-join): distinguish the power
  controller's stable halt flag from its pending interrupt state and
  inspect memory **capacity**, conditionally. No GPU kernel or firmware
  upload. No automatic GPU access or dependency of startup on this result.

The [desktop update](DAILY-USE.md#join-files) is installed. Bluetooth
depends on publication of the Marvell USB function, not on AirDrop. The
two color cameras remain available on demand. The [IR-only window](CAMERA.md#independent-passive-infrared)
uses the same installed app. No sensor or indicator is started at boot.
The typing guard is the USB trial, not a change to normal input.

From a healthy desktop on the original Mac, set `KINGSTON` to the actual
mount point. Check `./orchard check-defaults --join --usb "$KINGSTON"`
before any attended requests. The deployed files, AC, separate route
and startup jobs are checked, not the live outcome. Acceptance still
requires actual traffic over the station, peer data in both directions,
an independently observed clipboard paste and separately validated GPU
work. Do not use a failed or partial session to authorize another attempt.

**Reproduce on the original private workspace only.** Build the Wake
Marvell variant twice with `--join` appended after `--wake`. Build
`bash scripts/build_gp106.sh power-limits` twice. Use the 15.2 SDK.
Give the four distinct output directories to:

```sh
python3 -B tools/stage_join.py prepare --radios "$R1" "$R2" --boards "$G1" "$G2"
python3 -B tools/stage_join.py private
```

Publication is separate and restricted to the checked Wake session.
`python3 -B tools/stage_join.py publish` requires the reviewed startup
set, verified media and an intact Wake entry. It refuses an existing
destination. The actual readback verified the Join tree, shortcut,
retained older profiles and 1,042 recovery files. Seven virtual boot
cases retained the synthetic firmware variables. No internal EFI change.

The [publisher](../tools/stage_daily.py) and [readback](../tools/check_defaults.py)
check a separate digest of the 390 unchanged files on Host, Wake, Join
and subsequent automatic builds. A new whole-profile digest alone cannot
change the boot configuration, Bluetooth mapping, cameras or input.
The two variable executables still have to match the profile manifest.
Before publication, the recovery chain back through Mesh must contain
each expected tree **and** its exact GRUB shortcut. This was checked
read-only on the Kingston after staging Join. The [registration test](../tests/test_join.py)
also covers the station identifiers outside the firmware tree. These
checks do not retrofit archived manual profiles or prove a cold boot.

For an offline component comparison use `./orchard daily-base --compare`
with the path to the candidate OC directory. A complete file manifest,
not a directory name or a picker label, selects a reviewed automatic
desktop. On December 29 this check matched the internal reference,
Native, Work, Host, Wake and Join. A missing HS06 mapping, typing
driver or GTX trial payload in a modern profile fails the comparison.
The [actual Join controller check](NVIDIA-RESEARCH.md#wake-and-join)
is separate from these file checks.

## Wake

**First physical boot, December 29, 24G720.** The owner confirmed
Bluetooth and Wi-Fi working after boot. The native station on en5
was powered, joined on 5 GHz channel 44 and passed an interface-bound
HTTPS 200 check. The primary route stayed on en1. Bluetooth selected
USB, completed both scripts and remained powered with the same process
across the ten-second sample. Apple signature verification passed.
Both enhanced RGB formats were registered on demand. The 400 ms typing
guard and one touchscreen client were present. No new frame, input,
Bluetooth audio or phone hotspot test is implied.

The local Handoff listeners were active. The initial Apple peer request
failed with a missing capability. On a separate attended request, Wake
recorded acceptance and a stable handoff result **10** (no verified
first home at publication) without an AWDL interface. This narrows the
failure to a station prerequisite. Do not resubmit on the same boot.
No transfer or remote paste was confirmed.

**December 29, 24G720.** One optional Kingston entry. This is a
machine-specific test, not an installer for another Surface. Power off
normally. Leave the base, charger, independent network adapter and
verified Kingston attached. Hold Volume Down when powering on. At
GRUB press `c`, enter `configfile /wake.cfg`, press Return and select
macOS. No second shortcut or test key. Sign in promptly, keep Camera
closed and observe the physical screen. `configfile /host.cfg` is the
previous profile. To use internal boot, power off and remove the stick.

Wake keeps **390 of 392** [Host](#host) files byte-identical, including
the camera, Type Cover, both HS06 USB views, OpenCore config and picker.
The two replacements are Marvell and the GTX status driver. Startup
does not wait for a GPU request, peer request or camera permission.
Wi-Fi firmware still needs stable AC. Bluetooth uses the USB function
of the same combo card, so no helper can power it before that function
appears. Color cameras register for use on demand; neither indicator,
sensor nor IR illumination should turn on just because the Mac booted.

- The Wi-Fi change targets the observed gap after a desktop peer grant.
  Previously a timestamp could be recorded without another station event
  during its lifetime. A successful one-shot grant now enters or coalesces
  the existing serialized station call. Retirement drops this reference
  under the same lock **before** draining the call. No second work loop,
  timer, live reattach or second grant. The client waits through the
  intermediate history values instead of treating them as terminal errors.
  `OrchardPeerHandoff` distinguishes work accepted by the worker from a
  grant merely recorded by the caller. It is **not** proof of an AWDL
  interface, peer discovery, AirDrop transfer or Universal Clipboard paste.
- The [GP106 status window](NVIDIA-RESEARCH.md#controller-status)
  distinguishes a transient scrub from one that persisted throughout
  the short observation. It does not start an engine or load firmware.
  It cannot run CUDA or supply NVML.
- [Host Bluetooth](DAILY-USE.md#host-bluetooth) now recognizes Wake's
  exact station build. The existing Wi-Fi power job and login menu
  also recognize it. The same signed app, desktop peer request and
  local IR dialogs were checked for availability. IR bars on Host do
  not establish a usable infrared preview.
- Host lost its display later in the session. The elapsed time alone
  does not establish a GTX cause. Do not repeat a request after a
  blackout or an ambiguous return. Verify physical display, current
  service integrity and recovery before any attended hardware work.

**Reproduce on the original private workspace only.** Use the 15.2 SDK.
Build the Start Marvell variant twice with `--wake` added to the end
of its `--child-id` options. Build `bash scripts/build_gp106.sh power-settle`
twice. The four separate build directories supply the arguments below.
The private preparation verifies two matching binaries per driver, all
392 files, published UUIDs, 1,084 Wi-Fi and 326 GTX imports, plus the
associated user clients. The earlier Host tree is required.

```sh
python3 -B tools/stage_wake.py prepare --radios "$R1" "$R2" --boards "$G1" "$G2"
python3 -B tools/stage_wake.py private
```

The [next-startup repair](DAILY-USE.md#wake-files) and USB publication
are separate. Only the recorded stopped plain boot can publish:
`python3 -B tools/stage_wake.py publish` adds two paths, refuses an
existing shortcut or directory and checks all other SB2 files and
shortcuts against their pre-write inventory. Verify with
`python3 -B tools/stage_wake.py check`. This is a **file check**.
Seven virtual firmware cases retained the synthetic variable record.
The original Kingston passed readback of all 392 Wake files, the entry,
unchanged previous profiles and 1,042 recovery files. The full local
suite passed 877 tests with the 24G720 kernel, paired Wi-Fi binary,
private profiles and FAT fixture enabled. Neither that rehearsal nor
readback counts as a physical boot, controller start or data transfer.
After login use `./orchard check-defaults --wake --usb "$KINGSTON"`
with the actual mount point. That check requires healthy running jobs
and system Bluetooth verification, unlike the offline file check.

## Host

**Physical Host result, December 29, 24G720.** The controller matched
`host` and `host-compatible`. Both interfaces were configured. The
first BlueTool instance timed out after 31 s and Apple reported USB
power off. A temporary automatic firmware-update opt-out during one
graceful exit of the first, unpowered service allowed both scripts to
finish. Unlike Port, the external USB selector saw 0x0a12:204c, found
the interfaces, returned true and selected the third-party controller.
Apple reported power on about 0.34 s after the successful boot script.
The temporary setting was removed. Power remained on, with no new
service launch in 45 seconds. Apple signature verification passed and
no current-boot SIGBUS or compressed page-in errors were found.
This was a live recovery, not a cold-start result. See the
[installed Host helper and rollback](DAILY-USE.md#host-bluetooth).

The pre-login observer recorded station publication at 25.2 s and
power already on at 31.1 s. These are observations, not proof that
the observer initiated power or selected the network.
Marvell-bound HTTPS succeeded before and after Bluetooth recovery with
the independent interface primary. Front and rear Enhanced formats,
the touchscreen client and 400 ms Type Cover guard were registered.
No physical input or frame tested. Local Handoff listeners were active.
The first minute of this boot recorded AWDL creation failure for a
missing capability. Bluetooth advertising and the presence of the local
peer worker do not prove that the Mac can receive a file.

**Attended follow-up, same Host boot.** Six HTTPS samples in two
minutes passed on one Marvell association, channel 36. The peer worker
accepted one request. The progress sequence stopped at
`prompt / confirmed / submitting / accepted / unconfirmed`. No peer
startup, creation or binding property appeared on the controller and
there was no BSD AWDL interface. No Finder handoff or file transfer.
Do not interpret an absent history as permission to submit again.
Bound HTTPS and Bluetooth power still passed afterwards. The GPU
[status observation](NVIDIA-RESEARCH.md#controller-status) reported
both scrub bits; the [infrared check](CAMERA.md#independent-passive-infrared)
reached sensor bars without a scene. No reboot between these tests.

**December 29, 2026, physical Port boot, 24G720.** The pre-login
helper found native Wi-Fi already on at about 26 s. A single station
association on channel 36 passed HTTPS with the source address bound
to the Marvell interface before and after the Bluetooth check. The
independent adapter remained primary. The enhanced front and rear
formats, touchscreen client and 400 ms typing guard were present. No
new camera capture, physical input or GTX test. The
[plain and USB Work startup helpers](NATIVE-WIFI.md#deferred-login)
were upgraded on this desktop and verified without loading them.

Port published both HS06 interfaces and its legacy vendor alias. The
host retained vendor 0x1286. BlueTool timed out and a power request
returned BT_ERROR_NOT_IMPLEMENTED. During one temporary firmware-update
opt-out, the Apple boot and init scripts completed, but bluetoothd
explicitly rejected 1286:204c as neither Broadcom nor CSR. The service
fell back to internal selection and relaunched. The opt-out was removed,
the failed service instance retired and no extra launches were observed
over 45 s. Do not repeat this experiment at startup. Apple's service
signature passed. **Bluetooth stayed off.** The peer worker was present,
but no AWDL pair, AirDrop transfer, Instant Hotspot connection or remote
clipboard paste was confirmed. No live peer request was made.

**Host is an optional Kingston experiment.** Of the 392 files in Port,
only the [codeless Bluetooth personality](../tools/surface_bluetooth.py)
changes. Both the USB host and reciprocal legacy views request vendor
0x0a12 for the built-in HS06 device. Retain its original vendor in a
separate registry property, and preserve the product, names, interfaces
and hardware descriptors. A compatibility ID alone cannot establish
device identity. macOS could still read the physical ID or time out
earlier. No system binary patch, firmware substitution, default change
or internal EFI edit. This does not establish controller power.

Seven virtual firmware cases passed. The Kingston shortcut, 392 Host
files, previous profiles, rollback helpers and 1,042 recovery files
passed readback. For this workstation only:
save work, shut down fully, keep the Kingston, base, AC and independent
adapter connected. Hold Volume Down at power-on, press `c` in GRUB,
enter `configfile /host.cfg`, select macOS and sign in with Camera
closed. No timed hotkey. On regression, shut down and use
`configfile /port.cfg` for the preceding USB configuration.

Maintainer: `python3 -B tools/stage_combo.py check --host` verifies the
medium. Check `./orchard startup` and `./orchard bluetooth --health`.
Only on a clean result, `./orchard bluetooth --controller` should show
`host`, `host-compatible`, both interfaces and USB power on. Check
service stability, audio, bound HTTPS and each camera separately. Stop
on a blackout, repeated service launches or an integrity error.

## Port

**December 28, 2026, 24G720.** On the physical Twin boot, native Wi-Fi
joined on channel 36 and returned HTTP 200 bound to the Marvell address,
with the independent route unchanged. The first power request came from
macOS. See the [pre-login timing fix](DAILY-USE.md#pre-login-wi-fi).
Both enhanced color formats were published. The touchscreen client
and 400 ms typing guard were present. No frame or input test this boot.

Both HS06 registry labels matched, with configuration 1 and HCI and
audio interfaces present. Apple selected USB but BlueTool timed out.
A temporary firmware-update opt-out let the Apple boot and init scripts
finish. The next vendor-specific version read failed (status 718),
followed by HCI initialization failure (reason 108) and repeated service
launches. The opt-out was removed and the cached service restarted.
No further launches occurred in the subsequent 45-second check.
**Do not automate that experiment.** Strict Apple verification passed
and Bluetooth remained **off**. During the first boot minute macOS
reported AWDL creation failed for lack of a capability. No AirDrop,
Universal Clipboard or Instant Hotspot success follows from a Wi-Fi join.

Port changes only the [codeless HS06 match](../tools/surface_bluetooth.py).
It preserves the physical Marvell device, the host vendor ID, product ID
and USB names. The reciprocal legacy registry view alone gets a CSR
compatibility vendor ID (0x0a12) to test generic USB transport selection.
This is not a CSR chip, a firmware substitution, a controller command or
evidence that macOS accepts this path. Require both registry views, the
real internal location and matching configuration. Do not use the alias
for firmware selection. No change to normal EFI or security policy.

Seven synthetic firmware cases passed. The Kingston shortcut, all 392
Port files, earlier entries, rollback helpers and 1,042 recovery files
passed readback. For the later physical Port result, see [Host](#host).

The GTX was present at 8 GT/s x4 with board-audit policy. The login
observer hit its kmutil timeout. A missing observation is not evidence
of an older driver. Only the second read of the loaded extension list
gets a longer timeout after this exact failure. No login evidence is
reconstructed. No GPU request, compute, IR capture or peer startup is
automatic. The [Start stall](#start) remains unresolved.

For this Surface only: save work, shut down fully, leave the Kingston,
base, charger and independent network adapter attached. Hold Volume Down
at power-on, press `c` in GRUB, enter `configfile /port.cfg`, select macOS
and sign in. No extra hotkey. Leave Camera closed. On regression, shut
down and use `configfile /twin.cfg` for the previous USB profile.

Maintainer: verify with `python3 -B tools/stage_combo.py check --port`.
After startup, run `./orchard startup`, then `./orchard bluetooth --health`.
Only after a clean result, check `./orchard bluetooth --controller` for
`port`, `legacy-compatible`, both interfaces and power on. Verify service
stability, audio, Wi-Fi traffic and each camera separately. Stop on a
display change, repeated service launches or an integrity error.

## Twin

**December 28, 2026, Kingston only.** Combo booted successfully from the
repaired drive. The Marvell station joined on channel 36 and returned 200
on an interface-bound HTTPS request. The independent route stayed primary.
The first observed Orchard power-on request came about 109 seconds after
boot. The [new system job](DAILY-USE.md#pre-login-wi-fi) was installed
after this measurement. Earlier power and automatic join remain untested.

On Combo both interfaces of the internal Bluetooth controller appeared
without an auxiliary USB opener. Apple selected USB and passed strict file
verification, but BlueTool timed out. A power-on request and a separate
temporary firmware-boot opt-out did not bring up Bluetooth. The temporary
file was removed. Do not install a service restart loop.

The host and legacy USB entries reference each other by registry ID, but
only the host reported the HCI label. A live legacy name request was
refused with unchanged readback. Twin uses a second codeless match for
the same built-in Marvell device via AppleUSBMergeNub. It preserves the
real USB vendor, device and revision IDs, original product descriptor,
HS06 composite setup and all executables. Only the Bluetooth plist
differs from Combo. This is a hypothesis about selection, **not** proof
of a working controller. Seven synthetic firmware cases passed. The new
shortcut and all 392 profile files, the previous boot entries and the
1,042 recovery files were verified by readback on the paired volumes.

For this Surface only, follow the Combo shutdown procedure below, but run
`configfile /twin.cfg`. No second key or firmware reader. The unchanged
`configfile /combo.cfg` is the fallback. Verify the host marker in
`./orchard startup`, then run `./orchard bluetooth --health` before
`./orchard bluetooth --controller`. The legacy label must be `matched`,
both interfaces present and power on. Hardware testing still needs an
attended, stable desktop and independently verified recovery. The local
maintainer check is `python3 -B tools/stage_combo.py check --twin`.

Combo advertised both color formats and the locked IR format. Touch had
one client and the 400 ms typing guard was present. The first-minute
AirDrop event reported missing capability. The joined station passed
`./orchard peer-start` without submitting a request; no AWDL port or
clipboard transfer was confirmed. The GP106 PCIe link was present at
8 GT/s x4 and the observer was ready, but no GTX transaction was issued.
Twin leaves peer, IR and GTX activation manual.

## Combo

**December 28, 2026, USB only.** The plain startup job stopped at
configuration before transferring firmware. The built-in Wi-Fi interface
and Bluetooth USB device were both absent. The independent network route
remained available. Apple's Bluetooth service failed strict verification.
No repeat request, system file replacement or internal EFI edit was made.
Both color camera formats were advertised; this was not a frame test.

On Start, Wi-Fi passed traffic but HS06 needed manual configuration to
publish both interfaces. The Marvell device reports wireless class
`0xe0`. Combo adds an AppleUSBHostCompositeDevice match for that specific
built-in device, revision, location and class tuple. It does not claim
the HCI or audio interfaces. Only the codeless OrchardBluetooth plist
differs from Start. The diagnostic uses the HS06 marker to distinguish
the two profiles, not the shared driver UUIDs. A missing marker or
missing interface cannot qualify Combo for a live check.

The original private workspace used [stage_combo.py](../tools/stage_combo.py)
to prepare and publish the extra entry. Seven virtual firmware cases passed.
The shortcut, all 392 files, fallback entries, rollback helpers and 1,042
recovery files passed readback. The Finder launcher and local peer, IR and
GPU status helpers passed file checks. Neither the VM nor a USB readback
demonstrates that the Surface can boot the repaired drive.

1. On this Surface only, save work and shut down fully with AC, keyboard
   base, independent network adapter and Kingston attached. Hold Volume
   Down at power-on. In GRUB press `c`, enter `configfile /combo.cfg`,
   then choose macOS and sign in promptly. No second hotkey. Leave Camera
   closed. To return to plain boot, power off and remove the Kingston.
2. Check `./orchard startup`, `./orchard cameras` and
   `./orchard bluetooth --health`. Only after a clean result, check
   `./orchard bluetooth --controller` for the marker, both interfaces
   and real power. Test audio independently. Check `./orchard wifi-link --https`
   for traffic on the built-in port, not just a working default route.
3. Check `./orchard continuity --events` and the non-requesting
   `./orchard gpu-state`. Stop on a missing prerequisite, integrity
   failure or display change. Do not repeat the stalled Start preflight.
   No peer request, sensor capture or GTX request runs automatically.
   This retains the fenced status driver, not the new power visit object.

## Start

**Physical result and hold, December 27.** The new gate matched. Native
Wi-Fi joined automatically on channel 36 with one selection, one driver
connection and no reported join faults. An HTTPS check bound to the
Marvell interface returned 200 while the independent route stayed primary.
The two enhanced color formats, touch client and 400 ms typing guard
were present. Bluetooth did not power up. No IR capture was attempted.

The owner reported a stall during the peer preflight. No peer confirmation
was sent, no new progress file was found and no GTX request was made.
There is no new AWDL, AirDrop, clipboard, GTX compute or CUDA result.
The [Kingston repair](references/STALLS.md#kingston-repair) passed filesystem
and payload checks on December 28, not a physical boot. The procedure
below remains historical: the stall is unexplained and Bluetooth
integrity is a separate blocker.

**December 27, 24G720.** The reported HCI boot loaded the Mesh/HCI
station, passive camera and fenced GTX binaries. The station stopped at
`startup-blocked` with `automatic-pending`, before the mapping check.
There was no published Wi-Fi port, Bluetooth USB device or AWDL pair.
The Apple Bluetooth service verified. The earlier profile report of
`plus.cfg` was incorrect: it inferred a profile from the camera when
the radio had not published its roles. The new diagnostic reports the
loaded family without granting a peer or GPU request. When the USB device
is absent we cannot distinguish the two codeless variants at runtime.

The battery manager logged startup about 21 seconds after system boot.
The old gate delayed 4.5 seconds from its own start, then waited up to
five seconds for AC. Its actual start time and exact failing predicate
were not recorded. Slow AC detection is a hypothesis, not a diagnosis.
The [Start gate](../radio/fusion/IndependentGate.inc) retains the initial
delay, then samples for up to 120 intervals of 250 ms before claiming
the device. It requires two consecutive AC samples, retains the existing
single claim and mapper checks, and reports the failing stage. No retry
after starting the mapping or firmware. A failed automatic gate cannot
be reset with the menu switch.

The only change in the 392-file HCI tree is the Marvell executable.
It also includes the [peer child identity check](NATIVE-WIFI.md#desktop-peer-startup).
The HS06 rule, color cameras on demand, separate passive IR approval,
400 ms typing guard, and [fenced GTX status driver](NVIDIA-RESEARCH.md#single-open-power-visit)
are unchanged. The new single-open GPU object is **not** this driver.
No automatic GPU command, peer activation or sensor exposure.

Maintainer procedure for the original private workspace:

1. Use the [combined build](#combined-rehearsal) with `--child-id`.
   Build twice with the two sanitizer modes. The menu and requests
   must match the new binary, not Mesh. The GRUB fixture takes
   `--start`; seven synthetic cases passed without changing the stored
   synthetic boot arguments. This does not test the Surface.
2. Run `python3 -B tools/stage_start.py prepare --radios "$R1" "$R2"`
   with the two output directories. `menu` stages the signed menu for
   next login, preserving the previous version. Neither operation
   modifies the recovery drive or restarts the running service.
3. Only after reviewing the inputs, `python3 -B tools/stage_start.py publish`
   adds an entry once to the paired Kingston and checks it by readback.
   `python3 -B tools/stage_start.py check` repeats verification without
   publishing. Do not select a shortcut after any failure.
4. After verification, shut down completely. Keep AC, the keyboard
   base, Kingston and separate adapter attached. Hold Volume Down at
   power-on. At GRUB press `c`, enter `configfile /start.cfg`, then
   select macOS. No second hotkey. Sign in promptly with Camera closed.
   Clean is the maintenance fallback, not a guaranteed wireless connection.
5. Check `./orchard startup`, then Bluetooth health and controller,
   Marvell-bound HTTPS and `./orchard continuity --events`. Stop for
   a blackout, integrity error or failed startup. Discovery is not an
   AirDrop receipt. Verify receiving a file and pasting a new text
   sample on each device separately.

## HCI

**December 27, 24G720, optional Kingston trial.** The [Mesh result](references/STALLS.md#mesh-and-plain-restart)
isolated two different Bluetooth startup failures. The optional HCI variant
tests the internal controller label on HS06 without the plugin that was
present during the signature failures. It is not the old One T configuration.
One T reached device open but later failed initialization. Matching a USB
name does not demonstrate transport, power or audio.

The 392-file tree changes only the OpenCore plist and adds a codeless
personality for the recorded internal Marvell function. No other port,
USB device ID, camera, station or GPU executable changes. Mesh and HCI
report the **same driver family**. Check the active USB match with
`./orchard bluetooth --controller` after a successful integrity check.
A selected match proves only that the property rule applied.

The private build passed the OpenCore comparison, and
`tools/check_mapper_vm.py --hci` passed seven synthetic GRUB/firmware
cases with the stored test arguments unchanged. This does not boot macOS.
The first preparation was interrupted by a reported blackout before
publication. On the next Clean boot, the older one-shot helper hit a
[readiness deadline](NATIVE-WIFI.md#station-readiness). No hardware
request was repeated. The subsequent Kingston publication verified
all 392 HCI files, the shortcut, and 1,042 recovery files. This is
media verification, not a physical HCI boot or a blackout fix.

| Boot | Radio path | Camera and input | GTX, peer Wi-Fi and IR |
| --- | --- | --- | --- |
| Internal, plain | Normal binding-12 helper on AC; Bluetooth plugin still has a verification issue | Color on demand, touch at login, stock Type Cover | Not enabled |
| Clean | USB binding-12 helper on AC with independent en1; waits for login after an interrupted early attempt | Color on demand, touch at login, 400 ms typing guard | Not enabled |
| HCI | Mesh binding-18 driver on AC; no second upload from the binding-12 helper. Only the internal Marvell USB device gets the HCI match. | Color on demand, touch at login, 400 ms typing guard | Separate attended status, peer and passive sensor requests; not CUDA, an AirDrop transfer or an IR video stream |

The normal and USB binding-12 helpers have independent backups. Installing
them cannot change the current boot's exit status. HCI staging alone can
use the verified replacement pair after the specific recorded Clean stop;
live requests still require the normal job check. No Bluetooth firmware
exception, plist preference or new service is installed by HCI.

With the original workspace and independently verified recovery volumes,
the maintainer procedure is:

1. Use the verified Clean entry for maintenance. Check
   `./orchard bluetooth --health` first. Stop on signature failures,
   page-in errors or panel instability.
2. Review `python3 -B tools/stage_mesh.py prepare --hci`. The existing
   Mesh fallback, helper set, signature and recovery checks must pass
   before publication. A failed live `./orchard startup` remains a
   failed live result regardless of any next-boot verification.
3. Only after review, `python3 -B tools/stage_mesh.py publish --hci`
   adds a separate entry and checks it by readback. Use `check --hci`
   to repeat that check if the media has been disconnected since.
   Neither command selects the entry or changes normal boot.
4. Only after verified readback, shut down with the base, AC, Kingston
   and independent adapter connected. Hold Volume Down while powering on,
   press `c` in GRUB, enter `configfile /hci.cfg` and select macOS. No
   second hotkey. Sign in with Camera closed.
5. On an attended boot, recheck integrity, USB match, controller power,
   service lifetime, station traffic and audio separately. Stop on any
   blackout. No automatic firmware exception, HCI command or service
   restart is installed. Clean remains the maintenance fallback.
   `./orchard continuity --events` separates Bluetooth startup observations
   from advertising and the AWDL interface. Neither is a receipt for a
   file or pasted text. The diagnostic does not read the clipboard.

## Mesh

**Historical setup. A blackout was reported on this boot; see the
[physical results](references/STALLS.md#mesh-and-plain-restart) before
considering another test.** The
[Clean result](references/STALLS.md#clean-result) separated the integrity
failure from Bluetooth power. Mesh keeps BlueToolFixup unselected. The
OpenCore profile requests the USB transport at boot instead of trying
to change a running service. It uses the existing volatile variable driver,
no variable deletions, no saved variable imports and no flash writes.
The argument is a build-specific experiment, not a universal macOS setting.
The previous internal and USB entries are not replaced.

The 391-file manifest differs from Relay only in the configuration,
Marvell executable and fenced GTX executable. Wi-Fi startup on AC,
the USB Bluetooth firmware path, color cameras on demand, touchscreen
login and typing protection do not require a GTX or peer request.
The login observer and menu recognize the new station. The menu update
keeps its previous file for rollback. No photo, peer activation or GTX
request is scheduled at login.

On the original private checkout, the maintainer checks the paired
recovery volumes and the [combined build kit](#combined-rehearsal).
`python3 -B tools/stage_mesh.py prepare` assembles the private profile.
`menu` stages the verified next-login menu, `publish` adds the Kingston
entry once and `check` repeats readback. Seven synthetic GRUB boots
with `tools/check_mapper_vm.py --mesh` verified the shortcut and variable
policy, not the OS, Bluetooth choice or physical devices.

1. Only after a passing `./orchard check-defaults --usb "$KINGSTON" --mesh`,
   save work, shut down and keep the keyboard base, AC, Kingston and
   independent en1 attached. Hold Volume Down on power-on. At GRUB press
   `c`, enter `configfile /mesh.cfg`, then choose macOS. No second hotkey.
   Sign in promptly and keep Camera closed.
2. Check `./orchard bluetooth --health`, `./orchard bluetooth --controller`,
   `./orchard startup`, `./orchard wifi-link --https` and
   `./orchard continuity --events`. Check that only the expected USB
   transport override was selected, BlueToolFixup stayed absent and
   Bluetooth power is actually on. Do not publish private boot arguments.
3. Check the recovery pair again. The attended procedures below use
   matching Mesh clients. The peer request requires the guarded station;
   a successful local bind is not a transfer. Verify file receipt and
   cross-device paste separately. Passive IR still requires local approval.
   GTX status is not a CUDA kernel or an NVIDIA management API.
4. Stop on a failed integrity check, a blackout, a freeze or an interrupted
   request. To return to the last verified clean-signature station, use
   `configfile /clean.cfg` (Bluetooth was off). The previously working
   ordinary boot remains available with its unresolved integrity risk.

## Relay

**Historical. Do not boot Relay.** Recovery media was rechecked
after separating the two Ubuntu mounts, but Apple's Bluetooth service
still fails verification after First Aid. The [combined rehearsal](#combined-rehearsal)
does not add a GRUB entry, enable a new driver or clear this stop.

**Paused December 26.** A Relay boot and blackout were reported. The
subsequent live desktop was plain macOS. All 391 Relay files on the
Kingston still matched, including 389 shared with Steady. The internal
Ubuntu volume was writable, so the recovery pair was not requalified.
No volumes were remounted or edited. Resolve the
[system integrity failure](references/STALLS.md#bluetooth-system-file)
before using the historical instructions below. Relay preflight and
attended peer, infrared and GPU checks now require a clean result.

**December 22, 2026. Original Surface Book 2, macOS 24G720.** This
optional trial changes only the Marvell and GTX executables in the
previous 391-file profile. On AC, Wi-Fi startup and Bluetooth firmware
do not wait for a peer or GTX check. The signed-in menu recognizes the
new radio. Color cameras remain on demand. Touch starts at login and
the USB Type Cover retains its 400 ms typing guard. Do not repeat the
[Steady request](references/STALLS.md#steady-desktop).

1. On plain macOS run `./orchard recovery-mounts` to identify the writable
   Kingston. Set `KINGSTON` to that mount path. Require
   `./orchard check-defaults --usb "$KINGSTON" --relay` to pass.
2. Save work and shut down normally. Leave base, charger, independent
   en1 connection and Kingston attached. Hold Volume Down while powering
   on. Press `c` in GRUB and enter `configfile /relay.cfg`. Press Return.
   **No second hotkey.** Choose macOS at the five-second picker, sign
   in promptly and leave Camera closed. To return to daily use, shut
   down, unplug the Kingston and power on normally.
3. Check `./orchard startup`, `./orchard wifi-link`, `./orchard bluetooth --controller`,
   `./orchard cameras`, `./orchard typing` and the
   [recovery pair](#separating-ubuntu-mounts). Recheck mount paths
   after every restart. Advertised formats do not prove live images.

Each test is optional and attended. Require a visible physical panel,
work saved, both camera lights off, AC, independent adapter and an
unlocked console. Never test during a call. Stop on a freeze, blackout,
power change, unexpected light, interrupted check or unconfirmed
release. Never repeat an interrupted request on that boot.

* [GTX status](NVIDIA-RESEARCH.md#controller-status): `./orchard gpu-state`
  reads only a cached result. With local authorization the attended
  `./orchard gpu-state --observe --usb "$KINGSTON"` takes one observation.
  No ROM or EFI cache read, firmware upload or computation.
* [Infrared](CAMERA.md#independent-passive-infrared):
  `./orchard infrared --local-still` needs local consent and a click
  in the signed viewer. No automatic photo. Close Camera afterward.
* [Peer startup](NATIVE-WIFI.md#desktop-peer-startup) is last. Check
  `./orchard peer-start` first. Only a fresh, verified station with a
  supported primary can proceed to the [desktop procedure](#desktop-procedure).
  Finder visibility does not confirm file or clipboard delivery.

### Desktop confirmations

The original commands remain available for a qualified Relay boot only.
For local buttons instead of typing confirmation words, build with the
15.2 SDK: `python3 -B tools/device_dialogs.py`. This checks two independent
builds against their pins and verifies the original Relay peer client.
It creates only private local build products. The separate IR helpers
use the [camera toolchain](CAMERA.md#independent-passive-infrared).

Only after the hardware and system checks pass, the attended operator
can add `--local` to the explicit `gpu-state --observe --usb MOUNT` or
`peer-start --start --usb MOUNT` command. The operator still needs a
local foreground terminal and administrator authorization. The person
at the Surface uses the on-screen buttons. An unrecognized helper,
locked or changed desktop, timeout, Cancel or Return is not consent.
The GTX dialog runs before taking a persistent claim. The peer dialog
is inside the recorded one-shot request with the original deadline.
There is no automatic fallback to text input or a second attempt.
These flags do not apply to status checks or to other profiles.

### Reproduce Relay

Build both [Run inputs](#reproduce-run) with
`--home-receipts --single-visit --steady --relay`. Keep the sanitizer
builds separate. Run `bash scripts/build_gp106.sh power-state` twice
and use the output directories for GPU1 and GPU2. With the 15.2 SDK
and original private profile set:

```sh
for dir in "$RADIO1" "$RADIO2"; do
  xcrun clang -fobjc-arc -Wall -Wextra -Werror -O2 -Wl,-reproducible \
    -DORCHARD_PEER_LATE -DORCHARD_PEER_STEADY -DORCHARD_PEER_RELAY \
    '-DORCHARD_DESKTOP_UUID="700E9EF6-01B2-3AA3-A767-3E074272B199"' \
    -framework Foundation -framework CoreGraphics -framework SystemConfiguration \
    -framework IOKit radio/peer/request_policy.m -o "$dir/request-peer"
done
python3 -B tools/stage_wireless.py --relay prepare "$RADIO1" "$RADIO2" --gpu "$GPU1" "$GPU2"
python3 -B tools/stage_wireless.py --relay review
```

Both builds matched, with 1,084 radio and 325 GPU imports. The unchanged
camera resolves 383 Apple and three serial imports. `tools/check_mapper_vm.py`
with `--grub-dir "$UBUNTU_BOOT" --relay` passed seven synthetic boots,
including return to the control and unchanged stored boot arguments.
It did not exercise macOS or physical devices. On the verified original
machine only, `--relay publish` adds the missing shortcut and profile.
Use `--relay check` for readback.

**December 22, USB verification:** publication and a separate readback
both matched 391 files. Of these, 389 match Steady byte for byte. The
recovery pair matched 1,042 files and the rollback helpers. The installed
Wi-Fi menu, normal radio and camera jobs, touch agent and independent
trial helpers passed the startup audit. The internal EFI was not mounted
or modified for this update. These checks do not establish a physical
Relay boot, a successful bind, AirDrop receipt or CUDA operation.

### Bind guard

**December 26, host only.** Append `--bind-guard` to the two Relay
`tools/build_peer_device.py` build commands, one with
`--thread-sanitizer` and one without it. Stop at the private
`station-bind-guard.*` outputs. Do **not** use the Relay helper, staging
or publication commands for this variant. The profile pins are unchanged.

The [binding checks](NATIVE-WIFI.md#desktop-peer-startup) ran under
ASan/UBSan and TSan. Both builds produced identical kext bundles with
1,084 imports, nine matching class sizes and 340 BSD interface slots.
The builder now distinguishes the linked worker and gate callback
signatures from Relay's, even though the property name is shared.
Both real binaries rejected the opposite signature policy. The build
does not change the installed plain-boot radio, USB files or startup jobs.
It has not been loaded or tested with Apple devices.

### Guarded station with hotspot support

**December 26, host only.** For the combined experiment append both
`--bind-guard --hotspot` to the Relay device build commands above.
Stop at `station-hotspot-guard.*`. This is a separate private artifact,
not Relay, an installed Wi-Fi update or a boot selection. The work
preserves the independent station startup and requires both the guarded
peer worker and [strict advertisement parser](NATIVE-WIFI.md#hotspot-compatibility).
It does not change the iPhone Bluetooth wake request.

ASan/UBSan and TSan host runs produced byte-identical driver bundles.
Both contained the expected worker, gate and parser. Comparisons with
the original Relay and guard-only binaries rejected all 12 mismatched
combinations. The 10 compiler dependency reports used the three reviewed
hotspot headers, byte-identical to the separate station test. Both runs
withdrew the attachment once in each of 15 interrupted binds. These
are host checks, not an AWDL data path, file delivery or a successful
Universal Clipboard paste.

**December 26 follow-up.** Rebuilding the combined variant with the
[split bind turn](NATIVE-WIFI.md#desktop-peer-startup) again produced
byte-identical bundles from the two builds. The link checks now require
the actual handoff method. Across those two builds, two earlier combined
builds, one earlier guard-only build and Relay, only the two new combined
images and original Relay passed their respective policies. All other
21 image/option pairs were refused. These are private build outputs.
No new CFG, changed USB payload or active driver.

The unguarded build reproduced the original Relay driver bundle byte
for byte. Readback of the Kingston matched Work and Relay. An in-memory
comparison substituting the new executable kept 390 of 391 entries
unchanged, including the automatic startup properties and other drivers.
The imports matched; the existing profile policy rejected the different
image as required. No test profile was created or authorized.

### Combined rehearsal

**December 27, private builds only.** To the guarded station build
above add `--late-notice --tx-yield`. Build once with ASan/UBSan and
again with `--thread-sanitizer`. Keep both separate `station-tx-yield.*`
directories. For the GPU, build `bash scripts/build_gp106.sh power-fenced`
twice. On the original checkout with the matching private Relay tree:

```sh
python3 -B tools/rehearse_station.py --radios "$RADIO1" "$RADIO2" --gpus "$GPU1" "$GPU2"
```

The [rehearsal](../tools/rehearse_station.py) checks the full original
manifest and builds an ephemeral projection of 391 files, 389 unchanged.
Only the radio and GPU executables differ. The test requires the original
personalities, automatic station marker, independent camera and Type
Cover, unchanged OpenCore diagnostics and matching Apple dependencies.
The new radio has a separate UUID. The [menu](../menu/AutoJoin.swift)
checks it with and without the camera and GPU and rejects a conflicting
mapper, wrong OS or changed identity. The Apple power, AirPods and join
policy tests do not pair or connect. Apple owns saved joins on native
stations; the legacy Keychain worker is not the native join path.

After the [withdrawal fix](NATIVE-WIFI.md#desktop-peer-startup), both
Wi-Fi builds matched, including 1,084 imports and 11 station events.
The two power-fenced GTX builds matched the expected 325 boot imports.
The temporary menu and request clients now target only the revised
candidate in place of the earlier private build. The Terminal and button
clients were each compiled twice, not run. Nothing from this
directory is copied to USB or EFI. The installed login menu, live
driver policies and the original Relay digests do not accept this
experimental pair. [Queue and availability tests](NATIVE-WIFI.md#reference-comparisons)
are not proof of Apple service binding, AirDrop receipt or Universal
Clipboard paste.

To retain the exact reviewed inputs, append `--prepare` to the rehearsal
command. On this Mac, `python3 -B tools/rehearse_station.py --check`
then verifies the saved files against the unchanged private Relay
reference without rebuilding. The nine private files are the original
OpenCore configuration, both candidate bundles, the Wi-Fi menu, two
peer requests and the GTX status helper. A missing, linked, modified
or extra file fails verification. An existing kit is never replaced.

The kit is **not a boot entry**. There is no loader or GRUB shortcut in
the kit. Keep the kit and user tools out of Git and off the Kingston.
The [Mesh builder](../tools/stage_mesh.py) selects only the two reviewed
kernel executables for a separate pinned USB profile. The GPU bundle is
the fenced status build, not the separate single-open service, a
CUDA runtime or a compute test. Do not bypass the
[system integrity hold](references/STALLS.md#after-maintenance).

## Steady

**Historical only. Do not repeat the Steady peer request.** The
[December 22 stall](references/STALLS.md#steady-desktop) followed
publication of the network service, without a confirmed pair.

**Physical boot, December 22, 2026.** The Surface started the native
station on AC, joined channel 36 and returned HTTP 200 through the
Marvell port with the independent route unchanged. The controller was
powered, Camera 13 registered all three sources, and the USB Type Cover
reported its 400 ms guard. No PCI or peer command was needed for startup.
After separating the overlapping mounts, all 1,042 recovery files passed.
The USB slot was empty of ROM data. The attended GTX helper verified
identity, host memory release and the cold marker, then returned two
matching 576 KiB reads and confirmed PCI release. Keep the file private;
use offline review, not a second read. This is not GPU execution.

The OV7251 reached standby and verified vertical bars. The unused
30-second approval expired. A subsequent color preview removed the
deadline and the driver reported both streams stopped. The peer tool
recognizes this closed state only on the same Steady or Relay camera. An
elapsed timer alone, an open client, an unresolved status or a failed
color shutdown still blocks the trial. This never rearms infrared or
allows another board read.

The archived `--steady` preflight verifies files only. Use [Relay](#relay)
for current work. The earlier driver split preparation, attachment and
publication across worker turns but still waited on the Wi-Fi gate during
network attachment. The progress record cannot show whether this caused
the stall.

### Reproduce Steady

Use both [Run build inputs](#reproduce-run), adding
`--home-receipts --single-visit --steady`. Use `-DORCHARD_PEER_STEADY`
in the request helper in addition to the late flag and set
`ORCHARD_DESKTOP_UUID` to `E6619B61-90E2-39C2-94D1-31B42A53075A`.
Place the matching helper in both build directories, outside the kext.
Use `--steady` instead of `--run` for `tools/stage_wireless.py` preparation,
review, additive publication and readback. Check the menu at next login.
The [VM](../tools/check_mapper_vm.py) with
`--grub-dir "$UBUNTU_BOOT" --steady` passed seven synthetic boots and
retained the original synthetic boot record. This does not boot macOS,
exercise physical PCI or confirm a driver on the Surface.

**December 21, before the first Steady boot:** address/undefined-behavior
and thread-sanitizer rehearsals passed. Both private links produced the
same driver and 1,084 imported symbols. The new GTX helper matched
across two builds; the GTX driver matched the prior 328-import image.
On the Kingston, 390 of 391 files match Visit exactly. Only the Marvell
executable differs. The additive deployment checked all prior entries;
the separate readback and full preflight matched all 391 files, 1,042
recovery files, the signed menu, camera pair, peer and infrared helpers,
and the board reader. The optional cache still contained no ROM.
No live Steady request or transfer is established by these checks.

After Camera 13 activation, and again after the subsequent plain-boot
watchdog restart, the full preflight passed. On the latter boot an orphaned
FAT mount persisted after the Kingston reappeared at another path. The
live devices matched the existing private pairing record. The obsolete
mount released normally; the internal Ubuntu copy was remounted read-only.
No forced unmount, loader rewrite or change to the default entry.

## Visit

**Archived. Two desktop stalls. Do not boot for another peer test.**

**Original Surface and 24G720 only.** The direct Visit trial keeps the
five-second macOS picker. No optional preboot reader, A/T choice or
automatic hardware test. Of Run's 391 files, 390 are identical, including
the config, GTX reader, camera and typing guard. Only the Marvell executable
changes. It combines the [station timestamp check](NATIVE-WIFI.md#station-timestamps-during-discovery)
with a [short-window rule](NATIVE-WIFI.md#short-visits-on-a-single-primary).
The login observer, menu, media verification and peer helper check the new
radio UUID. Run and Visit cannot use one another's peer helper.

The same AC path starts the station and supports Bluetooth without waiting
for a GTX or AirDrop result. Cameras remain available on demand, never
capturing at login. Keep the keyboard base, charger, independent adapter
and recovery media attached. Follow the [Run precautions](#run).
Visit now accepts read-only inspection only in the peer tool. See
[Relay](#relay) for the current preflight and separate tests.

Each explicit trial is separate. Check the desktop peer once, then
the Apple interface and Bluetooth, before trying the [file round trip](DAILY-USE.md#check-receipt-on-an-ipad-or-iphone).
Start with Mac to iPad. A returned item is checked independently of the
sharing panel. A failed transfer does not authorize another peer start.
The [optional clipboard check](DAILY-USE.md#check-receipt-on-an-ipad-or-iphone)
uses a separate word and local consent. It does not use the AirDrop
file, issue a radio request or depend on a completed transfer.
The [GTX board copy](NVIDIA-RESEARCH.md#peer-board-copies) does not
execute the GPU. The [passive infrared still](CAMERA.md#independent-passive-infrared)
requires a locally observed indicator and consent. Stop after any loss
of video, camera release failure, interrupted request or power change.

### Reproduce Visit

Append `--home-receipts --single-visit` to both [Run builds](#reproduce-run).
In the helper command set `ORCHARD_DESKTOP_UUID` to
`4593175E-B4B1-352A-AD7B-4B422F1434B3`. Use `--visit` instead of
`--run` for preparation, review, additive USB publication and readback.
Build and check the updated menu before staging it for next login.
Keep Run intact. An unknown profile or a missing paired helper is a stop.

December 21: two radio builds with separate sanitizer checks matched
byte for byte, including all 1,084 imports. The private tree and
the GTX and camera imports passed review. The [VM](../tools/check_mapper_vm.py)
with `--grub-dir "$UBUNTU_BOOT" --visit` passed seven synthetic boots
and preserved the test variable record. Readback on the Kingston
confirmed all 391 files and 1,042 recovery files. The signed menu,
AirDrop launcher, desktop request, local IR dialogs and board reader
passed preflight from plain boot. The USB slot held no cached ROM.
All 731 host regression tests passed, including cancellation at the IR
prompts. None of this proves a physical Visit boot, clock measurement,
Apple transfer, infrared preview or CUDA result.

## Run

**Original 15-inch Surface Book 2 on 24G720 only. Not a generic EFI.**
Run keeps the 5-second OpenCore picker and the same configuration as Ready.
Of Ready's 392 files, 389 match, the Marvell and GTX executables differ,
and the optional EFI application is absent. The only GRUB action is
chainloading `/SB2/run/OpenCore.efi`. No cache check or second selection.

**December 21, hardware result:** Run reached the macOS desktop. The
Marvell station was associated on 36 with IPv4; the independent adapter
remained primary. Bluetooth was powered, the RGB provider was available
on demand, touch and the 400 ms typing guard were running. The Microsoft
GTX was present at Gen 3 x4, not executing CUDA. The passive IR path was
idle. AirDrop and Handoff services were present, but no `awdl0`.

The [subsequent stall](references/STALLS.md#run-desktop) is unresolved.
Do not loop the peer startup or take a peer request as a prerequisite
for a board read. These are separate tests. Use plain macOS for daily work.

**Archived. Do not repeat the Run peer request.** The Run and Visit
preflights can still verify archived files, not authorize a new test.

## Desktop procedure

Only for the [verified Relay boot](#relay). Earlier desktop profiles
remain available for historical comparison, not live peer requests.

1. Check `./orchard startup` and `./orchard wifi-link`. The independent
   station, Bluetooth, cameras on demand, touch agent and typing guard
   need no peer, GPU or IR command. Keep Camera closed during diagnostics.
2. Run `./orchard recovery-mounts` again after login. This command only
   reads the two original devices. It checks their actual mount identities
   and the backup, not just the spelling of `Ubuntu` and `ubuntu`. If one
   volume hides the other, **do not** force an unmount, start a hardware
   test or assume the USB is verified. Restore separate mounts with the
   internal recovery volume read-only before continuing. See
   [separating Ubuntu mounts](#separating-ubuntu-mounts).
3. On AC with work saved, screen visible, camera lights off and the
   separate en1 link primary, run `./orchard peer-start` for a read-only
   check. After joining on a supported primary and checking recovery,
   use a foreground local Terminal for **one** request:

```sh
sudo -v
./orchard peer-start --start --usb "$KINGSTON" --finder
./orchard airdrop
./orchard continuity --events
./orchard continuity --handoff
```

Confirm `PEER` only if still present. This can stall the machine.
The optional `--finder` opens Apple's AirDrop view once, after the
local port pair is stable. Omit it to leave Finder alone. **Do not
run both variants.** No file or recipient is selected for you.
The [driver](NATIVE-WIFI.md#desktop-peer-startup) consumes one short
request, **not** a standing authorization. Opening the AirDrop pane in
Finder, seeing the other device and receiving a test file are different
results. Check the [two directions and paste](DAILY-USE.md#continuity).
No clipboard or radio settings change is made by the checks above.

Run the [GTX status check](NVIDIA-RESEARCH.md#controller-status) and
[guided passive infrared test](CAMERA.md#independent-passive-infrared)
separately. Each needs its own live checks and a local operator.
Stop after a blackout, unexpected indicator, power loss or interrupted
driver request. Do not infer success from the menu, a saved report or
the presence of a driver. Never flash or run a diagnostic board copy.

### Before leaving plain macOS

With both original volumes separately mounted, add `--relay` to the daily
USB check. It verifies the profile, recovery pair, local observer,
desktop helper, signed AirDrop launcher, passive IR helpers and status-only
GTX helper. There is no USB ROM slot dependency. The older files are
verified as an archive only. This check does not open a camera, request
a peer, change a mount or touch the GPU.

The original Run preflight passed on the Surface on December 21, with
no RAM cache and the pinned board reader available. This does not verify
the next firmware boot, radio channel, camera output or cross-device
transfer. A failure here does not turn off any daily device. The plain
`./orchard check-defaults` command needs neither USB nor test helpers.

### Separating Ubuntu mounts

**December 21, original Surface only.** Ordinary startup passed the
read-only internal EFI check with stock Type Cover, native station,
Bluetooth support, both color cameras and a five-second picker. Internal
EFI was unmounted again. On the Kingston, publication and an independent
readback matched all 391 Run files. The first independent check timed out
on a disk identity query; it did not rewrite anything. All 1,042 recovery
files, rollback helpers, earlier menus and automatic entries verified.
This readback preceded the desktop test above.

On this machine the FAT stick and the installed ExtFS volume sometimes
mount as `ubuntu` and `Ubuntu`. Both names can then resolve to the **same**
device even with the earlier mount rule in place. An ordinary unmount of
the visible volume can release both. This was observed with Spotlight
holding the two volumes. Never rely on capitalization or a disk number.

- `./orchard recovery-mounts` only checks. Use it first. An exit of 77
  is not clearance for a driver test.
- `./orchard recovery-mounts --remember` was run once, after separating
  the original pair and verifying the backup. It pins a digest of the USB
  hardware fingerprint and both volume IDs under the private checkout.
  It never replaces an existing record. Do not publish the record.
- Only on that same computer, if one mount hides the other or internal
  Ubuntu mounted writable, close files on both volumes. In a foreground
  Terminal, run `sudo -v` and then `./orchard recovery-mounts --separate`.
  Read the prompt. The command tries ordinary unmounts, never force.
  Only a confirmed Spotlight hold permits a brief indexing service restart
  and one retry. An unrelated holder, unexpected mount or replacement
  drive stops the repair. It does not change indexing settings, fstab,
  boot selection, EFI or NVRAM. It does not run at login.
- Recheck the printed result. Use the current Kingston mount for
  `$KINGSTON`, not a remembered path. Require distinct writable USB and
  read-only internal mounts and a complete verification. Do not proceed
  on a failed remount or missing disk.

On December 29 the mounts overlapped again. A 250 ms delay was too
short for the original Spotlight processes to drain. After a confirmed
Spotlight dissent, the repair now waits up to five seconds for **both
original processes** to exit. It checks the media service IDs again;
a matching BSD number alone cannot identify a reinserted disk. Only
the visible, verified removable FAT volume can use an ordinary BSD
unmount for the retry. A busy volume stays mounted. Internal unmounts
still go through Disk Utility's command-line tool. The service restart
is checked even on failure.

The live repair separated the two mounts without force. All 1,042
recovery files and the two default boot paths passed readback with the
internal Linux volume read-only. Removal, reuse of the same BSD name,
busy holders, timeout and failure cleanup were tested with fixtures.

### Reproduce Run

Use the Peer station build with `--late` added to `--peer-start`.
Run both sanitizer variants in separate directories. The station, launcher,
login observer and desktop helper are bound to this version. For the latter,
place the following output under each reviewed station build, outside the kext:

```sh
xcrun clang -fobjc-arc -Wall -Wextra -Werror -O2 -Wl,-reproducible \
  -DORCHARD_PEER_LATE '-DORCHARD_DESKTOP_UUID="C6F78CB2-994A-35D0-8FF4-E202510E9CAA"' \
  -framework Foundation -framework CoreGraphics -framework SystemConfiguration \
  -framework IOKit radio/peer/request_policy.m -o "$RADIO1/request-peer"
python3 -B tools/stage_wireless.py --run prepare "$RADIO1" "$RADIO2"
python3 -B tools/stage_wireless.py --run review
```

The GTX check uses the exact loaded station and board driver identities,
the same camera service and a current login receipt. A login before the
station has published its roles can still identify Run; a contradiction
is a stop. The early path cannot select Peer or skip Run media checks.

Only on the original machine with both separate recovery volumes verified:
`--run publish` adds the profile without changing an existing entry. Use
`--run check` for readback. The installed Ubuntu recovery mount must be
read-only. The original Peer directory is retained as a reference, not
selected. No new USB data slot is needed.

**December 21, offline:** two builds matched with 1,084 imports. The
private 391-file profile validated, including the GPU's 328 imports and
the mapped camera's 383 Apple plus three serial imports. The
[virtual firmware check](../tools/check_mapper_vm.py) with
`--grub-dir "$UBUNTU_BOOT" --desktop` passed the control, candidate,
two legacy cases, two current cases and return on a synthetic USB disk.
Both the test disk and synthetic boot argument record were unchanged.
This checks GRUB, OpenCore and variable selection only, not macOS or PCI.

## Peer

**Retired for boot selection.** The owner saw a later progress-bar
stall on December 21 and returned to plain macOS. The USB record checked
twice: no RAM cache and zero ROM bytes. The optional EFI reader's
`EFI_NOT_FOUND` result (14) accounts for GRUB's error, not necessarily
the later stall. The prior boot's logs do not locate that stall.
No new image or cache-reader retry is required. The following describes
the older profile for comparison, not a recommendation to start it.

This keeps Ready's independent AC radio, login Wi-Fi power, Bluetooth
startup, color video on demand, touchscreen and Type Cover typing guard.
Three of 392 files differ: the [peer driver](NATIVE-WIFI.md#peer-startup),
the USB cache reader and the [separately requested GTX reader](NVIDIA-RESEARCH.md#peer-board-copies).
No GTX request is needed for any other device. No IR exposure at boot.
No changes to internal EFI, NVRAM, boot order or the earlier USB entries.

1. Check `./orchard check-defaults --usb "$KINGSTON"`, `./orchard startup`
   and `./orchard gpu-rom --usb "$KINGSTON"`. Save a positive result with
   `--save`. Treat the USB and local copies as private. Exit 77 is not a reason
   to repeat a boot. Confirm the Kingston mount, not another Ubuntu volume.
2. Check `./orchard wifi-link`, `./orchard airdrop` and
   `./orchard continuity --events`. Check for a named port and actual peer
   traffic separately. Verify arrival of one harmless file each way,
   not just a Finder icon. Test [Handoff and paste](DAILY-USE.md#continuity)
   separately. Do not disable a working network to try this.
3. Test the [passive IR still](CAMERA.md#independent-passive-infrared)
   only while present, with both lights off, after radio setup. Do not
   overlap IR and the attended GTX read. A blackout or interrupted read
   means stop. For daily startup disconnect the Kingston before power-on.

### Reproduce Peer

Use the Ready radio options below with `--peer-start` and two independent
builds (address/undefined and thread sanitizer). Build the cache reader
twice with `--geometry --packing --capture --keep` and the board reader
twice with `bash scripts/build_gp106.sh capture`. The GPU service uses
the same PCI match but a separate UUID and 328 reviewed imports. The
Wi-Fi controller still uses the 1,084 Ready imports. The management
helper must recognize this exact station. Only on the original checkout:

```sh
python3 -B tools/stage_wireless.py --peer prepare "$RADIO1" "$RADIO2" --readers "$EFI1" "$EFI2" --gpu "$GPU1" "$GPU2"
python3 -B tools/stage_wireless.py --peer review
```

The separate `--peer publish` command adds a new entry to a verified
Kingston with Ready present. Provision the data slot **once**, not on
every boot. Check a published entry with `--peer check` and the normal
USB defaults check. Do not substitute a different build or rename files.

**Kingston readback, December 21.** Compared the 392-file Peer profile
with Ready: the two drivers and `Cache.efi` changed; the other 389 files
matched. Verified all 1,042 recovery files, rollback helpers, eleven
timed menus, earlier direct entries and the new shortcut. Created the
empty one-use USB slot and checked its contents again after verification.
Both GPU helpers and driver builds matched independently. The 684-test
suite passed, including rollback rehearsals. No physical Peer result
is implied by these checks.

## Ready

**Predecessor, original 15-inch Surface Book 2, 24G720.**
Close Camera, save work and shut down normally. Keep the base, charger,
separate network adapter and prepared Kingston connected. Hold Volume
Down during power-on, press `c` in GRUB and enter **`configfile /ready.cfg`**.
Press Return once. No second hotkey. After the optional five-second
reader result, select macOS in OpenCore and sign in. Do not restart
an unattended Surface. For daily boot power off and remove the Kingston.

Only two files differ from [Share](#share). Neither has to request
the GTX from macOS for Wi-Fi, Bluetooth or cameras to start.

1. The [radio](NATIVE-WIFI.md#configuring-the-named-peer) accepts a
   qualified request after association as well as before. It can apply
   local preferences on a named, inactive peer without authorizing a
   transmission. Use the [same-boot checks](#check-the-same-boot) below.
   An enable request is not a link or proof of a transfer.
2. The [optional preboot reader](NVIDIA-RESEARCH.md#returning-to-the-ready-loader)
   compares firmware source ranges in an existing RAM cache. It does not
   access GTX registers, wake the card or write firmware. A photo of
   the result, if present, is useful. Do not reboot just to catch it.

No automated GPU commands, camera capture, clipboard access or sends.
Retains AC Wi-Fi startup, login power preference, Bluetooth startup,
both color cameras on demand, touchscreen and USB typing guard. The
[passive infrared still](CAMERA.md#independent-passive-infrared) remains
a separate attended test. Do not test it during radio setup.

### Reproduce Ready

Use the [Share inputs](#reproduce-share), additionally specifying
`--on-demand --idle-query --peer-setup`. Compare both sanitizer builds.
Build the [read-only reader twice](NVIDIA-RESEARCH.md#transfer-comparison-before-boot)
with `--geometry --packing --keep`. The management helper must also
recognize this exact radio UUID. The radio must import the same 1,084
symbols as Share. Do not substitute a different build or rename a profile.

```sh
python3 -B tools/stage_wireless.py --ready prepare "$RADIO1" "$RADIO2" --readers "$EFI1" "$EFI2"
python3 -B tools/stage_wireless.py --ready review
```

The private preparation and review commands never write the Kingston.
The separate `--ready publish` action is additive, requires the matching
predecessor and checks recovery first. For an existing entry run
`--ready check`, then `./orchard check-defaults --usb "$KINGSTON"`.
The virtual selector passed all four reader cases. This is not a real
AirDrop, Universal Clipboard, infrared video or CUDA result.

**2026-12-21 readback.** Checked all 392 files and the direct shortcut,
including both changed files and the 390 unchanged ones. The 1,042
recovery files, rollback helpers, prior profiles and default entry
were checked separately. Both linked radios matched SHA-256
`fdc822ef15b64461c39f25443dfcea3b1fedc13cf7a35f01be86590cbc490c2f`,
UUID `0E0AAE45-55CE-35F2-BABA-DD1621FDA0B2`. Two login-helper builds
matched; the signed replacement and saved predecessor verified without
interrupting the running process. The 669-test run included the private
scratch rollbacks, kernel method checks and all 39 setup-method mutations.

**Physical Ready, December 21.** Native Wi-Fi joined (23 scan rows,
one confirmed connection), Bluetooth powered on and both color cameras
were available. The iPad could now see the Surface too. The operator
reported failed transfers in both directions. The receiver never had a
verified Apple peer interface. The preboot message was not recorded;
do not infer its result. The physical OV7251 passed standby and test
bars. The passive still authorization expired without a recorded
exposure; that is not evidence of an IR scene or continuous video.

## Share

**Predecessor, original 15-inch Surface Book 2, 24G720 only.**
Save work, close Camera, shut down normally and keep the base, charger,
separate network adapter and prepared Kingston connected. Hold Volume
Down during power-on, press `c` in GRUB and enter **`configfile /share.cfg`**.
Press Return. No A or T. The passive cache reader returns to GRUB,
which waits five seconds before continuing to OpenCore. Choose macOS
and sign in. Do not reboot an unattended machine for this test.

The Wi-Fi driver starts on AC independently of camera use and GTX
qualification. The login menu recognizes the new exact build, including
without the GTX or camera driver present. The shared Bluetooth startup
fix, on-demand color cameras, touchscreen at login and USB typing
guard are retained. No camera exposure, clipboard access, file transfer
or GTX command is started at login. The optional [passive infrared
still](CAMERA.md#independent-passive-infrared) still needs local approval.
For daily work, power off and disconnect the Kingston. The tested USB
fallback remains [Auto](#auto); [Wi-Fi](#wireless-medium) isolates just
the wireless medium change. Neither entry was replaced.

### Check the same boot

Run `./orchard startup`, `./orchard wifi-link`, `./orchard airdrop` and
`./orchard continuity --handoff`. Check for a powered primary station,
its actual channel and both wireless media. [The new peer
path](NATIVE-WIFI.md#a-peer-request-before-joining-wi-fi) can advertise a
verified inactive port before association. This does **not** imply the
OS asked for it, that a timed radio exchange occurred, or that the iPad
sees the Mac. A traffic-capable port requires a real claim, an eligible
join and both fresh identity proofs. Check for a stable paired interface
before a [native receipt test](DAILY-USE.md#check-receipt-on-an-ipad-or-iphone).
Record reverse visibility, file receipt and clipboard paste separately.
Stop if the independent connection or display is lost.

### Reproduce Share

Start from the verified [Wi-Fi trial](#reproducing-the-wireless-trial).
Use the same private Wi-Fi build inputs with these additional options:

```sh
--rx-evidence --rx-erp --claim-turns --defer-home --peer-subtype --controller-peer --standby
```

Build twice, once with each sanitizer as for Wi-Fi. The linked executables
matched `1d8a54339bd9c814ef1b5b530a2157670eb8c17bc3f66865e1b74eff5dbb5d70`.
Only the controller's AWDL getter and setter were added to the 1,082
Wi-Fi imports. Check the exact 1,084 imports, driver identities, signed
typing guard, unchanged picker and cache reader before a trial.

```sh
python3 -B tools/stage_wireless.py --share prepare "$RADIO1" "$RADIO2"
python3 -B tools/stage_wireless.py --share review
```

Only the Marvell executable changes out of 392 files. The separate
`--share publish` action requires the prepared predecessor, reviewed
menu, recovery checks and independent route. It refuses replacement.
Use `--share check` for an existing entry and `./orchard check-defaults
--usb "$KINGSTON"` for the drive and login checks. The isolated
`--share-boot` test reached the intended loader with missing reader,
empty, short and full test caches, retaining media and boot arguments.
USB readback confirmed all 392 files and 1,042 recovery files. This is
not yet a physical Share boot or an AirDrop, CUDA or infrared result.

## Wireless medium

**Original 15-inch Surface Book 2, macOS 24G720, prepared Kingston only.**
For an attended boot, save work and shut down with Camera closed.
Leave the base, charger, Kingston and separate adapter attached. Hold
Volume Down during power-on, press `c` in GRUB, enter
**`configfile /wifi.cfg`** and press Return. No further hotkey.
The optional passive [cache reader](NVIDIA-RESEARCH.md#home-cache-geometry)
returns to GRUB, pauses for five seconds, and continues to OpenCore.
Choose macOS and sign in. A missing cache is not a GPU failure.

This retains the [Home](#home) configuration. The only changed file
among the 392 is the Wi-Fi executable. The driver now identifies its
[medium as wireless](NATIVE-WIFI.md#wireless-medium) before association.
AC station startup does not wait on the camera, GPU, or a peer.
Bluetooth uses the shared startup service, color cameras stay available
on demand, the touchscreen agent runs at login and the USB typing
guard is selected. No GPU requests, infrared capture or file sends at
login. Use `./orchard startup`, `./orchard wifi-link`, `./orchard airdrop`
and `./orchard continuity --handoff` before an attended transfer.
The tested USB fallback remains `configfile /auto.cfg`. For ordinary
internal macOS, disconnect the Kingston while powered off.

### Reproducing the wireless trial

Build the private Home radio twice as below, adding `--wireless-medium`
to both builds and `--thread-sanitizer` only to the second. Both
executables matched `bf8ef332524e7cb9fe7569cb5b97701becda67f3eb4ece2c4c5199df2129683a`.
The new [staging check](../tools/stage_wireless.py) compares them with
the approved source profile, allowing only the new Mach-O UUID and the
two medium arguments. It does not modify binary instructions.

```sh
python3 -B tools/stage_wireless.py prepare "$RADIO1" "$RADIO2"
python3 -B tools/stage_wireless.py review
```

The optional, separate `publish` action requires the verified Home
entry and recovery drive. `python3 -B tools/stage_wireless.py check`
validates an existing trial. The isolated boot test uses `--wifi-boot`
in place of `--home-boot` with the same inputs. Missing application,
empty cache, short image and complete test fixture all continued to
the Wi-Fi trial loader with unchanged media and boot arguments. These
are virtual boots, not a Surface result.

## Home

**One command on the prepared Kingston, original 15-inch Surface Book 2
and macOS 24G720 only.** For an attended boot, save work, quit Camera
and shut down. Leave the base, charger, Kingston and separate network
adapter connected. Hold Volume Down at power-on. In GRUB press `c`,
enter **`configfile /home.cfg`** and press Return. No A or T selection.
After the optional [GTX cache report](NVIDIA-RESEARCH.md#home-cache-geometry)
there is a five-second pause, then OpenCore. Choose macOS and sign in.
The reader can return a GRUB error when the cache is absent or unusable.
If the report shows an E0 count, record the line if convenient.

Home keeps [Auto](#auto)'s independent AC Wi-Fi startup and color
camera path. Bluetooth uses the shared startup fix, the touchscreen
agent starts on login and the Type Cover has the typing guard.
Sensors remain off until requested. Home adds [primary channel 36](NATIVE-WIFI.md#home-channel-36)
to the same-channel peer experiment, not to the set of dwell targets.
The GPU qualification service does not run a hardware test at login.
Do not run a manual Clock, Sync or One helper on Home.

After login, `./orchard startup`, `./orchard wifi-link`,
`./orchard continuity --handoff`, `./orchard airdrop`, `./orchard gpu`
and `./orchard infrared` check local state without starting the
camera or the GPU. With a nearby unlocked iPad, check whether the Mac
is visible **on the iPad**, then confirm an actual small file arrives.
Test [Universal Clipboard](https://support.apple.com/guide/mac-help/copy-and-paste-between-devices-mchl70368996/mac)
separately with a new, non-sensitive string and an immediate paste on
the other device. Neither an AirDrop icon nor local Handoff advertising
confirms these outcomes. See the [local IR test](CAMERA.md#independent-passive-infrared)
for the optional sensor check.

For a known USB station and color camera boot, use `configfile /auto.cfg`.
For normal internal macOS, power off and disconnect the Kingston.
No internal EFI or default boot change is part of this trial.

### Reproducing Home

Use the private Clock inputs and `tools/build_peer_device.py` with
`--private-station --independent --observe-policy --observe-map --home-36`.
Repeat with `--thread-sanitizer`. Build the geometry reader twice as
described in the [cache notes](NVIDIA-RESEARCH.md#home-cache-geometry).
With the matching local source profile, run:

```sh
python3 -B tools/stage_home.py prepare "$BUILD1" "$BUILD2" "$READER1" "$READER2"
python3 -B tools/stage_home.py review
```

The reader arguments are paths to the two `Cache.efi` files. The
separate `publish` action is additive only. It requires the approved
login menu, current Clock source, recovery check and independent route.
`python3 -B tools/stage_home.py check` verifies a prepared drive.
Compared with Clock, 390 files are unchanged, one Wi-Fi executable
changes and one cache reader is added. The two Wi-Fi builds matched
`88628884cedb3f25195d0eb81d6f09d88e9b0d16fce427b27efa1007bee33289`.
The seven menu tests passed twice. No Home hardware result yet.

## Clock

**Original Surface, macOS 24G720 only.** This direct entry retains
[Sync](#sync)'s AC Wi-Fi startup, Bluetooth support, on-demand color
cameras, passive IR safety checks, touchscreen, USB typing guard and
idle GTX qualification driver. Wi-Fi does not wait for a GTX test.
Neither a clock request nor an IR exposure starts at login. It is not
a CUDA driver, an AirDrop fix or an installer for another machine.

For a **future attended boot**, save work and close Camera. With
the base, charger, Kingston and separate network adapter attached,
power off normally. Hold Volume Down at power-on. At GRUB press `c`,
enter **`configfile /clock.cfg`**, press Return and choose macOS.
No extra hotkey. After login check `./orchard startup`,
`./orchard wifi-link`, `./orchard continuity --handoff`,
`./orchard airdrop`, `./orchard infrared` and `./orchard gpu`.
These checks do not start the camera or issue a GPU command.
For the separate local IR test follow [passive still](CAMERA.md#independent-passive-infrared).
Rollback: `configfile /auto.cfg` for the owner-tested USB station
and color cameras, or shut down and remove the Kingston for daily macOS.

**Optional GTX check during that same boot.** On the prepared Kingston
only, type **`configfile /gpu/check`** instead of `configfile /clock.cfg`.
This is not the old `gpu.cfg`. It reports whether UEFI has an existing
RAM copy of the ROM, waits five seconds and continues into the **same**
Clock loader. No second boot or hotkey. A missing copy, short copy or
unvalidated match can display `Application failed, r = 14` and
`image not loaded` before **Continuing to Clock**. Note just the
`Orchard PCI` status and size if visible. Keep any fingerprint private.
If control returns to the GRUB prompt, use `configfile /clock.cfg`
directly. The [preflight](NVIDIA-RESEARCH.md#optional-clock-preflight)
is verified on disk and in a VM, not on Surface firmware. It does not
access the GPU registers, initialize the GPU or enable CUDA.

**Optional clock sample, not a login job.** Only after confirming
recovery, visible screen, stable AC and independent network, saved work,
Camera closed and lights off, someone present and a joined station
outside channels 6, 44 and 149. Run
`bash scripts/build_policy_helper.sh --sample` unprivileged, then run
the printed `request-station-time` path without arguments for preflight.
Only after reviewing the helper and passing preflight, locally run that
same binary with `sudo` and `--sample-once` and confirm `SAMPLE`.
One GET checks firmware policy. On success up to two GET requests
check the station clock. No channel changes. After the two-second
descriptor window use `./orchard airdrop` for [the results](NATIVE-WIFI.md#channel-assignment-and-receive-time).
Do not retry an inconclusive request. The Sync helper and Clock helper
accept different driver identities and different keys.

To reproduce privately, use Sync's build inputs with the additional
`--observe-map` option for both builds. Use
`python3 -B tools/stage_sync.py --clock prepare BUILD1 BUILD2`.
The separate `--clock review`, `--clock publish` and `--clock check`
actions target Clock only. Publication requires the reviewed login
menu and the original Sync profile. Only the independent Wi-Fi
executable may differ from Sync's 391 files.

**2026-12-21:** Both private builds produced
`2290d66c1d090a677c23986c51fd32a3fef62b93f7b68f1be3bc9a87739c9ef5`.
The two menu builds agreed, all seven menu tests passed and the pinned
menu was staged for next login with a verified rollback. On the live
Auto boot both helpers found one controller and one worker, then
refused that driver with exit 77 without sending a request. The
Kingston writer verified all 391 files and the 1,042 recovery files
with their rollback helpers. **Not boot-tested.** The next cold boot
still needs confirmation of Wi-Fi join, Bluetooth and color capture.

## Sync

**Original Surface Book 2, macOS 24G720, USB only.** This is the
[Plus](#plus) configuration with one replacement: the independent
Marvell binary. The [builder](../tools/stage_sync.py) verifies that the
other 390 files, including OpenCore configuration, are identical. It
retains Bluetooth support, on-demand color video, locally approved
passive IR, touch, the USB typing guard and the idle GPU qualification
driver. It does not run a GPU command, open a camera, or request a
second Wi-Fi channel at login. No verified CUDA or AirDrop implementation.

For an **attended** first boot, save work, close Camera and shut down
normally. Keep the Kingston, base, AC and independent adapter connected.
Hold Volume Down while powering on. At GRUB press `c`, type
**`configfile /sync.cfg`**, press Return and select macOS. **No A or T.**
After login use `./orchard startup`, `./orchard wifi-link`,
`./orchard airdrop`, `./orchard continuity` and `./orchard infrared`.
None of those commands requests the new firmware read or a camera exposure.
For a camera check see [passive IR](CAMERA.md#independent-passive-infrared).
Rollback: use `configfile /plus.cfg` for the earlier radio or
`configfile /auto.cfg` for the physically tested boot. For daily use,
shut down and remove the Kingston before powering on.

**Optional diagnostic, not part of startup.** Only with a supported
connection outside the peer experiment, a stable physical screen, work
saved, cameras closed, lights off and someone present to recover from
a firmware stall. First check the recovery drive and independent route.
Build `bash scripts/build_policy_helper.sh` as a regular user. Run the
printed `request-policy` path with no options for read-only preflight.
Only after reviewing the helper and a successful preflight, run the same
binary locally with `sudo` and `--read-once`, then confirm `READ`. Do
not retry a timeout. The [result](NATIVE-WIFI.md#dual-channel-policy)
is historical. No privileged service or task is installed.

For the exact local inputs from [One](#revising-only-the-test-radio),
build `tools/build_peer_device.py` with `--private-station --independent
--observe-policy` twice, adding `--thread-sanitizer` to the second run.
Use `python3 -B tools/stage_sync.py prepare BUILD1 BUILD2` with the two
private outputs. `review` checks that private tree. The separate
`publish` and `check` actions require the reviewed next-login menu,
the two recovery mounts and the unchanged Plus entry. No boot order or
internal EFI change. Never distribute the machine-specific profiles.

**2026-12-20:** Two separate builds matched. The writer verified the
391-file Sync tree, direct shortcut, previous Plus entry, unchanged
recovery inventory and 1,042 recovery files with rollback helpers.
No physical Sync boot or policy read yet.

## Plus

**Original Surface Book 2, 24G720 only.** The [Plus builder](../tools/stage_plus.py)
starts with the verified Auto tree and changes three files: the camera
executable, its personality and `config.plist`. It adds a local, one-use
[passive infrared test](CAMERA.md#independent-passive-infrared). It does
not take a picture or request sensor power at boot. Front and rear color
video remain available on demand, with no requirement to use infrared.

With a verified Kingston and when physically at the Surface, follow the
[Auto](#auto) startup steps but enter **`configfile /plus.cfg`**. No
second hotkey. Keep AC connected. Use `./orchard startup` and
`./orchard infrared` after login. The latter only reads status without
`--prepare-still`. Use `configfile /auto.cfg` to return to the earlier
USB camera, or shut down and remove the Kingston for the internal loader.

The Marvell station, HCI support, touch, typing guard and idle GP106
qualification driver are identical to Auto. This is not an off-channel
AirDrop or a compute build. No manual GPU sequence belongs on Plus.
Older diagnostic profiles still have their own hardware order; recovery
entries intentionally do not run new experiments.

The two independent `mapped-passive` builds matched. For this machine,
`python3 -B tools/stage_plus.py prepare BUILD1 BUILD2` constructs a new
private tree. `review` verifies the private input, `publish` adds a
separate entry with both recovery mounts checked, and `check` verifies
the Kingston without issuing a device request. Never use the private
tree or a recovery disk from another computer.

**Kingston readback, 2026-12-20.** The internal Ubuntu and Kingston
volumes initially hid one another. After separate, non-forced unmounts
by filesystem ID, the installed copy was remounted read-only at its own
location. Both Spotlight services resumed. Auto and its recovery files
verified before publication. The additive writer and an independent
`check` verified Plus (391 files), the shortcut, 1,042 recovery files
and rollback helpers. No internal EFI changes. No physical Plus boot yet.

## Auto

**First physical Auto boot.** The owner confirmed automatic native Wi-Fi
and usable color video. The live 5 GHz station had IPv4, one completed
join and no failed scan batches in the first sample. The 400 ms USB typing
guard and touch agent were active. HCI was present but not powered until
[controller selection](DAILY-USE.md#bluetooth-at-boot) was corrected.
AirPods audio and Instant Hotspot discovery then worked. Do not equate
the two devices seen in Finder with bidirectional AirDrop or a transfer.
Auto has a loaded GPU qualification driver, not working compute.

**2026-12-20, original Surface Book 2, 24G720, USB only.** This is a new
hardware trial, not a promotion to the internal EFI. Save work, close Camera
and shut down fully. Keep the base, charger, Kingston and separate network
adapter attached. Hold Volume Down while powering on. At GRUB press `c`,
enter `configfile /auto.cfg` and press Return. Select macOS and sign in.
There is **no second shortcut**. Stay at the computer for the first startup:
early PCI initialization can stall the machine. To roll back, shut down and
remove the Kingston before powering on. No internal loader is replaced.

- The original mapped Marvell gate waits 4.5 seconds and allows up to five more
  seconds for AC enumeration. A single worker checks the PCI lifetime and
  device mapper, then dispatches firmware and station initialization once.
  There is no GPU request, camera release, login script or Wi-Fi button
  prerequisite. No retry after a partial start. On battery this trial can
  remain off until a fresh boot on AC.
- Apple Wi-Fi power still uses the user's login preference. If unjoined
  with no scan yet, the updated menu can request one undirected scan.
  This does not force a network choice or promise Instant Hotspot.
- Auto retains Work's USBPorts and BlueToolFixup, without One's extra
  codeless HCI personality. On One T, USB enumeration succeeded but HCI
  initialization repeatedly failed. A single re-enumeration did not fix
  it. The combo device still needs firmware; verify power and audio
  independently of the Wi-Fi icon.
- Only an authorized color stream opens the camera mapping. Neither
  radio association nor a GTX report is required. No photo, preview or
  infrared exposure is requested at login. Touch and the typing guard
  retain their existing startup paths.
- GP106 is the One **qualification** driver, idle at boot. The station
  includes peer research code. Neither device identity nor a peer port
  proves a GPU dispatch, Apple peer transport, AirDrop or clipboard sync.

Check `./orchard check-defaults` and `./orchard airdrop` after login.
Do not run the manual One T sequence on Auto. The login observer records
the independent driver states, not a manual GPU or DMA authorization.
For this machine only, `python3 -B tools/stage_auto.py prepare CAM1 CAM2 WIFI1 WIFI2`
checks two separate matching builds of each new driver, the original One
tree, driver identities, kernel imports and picker. `review` checks the
private profile; `publish` is additive and `check` reads the prepared USB.
The 391-file tree and the rollback inputs are pinned. No firmware, personal
configuration or user credentials are published.

## One

**2026-12-20, 24G720, original Surface only.** The Kingston has one new
menu, `configfile /one.cfg`. The keys below apply to **One**, not Dock.

| Choice | What starts |
|---|---|
| Wait five seconds or press **A** | Work. Daily native Wi-Fi, combo Bluetooth firmware, RGB cameras on demand, touch and 400 ms typing guard. Use AC and the independent en1 adapter. No GTX request. |
| Press **T** within five seconds | Attended tests. The GTX, camera and radio drivers start idle. No automatic firmware load or capture. Use the [test order](#test-order) once. |
| Plain internal boot | Shut down and unplug Kingston before power-on. Native Wi-Fi, Bluetooth support, dual color video and touch, stock Type Cover. AC for early startup; no external adapter required. |

For **T**, save work, shut down fully, keep AC, base, backup adapter and
Kingston attached. Hold Volume Down while powering on; at GRUB press
`c`, enter the command above, press Return, then **T**. Select macOS,
sign in promptly and leave Camera closed. Use `./orchard check-fusion-boot`
to verify the driver identities. Never infer the running choice from
the mounted disk, a Wi-Fi icon, or the CFG filename. If the panel goes
black, stop requests; see [display recovery](references/DISPLAY-WAKE.md).
Do not rerun a one-shot operation. To roll back, use plain boot or Work.
The system firmware boot order, GRUB's Ubuntu default and internal EFI
were not modified.

The test branch inherits Dock's mapped color camera and passive IR trial.
It changes only the config, GP106 executable, Marvell executable and
personality, and adds a [codeless HCI match](references/STALLS.md#dock-and-one).
See [board comparison](NVIDIA-RESEARCH.md#one-board-comparison) and
[peer startup](NATIVE-WIFI.md#one-peer-driver). A normal station can be
used without a peer. Neither the menu nor a successful test boot is CUDA
execution or a working AirDrop transfer.

### Physical One T, 2026-12-20

One T actually reports `peer-home-v1` **without** Dock's standalone
`OrchardStationReceipt=rx-v1`. The previous login check required both.
The observer now accepts only the pinned peer triple, checks the typing
guard independently, and does not send or suggest the old clock commands
on One. A login probe replaces the previous record before enumeration,
rechecks one empty inventory after three seconds, and rejects a changed
boot. These checks do not start a device.

On the private-station revision, all four [GTX checks](NVIDIA-RESEARCH.md#one-board-comparison)
ended with released hardware. The foreground `./orchard devices --finish`
then checked and closed CIO2, qualified the radio domain and published
the station. The 723,540-byte firmware upload completed in 2,762 blocks
without a retry. The initial shared firmware addresses read back distinct.
The first power handoff turned on Apple Wi-Fi but did **not** see a scan
completion during its wait. It correctly left the cameras sealed. A
separate `./orchard handoff cameras` observed fresh scan completions
while disconnected and released both color streams without a reboot.
Do not repeat firmware startup to resume this step.

The owner selected a network in Apple's menu. CoreWLAN reported 5 GHz
station mode and IPv4, and an interface-bound Apple HTTPS request
returned 200 with the existing primary adapter unchanged. This was
**not** automatic association. Camera build 11 advertised front and
rear video, enhanced on both and rear mirrored. No frames, audio,
IR exposure, AirDrop transfer, GPU kernel or automatic T startup were
tested successfully. The [Bluetooth service](references/STALLS.md#dock-and-one)
could not initialize the controller. The current channel was outside
the three home channels and no Apple peer was observed.

### Foreground device handoff

On One **T** or the manual Dock entry, `./orchard devices` alone is
read-only. Use the command from the checkout as the signed-in user.
The two explicit actions below can start firmware and briefly stall the
machine. Use only at the Surface, with work saved, physical panel visible,
Camera closed, both lights off, base and AC attached, independent en1
primary and both recovery volumes mounted separately. The hardware
helpers require a current local administrator authorization (`sudo -v`
in that Terminal). No password is stored by Orchard. Before marking a
GTX or combined step in flight, the tool checks the existing authorization
without prompting and rechecks the hardware state. If this check fails,
that step was not sent. Review the current state; do not replay earlier
steps. Keep watching the screen and lights.

* **No GPU checks started:** `./orchard devices --skip-gtx` retires
  the unused GTX for the rest of this boot. It does not identify or
  start it. Choose this before any GTX test to prioritize the radio.
* **GTX already released:** `./orchard devices --finish` requires a
  verified release with no fault. If doing the separate IR trial,
  complete and seal it **before** using this command. Do not use this
  command to try to complete a pending sensor, radio or GPU request.

Both actions give up unused IR. Under one exclusive foreground lock,
the program verifies recovery, checks and closes unused camera mappings,
verifies the radio mapping, attaches the controller, requests the
station once and uses the existing power preference and color handoff.
It never opens a sensor, sends Wi-Fi credentials, requests a GPU test or
reboots. Each request must match the previous state and a fresh login
and device observation. A changed recovery mount, missing receipt or
unexpected transition stops the sequence. While a hardware request is
in flight the existing boot veto applies; an interruption can leave it
in place. Never remove a veto or repeat a failed operation.

If the display or indicators change unexpectedly, interrupt the
foreground command and [stop the trial](#startup). Do not rely on a
software display query. Check `./orchard wifi-link`, `./orchard bluetooth --controller`
and `./orchard cameras` separately. Physical Dock: the read-only command
recognized the published station and color access. On One, the combined
finish ran with the follow-up above. The combined skip is host-tested.

### Reproduce the One checks

Use the pinned Fusion and Dock source builds (`native-fusion`,
`native-board-dock`), [reference headers](NATIVE-WIFI.md#peer-interface-isolation-experiment)
and private verified Dock tree. The GPU builds use the same clean
MacKernelSDK submodule as Marvell. Keep both sets of output directories.

```sh
bash scripts/build_gp106.sh shape-window
bash scripts/build_gp106.sh one
bash scripts/build_gp106.sh one
python3 -B tools/build_peer_device.py "$FUSION" "$REFERENCE" "$DOCK"
python3 -B tools/build_peer_device.py "$FUSION" "$REFERENCE" "$DOCK" --thread-sanitizer
python3 -B tools/stage_one.py prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_one.py review
```

The first two pairs matched byte-for-byte. The boot kernel supplied 329
GPU imports, 385 Apple and three serial camera imports and 1,082 Marvell
imports. Seven virtual boots checked the menu. A separate explicit
`publish` added the new entry once, and `python3 -B tools/stage_one.py check`
verified all 392 files and the 1,042-file recovery kit. The existing
388-file Work profile, 401-file plain tree and eleven five-second Work
defaults passed `./orchard check-defaults` with read-only internal EFI
and mounted Kingston. This is disk verification, not a physical One boot.

### Revising only the test radio

On the original machine, after preparing the initial One profile as
above, keep its private copy for rollback. Build with the same sources:

```sh
python3 -B tools/build_peer_device.py "$FUSION" "$REFERENCE" "$DOCK" --private-station
python3 -B tools/build_peer_device.py "$FUSION" "$REFERENCE" "$DOCK" --private-station --thread-sanitizer
python3 -B tools/update_one_radio.py prepare "$REVISED1" "$REVISED2"
python3 -B tools/update_one_radio.py review
```

Use the two separate output directories, not copies of one file.
Preparation rehearses an update and rollback on a private One replica.
The original and revised trees differ only in the Marvell executable.
The revised Wi-Fi module UUID is `6BD453B5-FFDF-38BE-BC05-3A0B828A97C7`.
Both versions require the exact One camera and GPU modules. The menu
recognizes them as manual trials only; an older menu can show unknown.

Only `python3 -B tools/update_one_radio.py update` replaces the original
test radio on the mounted Kingston. Use `rollback` in place of `update`
to restore it. Require separate recovery volumes, AC and the independent
network. Verify either result with `python3 -B tools/stage_one.py check`
and `./orchard check-defaults --usb /Volumes/ubuntu`. Do not use a
partially verified drive. The revision changes no CFG command, timer,
OpenCore configuration, default selection, internal EFI or running
driver. A current login report is distinct from either on-disk version.

On December 20 the two sanitizer builds matched. The update and rollback
rehearsal passed on the private copy, then the test radio alone was
replaced on the Kingston. One's 392 files, 1,042 recovery files, Work
and the read-only internal EFI passed readback. The login menu was
updated on disk for the next login, with the previous copy retained.
This did not reload the running Dock driver or prove Apple peer discovery.

### Dock hardware results

**2026-12-20, 24G720.** This boot is the preceding manual Dock branch.
The GP106 reported A1, released 12 host pages on its private mapper, and
completed the engine and board reads with PCI state restored. The two
board passes returned `unrecognized-and-released`: firmware initialization
was needed and the extension failed the device check. No GPU workload.

After the camera mapping check and IR seal, the Marvell radio consumed
723,540 firmware bytes in 2,762 blocks with no retries. The initial
addresses were shared and read back distinct. macOS registered the
station as IEEE80211, powered it, and the driver counted one link-up
in three association submissions. Later the station was disconnected.
Ninety-nine scan batches completed without driver errors. A successful
status check did not establish internet access. See [service repair](NATIVE-WIFI.md#saved-service-repair).
The USB Bluetooth device appeared but service launches continued.

With the station powered but disconnected, a fresh 12-result Apple
scan completed in five batches and the camera handoff succeeded.
`./orchard cameras` read the signed build 11 controls: front 640 x 480
normal, rear 800 x 600 mirrored, both Enhanced at an advertised 24 fps.
The IR still format is listed **but locked**. No capture, infrared
emission or measured frame rate. The touchscreen agent was running
and the typing guard reported 400 ms. These are not physical input tests.

## Dock

**2026-12-19, 24G720.** The running Bridge has already used its board
and station requests. Do not repeat them. Dock is an optional Kingston
entry for new drivers. It does not replace the internal boot, Work,
Bridge, recovery files or the firmware boot order.

* **Daily use:** plain internal boot without Kingston, or let
  `configfile /dock.cfg` time out for five seconds. That USB default
  is Work. Keep AC and the separate primary adapter connected for Work.
  Wi-Fi firmware can start before login; the Apple switch and a saved
  network join are separate. Camera availability never starts capture.
* **Attended hardware check:** save work and shut down. Leave the base,
  AC, separate adapter and Kingston attached. Hold Volume Down while
  powering on. In GRUB press `c`, enter `configfile /dock.cfg`, then
  press **a** within five seconds. Choose macOS and sign in promptly.
  Leave Camera closed. Confirm `dock.cfg` with `./orchard check-fusion-boot`
  before the [ordered checks](#test-order). Stop on a blackout, unexpected
  camera light, lost network, thermal limit or failed release. Do not
  retry a one-shot operation. Return to Work for automatic devices.

Only three executables differ from Bridge. The login observer, menu and
staging verifier require all three new identities together:

* [GP106](NVIDIA-RESEARCH.md#bridge-extension-review): after releasing
  the ROM copy, compare memory requirements with the PMU only for the
  observed trailer signature. No image is authorized by that comparison.
* [Marvell](NATIVE-WIFI.md#dock-radio-addresses): verify separate station
  and secondary addresses before publishing the station. After successful
  attended startup the [handoff](#return-to-wi-fi-and-cameras) can apply
  the Wi-Fi preference and grant RGB access after association.
* [Camera](CAMERA.md#bridge-gpio-check): check CPU physical GPIO pages
  and distinguish mapping failures from pad state. No automatic camera
  activation, infrared exposure or change to the signed extension.

Build each of the first three commands twice in independent trees. The
camera build needs the same pinned inputs and signed extension as Bridge.
Use the six printed build directories in the order below:

```sh
bash scripts/build_gp106.sh dock
bash scripts/build_marvell.sh native-board-dock
bash scripts/build_camera.sh mapped-gpio
python3 -B tools/stage_dock.py prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2" "$CAM1" "$CAM2"
python3 -B tools/stage_dock.py review
```

On this machine only, explicit `publish` adds the entry to the verified
Kingston. Use `python3 -B tools/stage_dock.py check` for readback, not a
second publish. The profile is not portable. No actual Dock camera stream,
Bluetooth connection, native association, peer discovery, AirDrop transfer
or NVIDIA kernel execution has been demonstrated.

**Preflight and handoff fixes.** The Kingston readback matched all 391
Dock files, the 388-file Work default and the recovery kit. The menu
passed seven virtual boots, including fallback and return. These are not
physical boot tests. The login-side helpers below run from the checkout;
the automatic [startup timing update](NATIVE-WIFI.md#early-normal-startup)
is installed separately on macOS for Work and plain boot. It does not
arm the manual Dock branch. The USB check now verifies both EFI loaders
and the Ubuntu GRUB configuration before and after checking the profiles.
No replacement USB driver is required. A camera GPIO fault can
leave the station linked. In that case `./orchard wifi` and
`./orchard airdrop` report the driver link separately, return 77 and
do not start any new device operation.

## Bridge

**2026-12-19, 24G720.** For ordinary use on this Surface, boot internal
macOS with the Kingston disconnected, or use `configfile /bridge.cfg`
and **wait five seconds**. The latter loads Work: automatic native Wi-Fi
and Bluetooth firmware, dual color camera support, touch and the typing
guard. Keep AC and the independent adapter connected for Work. The
installed firmware helpers can run before sign-in. A saved Wi-Fi join
is separate. Neither profile starts a camera stream on its own.

**Only for an attended test**, cold boot the Kingston with AC, base and
independent adapter attached, then use `configfile /bridge.cfg` and press
**a** within five seconds. Sign in promptly and leave Camera closed.
Confirm Bridge with `./orchard check-fusion-boot`. Follow the
[test order](#test-order). This uses manual drivers, not Work with an
extra device. The Wi-Fi switch cannot upload firmware. The driver holds
the radio until the GTX is released or retired and the camera is sealed.
On station publication, follow the [handoff](#return-to-wi-fi-and-cameras).
On failure, stop; do not repeat a request.

**Physical Step.** GP106 identity (175 ms), 12 private host pages
(167 ms) and engine inventory (123 ms) passed. The initialization
marker was clear. Board inspection (2,699 ms, exit 77) returned
`extension-chain`, first category `0x9c`. PCI state and ownership
were restored. No firmware execution or CUDA. The camera mapper
was checked then sealed without capture. The Marvell controller
attached and uploaded firmware but rejected the RF antenna GET.
There was no Apple station or AWDL interface for iPad discovery.
The manual trial stopped with the independent adapter still primary.
The internal EFI matched the 401-file daily reference read-only.

**Changes from Step.** Only the [extension reader](NVIDIA-RESEARCH.md#bridge-extension-review)
and [radio startup plan](NATIVE-WIFI.md#bridge-paired-startup) change in
the test payload. The peer prototype is source only. No raw VBIOS,
private EFI or firmware is included in the commit. Build each driver in
two fresh trees:

```sh
bash scripts/build_gp106.sh bridge
bash scripts/build_marvell.sh native-board-bridge
python3 -B tools/stage_owner.py --bridge prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py --bridge review
```

Use `--bridge publish` once on verified media only. Check an existing
entry with `--bridge check` instead. Use `./orchard results` to read the
last local receipt. This does not authorize or repeat a hardware action.

**Verification before hardware.** Two independent builds per driver
matched byte for byte. The GPU, radio and unchanged camera passed
dependency checks, as did seven virtual boot cases and 538 host tests.
The separate peer link resolved 1,082 imports and 2,361 methods; the
temporary executable was removed. It is not an installed AWDL interface.
On the Kingston, `./orchard check-defaults --usb /Volumes/ubuntu` matched
Work (388 files), Proof, Step and Bridge (391 each), and all nine reviewed
menus defaulted to Work.

### Bridge hardware results

**2026-12-19, 24G720.** All four GTX requests completed with PCI state
restored. Identity (169 ms), mapping and release of 12 host pages (172 ms)
and engine inspection (119 ms) passed. The initialization marker was clear.
Board inspection (2,704 ms, exit 77) returned `unrecognized-and-released`.
The [conflicting header](NVIDIA-RESEARCH.md#bridge-extension-review)
is a trailer. No GPU program ran.

The camera mapping was checked and sealed. The [radio published a native
station](NATIVE-WIFI.md#bridge-paired-startup). After `./orchard handoff wifi`
the user selected a network in Apple's menu. Three gateway probes succeeded.
An initial HTTPS check timed out, then `./orchard wifi-link --https --sustain`
passed six times in two minutes on en5, with en1 still primary. No automatic
join was demonstrated. `./orchard handoff cameras` then enabled both RGB
cameras; viewer and active extension build 11 matched. No stream opened.
Infrared remained sealed.

**Later on this boot:** the user confirmed the physical panel recovered
after one `./orchard panel --restore` refresh. The front driver later
recorded `GPIO not idle` despite the earlier RGB grant. No successful
front stream was established, the rear status was idle, and the native
station stayed linked. The [GPIO review](CAMERA.md#bridge-gpio-check)
is a separate build, not a live fix. The observer reports this failure
without authorizing another hardware request.

Bluetooth USB and the host controller appeared, but the service restarted
twice in a 45-second sample. The USB transport logged vendor/product lookup
failures and a timeout. Power was not confirmed. No clock request, AWDL
interface, peer discovery or transfer. Do not repeat GTX or firmware
requests to recover Bluetooth.

## Step

**2026-12-19, 24G720.** Keep the daily internal boot for automatic Wi-Fi,
Bluetooth and color camera support. From Kingston GRUB, enter
`configfile /step.cfg`. Waiting five seconds selects **Work** with typing
protection. Press **a** within five seconds only to test **Step**.
Start cold, base, AC and independent adapter attached, sign in promptly
and leave Camera closed. Verify Step with `./orchard check-fusion-boot`
before the [test order](#test-order). This manual path holds the radio
until the GPU is released and the camera is sealed. A station startup
failure ends the test for that boot. Do not repeat the upload.

**Physical Proof, stopped.** GTX identity and PCI restoration passed
(187 ms), 12 private host pages mapped and released (171 ms), and the
engine check found initialization necessary (173 ms). Board inspection
returned 77 after 2,746 ms, released, with `0x9c` and `extension-device`.
No GPU workload ran. Camera mapping was sealed without capture. Both
radio resources mapped, but initialization failed after firmware upload.
The cached status located the first failure at `0x0243`. No station or
peer interface was published. The independent network stayed primary.

**Changes from Proof.** Only the [GPU reader](NVIDIA-RESEARCH.md#step-extension-chain)
and [station executable](NATIVE-WIFI.md#step-registration) change. Step
does not include the separate Apple peer prototype. Even successful
station startup would not demonstrate iPad discovery, AirDrop or CUDA.
After station success see [return to Wi-Fi and cameras](#return-to-wi-fi-and-cameras).
Build each driver twice in separate trees in the private checkout:

```sh
bash scripts/build_gp106.sh step
bash scripts/build_marvell.sh native-board-step
python3 -B tools/stage_owner.py --step prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py --step review
```

Use `python3 -B tools/stage_owner.py --step publish` once on verified
media only. To verify an existing entry, use `--step check` instead.

**Verification.** The independent builds matched for each driver.
Import checks passed: 326 GPU, 940 station, 386 Apple plus three serial
for the unchanged camera. All seven GRUB VM cases and seven menu checks
passed. Orchard's menu was backed up and staged for next launch without
restarting the service. The menu labels the five-second default
`macOS - automatic Wi-Fi and cameras` and the **a** entry
`Step - manual GTX then Wi-Fi checks [A]`.

The intervening reboot loaded **Proof**, not Step. No second hardware
attempt was made with those same binaries. It interrupted the isolated
peer test. The final link was checked separately on the retained
controller object against the pinned station and Step builds: 1,082
imports, 2,361 methods, both entry points and one identical firmware
image. The temporary link was removed. This does not establish a full
peer test run or an installed driver. The Step station tests ran to
completion after the reboot. A fresh Step boot is needed for hardware
results.

All 535 regression tests passed with local station rehearsals enabled.
The first publication check stopped before writing because the installed
menu digest was still pinned to Proof. After comparing the signed build,
installed file and retained backup, the daily checker now pins the new
menu. All 105 focused tests passed again. Kingston readback with
`./orchard check-defaults --usb "$KINGSTON"` matched the 391 Step files,
391 Proof files, 388 Work files and all eight Work-default menus. The
early Wi-Fi jobs are enabled on AC; that is not a measured pre-login
join. No automatic test path or internal EFI change.

## Proof

**2026-12-18, 24G720.** Normal internal startup remains the daily route.
For the Kingston, use `configfile /proof.cfg` at GRUB:

- **Wait five seconds** for Work: automatic native Wi-Fi, Bluetooth
  provisioning, camera support, touch and the typing guard. Use AC, keep
  the independent network connected and sign in promptly.
- **Press a within five seconds** only for an attended cold hardware test.
  Start with the base, AC, Kingston and independent adapter attached.
  Keep Camera closed. Check `./orchard check-fusion-boot` for Proof,
  then follow the [test order](#test-order). The manual path deliberately
  holds station startup until after GTX release and camera closure.
  Do not repeat a stopped request or assume a late response permits a retry.

**Physical Span, stopped.** Exact GP106 A1 identity and PCI restoration,
12 host pages mapped and released, then engine inventory requiring
initialization. The board helper returned 77 after 2,708 ms including
startup: `unrecognized-and-released`, reason `extension-device`.
Separate release verification passed. No GPU firmware ran. Camera mapping
passed and was sealed without capture. Both Marvell register resources
mapped, firmware uploaded without retries and the hardware-spec query
passed. Paired initialization failed before port publication. No peer
clock test, Apple discovery, CUDA or NVIDIA management result.

**Changes.** Relative to Span only the [GTX reader](NVIDIA-RESEARCH.md#untrusted-extension-evidence)
and [Marvell startup](NATIVE-WIFI.md#startup-boundary) executables change.
Both are pinned together. Unrecognized tuples remain manual-ineligible.
No automatic GPU activity and no change to daily EFI or the boot order.
The separate peer owner is not packaged. Proof needs a fresh boot for
hardware results. In the private checkout build each driver twice:

```sh
bash scripts/build_gp106.sh proof
bash scripts/build_marvell.sh native-board-proof
python3 -B tools/stage_owner.py --proof prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py --proof review
```

Only on verified media, use `python3 -B tools/stage_owner.py --proof publish`
once. For an existing entry use `python3 -B tools/stage_owner.py --proof check`.
Never republish over an existing entry.

**Verification.** Each pair of independent builds matched. Import checks:
326 GPU, 940 radio, 386 Apple plus three serial for the unchanged camera.
Seven GRUB VM cases and all 510 regression tests passed, with local
station rehearsals enabled. All seven Orchard menu checks passed. The
new menu was staged for next login with the previous executable backed
up. No service restart. The isolated Apple peer build used the same
startup parser, passed the sanitizer fixtures and linked 1,082 imports
and 2,361 methods. Its temporary executable was removed; this is not a
physical connection or an installed peer interface.

Kingston publication and readback passed: 391 Proof files, unchanged
prior profiles and shortcuts including Span and the 388-file Work
default, plus 1,042 recovery files and the rollback helpers. No reboot.

### Return to Wi-Fi and cameras

Work is the automatic choice in One, Dock, Bridge, Step and Proof. It does not require either
command below. **T** in One (**A** in the older menus) selects test drivers. In that
set, the Marvell driver requires the GTX released or retired and the
camera mapping checked and sealed. Color video needs the published
station on a separate device mapper. Changing the login preference cannot
substitute for those steps or recover a firmware rejection.

For an attended **manual One, Dock, Bridge, Step or Proof** session only, after a successful
[`start`](#test-order), check the physical screen and both indicators.
Keep en1 primary, AC connected and the viewer closed. Check
`./orchard check-fusion-boot` before each action. Stop on a blackout,
unexpected indicator, failed request or changed station. Never repeat
a firmware request to reach this phase.

1. The One, Dock and Bridge helper applies **Turn On Wi-Fi at Login** (default on)
   after a successful attended `start`. With confirmed power it watches
   the same station for up to 35 seconds. A clean join during this
   window leads to a single color grant under the same lock and terminal,
   repeating all normal checks. Keep Camera closed and lights off.
   This change was tested offline after the live manual join. It does
   not start firmware at login or select a network.
   Check `./orchard wifi`. If the switch is off and no attempt was made,
   `./orchard handoff wifi` first allows up to eight seconds for the
   published port to acquire its BSD interface index. It checks for
   two consecutive active CoreWLAN readings within another eight seconds.
   The same index must still belong to that port before power-on. It checks
   the trial and port again, then spends the one power attempt for the
   boot before calling the setter. No scan or join command. A saved
   network may auto-join.
2. On One or Dock, color access can also follow a completed fresh scan
   from the same stable, powered station, **without joining**. If no
   completion was observed, keep Camera closed and use the Apple Wi-Fi
   menu during the manual camera check. A station disappearing, busy
   association, failed scan or unsettled power is not a release.
   Older profiles still require a clean join. Check
   `./orchard wifi-link`, `./orchard cameras` and the physical
   panel and lights. With the same local authorization as `resume-color`,
   `./orchard handoff cameras` grants front and rear RGB access without
   opening either sensor. Only use it if no grant was attempted and the
   camera is still sealed. IR stays sealed. Check `./orchard cameras`
   separately. The grant is not evidence of working video.

Each handoff runs in the foreground under the existing trial lock.
There is no login job for this path. The paired video check
compares the station identities and all join counters across a fresh
trial observation. It accepts a stable clean rejoin, but not a pending
or failed submission, address fault, lost link or changed
counter. On Dock and Bridge a successful WCL latency read can replace
the last association status between samples. Only the read count may
advance. A backwards count, a transition back to association, or changed
address or join counters cancels the grant. Dock also requires the same
initial and final radio role records throughout the handoff.
For disconnected Dock and One this includes the first latency query
before any address or selection. It may appear while the check is
waiting for scan completion, but never substitutes for a fresh scan.
The optional clock survey and older profiles retain their
first-join restriction. No peer or GPU operation is part of handoff.
The live Bridge join passed both handoff checks.

### Local results

`./orchard results` reads a small historical record, not the live
GPU or radio. The board result survives a subsequent radio failure,
logout or reboot. From Span onward the manual tool records the
confirmed board transition, then updates it with a confirmed station
result. When the GPU layout was checked, the result includes only the
reported BIOS word, image count and PRE_OS flag for that layout. The
word comparison is historical, not approval to run firmware. Older
reports without these fields remain readable. From Proof onward, on a publication
timeout the tool records a confirmed rejection after the veto and single
status read. An earlier interrupted or failed startup also stops the
trial and checks for an already published rejection twice, without a
second status request. A missing later stage is not evidence that
the device succeeded or failed.

If the terminal closed after a rejection was published, use
`./orchard results --capture-stopped` on that same stopped login.
This checks the matched drivers, boot and controller lifetimes,
released GPU or station-only branch, sealed camera, released radio
mapping and exact rejection twice. It issues no device request.
A pending GPU operation, changed observation or missing terminal
result prevents capture. This path recovered the physical Span
`extension-device` and paired startup rejection from registry properties
without another hardware request. Older Span did not record an opcode.

The user-only `private/last-fusion-result.json` is replaced atomically.
It excludes boot and registry identifiers, networks, firmware bytes and
camera data. The saved file is never a login report, permission to
repeat a request or a substitute for checking the physical panel.
The normal trial path still rejects a failed role result.

## Span

**2026-12-18, 24G720.** For daily use, shut down and disconnect Kingston,
start normally on AC and sign in promptly. The internal EFI was checked
read-only, including all 401 OpenCore files, both loaders and five-second
picker. Normal radio dispatch, menu power-on, camera jobs, viewer and
extension 11, and touch agent passed preflight. No new daily boot or live
connection is implied. The internal boot does not add the USB typing guard.

At Kingston GRUB press `c`, enter `configfile /span.cfg` and press Return:

| Selection | What starts |
| --- | --- |
| Wait five seconds | Existing `work.cfg`: automatic native Wi-Fi, Bluetooth provisioning, front and rear RGB support, touch and Type Cover guard. Keep AC and the independent network connected. |
| Press `a` within five seconds | Separate manual hardware checks. Start cold with the base, Kingston, AC and independent adapter attached. Sign in promptly; leave Camera closed. Check `./orchard check-fusion-boot` for **span.cfg** before the [test order](#test-order). No automatic firmware, camera, GTX or peer operation. |

**Physical Mirror, stopped.** GP106 A1 identity and PCI restoration passed.
Twelve host pages were mapped and released. Inventory required initialization.
The board helper returned `unrecognized-and-released` / `pci-identity`
after 2,925 ms including startup. A separate check confirmed release. No
firmware execution, VRAM capacity, CUDA or NVIDIA management result.
The camera mapping passed and was sealed without opening a sensor. The
Marvell gate released its host mapping; the controller opened, qualified
the private mapper and mapped two register descriptors, but the completion
check requires indexed resources. It timed out. Recorded the boot veto;
do not retry. Firmware was not started. No native port, AWDL, clock or
role measurement; the nearby iPad could not be tested.

Only the [GTX image reader](NVIDIA-RESEARCH.md#shared-efi-image) and
[radio BAR lookup](NATIVE-WIFI.md#physical-bar-matching) binaries change
relative to Mirror. The paired UUIDs are required. The separate peer build
is not installed. In the private checkout repeat each build in a fresh
directory, then use those four paths:

```sh
bash scripts/build_gp106.sh span
bash scripts/build_marvell.sh native-board-span
python3 -B tools/stage_owner.py --span prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py --span review
```

Only on the verified trial drive, publication is a separate one-time
`python3 -B tools/stage_owner.py --span publish` step. For an existing entry
use `python3 -B tools/stage_owner.py --span check`, never republish.
Future combined menu names must be reviewed in `WORK_MENUS` and bound to an
exact inventory. The six older menu files are byte-identical. Only the
historical Go and Next menus still use the earlier native fallback.

**Build verification, 24G720.** Independent pairs matched. The kernel
checks resolved 326 GPU and 940 station imports and the unchanged
camera's 386 Apple and three serial imports. The 507-test suite passed
with local rehearsals, as did the seven GRUB VM cases. Seven Orchard
menu checks passed before staging the exact driver tuple for next login
with a verified previous version. The separate peer build passed its
ThreadSanitizer checks and final link (1,082 imports, 2,361 methods).
That temporary binary was removed. It does not publish AWDL on the Mac.
The Kingston publish and readback passed: 391 Span files, the previous
Mirror entry, the 388-file Work default, 1,042 recovery files and rollback
helpers. No internal EFI write or boot-order change. See [Proof](#proof)
for the physical Span result.

## Mirror

**2026-12-18.** This is a separate attended test, not normal startup.
Save work, shut down fully and keep the base, charger, independent
adapter and verified Kingston connected. Power on holding Volume Down.
At GRUB press `c`, enter `configfile /mirror.cfg`, then press Return.

* Wait five seconds for automatic Wi-Fi and cameras through `work.cfg`.
* Press `a` within five seconds for **Mirror**. Choose macOS, sign in
  promptly and keep Camera closed. This branch has no automatic radio
  start. Require `./orchard check-fusion-boot` to report `mirror.cfg`.
  Follow the [test order](#test-order), checking the panel and indicators.

**Physical Owner results.** The three UUIDs and login matched. An exact
GP106 A1 read restored PCI state. The host survey released all 12 pages.
Engines needed initialization. After 2,884 ms including helper startup,
the board reported `unrecognized-and-released` with `duplicate-image`.
An independent check confirmed the handoff to camera mapping. No PMU
read, firmware execution, CUDA or VRAM capacity result.

The camera host check passed and the sensor phase was sealed without
capture. The radio host check passed. Marvell matched and entered
controller startup, then reported `station handoff stopped: open owner`.
No attached controller before timeout. Recorded the boot veto without
retry. No upload, association, Bluetooth or second-role survey. No AWDL
interface. The independent en1 route remained present.

Only the [board reader](NVIDIA-RESEARCH.md#full-window-comparison)
and [radio](NATIVE-WIFI.md#live-pci-selection) executables differ from
Owner. Run each build twice in the private checkout. Use the resulting
four independent directories in this order:

```sh
bash scripts/build_gp106.sh mirror
bash scripts/build_marvell.sh native-board-mirror
python3 -B tools/stage_owner.py --mirror prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py --mirror review
python3 -B tools/stage_owner.py --mirror check
```

`check` is read-only and requires the separate one-time `publish` step
to have finished on the verified Kingston. Never rerun publication to
resolve an interrupted readback. The separate peer controller is not
installed by these commands. The station alone cannot do AirDrop.

**Verification on 24G720.** Two independent builds per driver matched.
Checked 326 GPU imports, 941 radio imports, and the unchanged camera's
386 Apple and three serial imports. All 505 project tests passed with
the local rehearsals enabled. Seven automatic/manual GRUB cases passed
in the VM. The seven Orchard menu tests passed before staging the new
menu for next login with a backup. Daily Wi-Fi power at login was on.
The Kingston installer verified the 391-file Mirror profile, previous
Owner and automatic entries, 1,042 recovery files and rollback helpers.
No change to internal EFI. See [Span](#span) for the physical Mirror result.

## Station owner

**2026-12-18, Owner (previous).** Use ordinary internal macOS for daily automatic
Wi-Fi. For the manual test only, with work saved, shut down fully.
Leave the base, charger, independent network and verified Kingston
connected. Hold Volume Down on power-up. At GRUB press `c`, enter
`configfile /owner.cfg`, press Return, then choose:

* **Wait five seconds** for the existing automatic work loader.
* **Press a** within five seconds for Owner. Sign in promptly and keep
  Camera closed. The built-in radio is off until the manual radio phase.

Require `./orchard check-fusion-boot` to report **owner.cfg**. Follow the
[attended order](#test-order), stopping at any unexpected transition.
The new reader, existing audit camera and new radio must match together.
An unrecognized ROM with confirmed release is not a reason to retry or
to execute firmware. Record the layout refusal. If the controller fails
to attach, do not submit another request.

**What happened on physical Pace.** The fresh observer took several
seconds to replace the previous login's report. The GTX returned the
GP106 A1 identity and released 12 direct host pages under a private
mapper. Engine inspection found initialization necessary. For the first
time in this comparison the second ROM pass completed: the board
request took 3,406 ms including process startup. The result was
`unrecognized-and-released`, not a decoded layout. PCI state was restored
and an independent observation authorized only camera mapping. Neither
the PMU sample nor CUDA execution happened.

The camera host mapping passed and the unused sensor phase closed
without a capture. Marvell's host mapping passed. The kernel reported a
matched probe and entered controller startup; the controller was absent
at the completion deadline. The gate remained in `matching` with the
ready marker and mapper parent. No firmware upload, Wi-Fi association,
Bluetooth or Apple peer test followed. No AWDL interface was present.
The trial was stopped for that boot. This happened before authentication.

Owner changes only the [PCI owner check](NATIVE-WIFI.md#controller-ownership)
and [board reader](NVIDIA-RESEARCH.md#initialization-directory) binaries
relative to Pace. No internal EFI or loader change. See the [live
result](#mirror) above. The station can survey two firmware address roles and clocks;
it still has no Apple peer data path. Do not claim AirDrop discovery
or transfers, CUDA support or usable VRAM from this profile.

On the qualified private checkout produce two independent builds each
with `bash scripts/build_gp106.sh owner` and
`bash scripts/build_marvell.sh native-board-owner`. Then:

```sh
python3 -B tools/stage_owner.py prepare "$GPU1" "$GPU2" "$RADIO1" "$RADIO2"
python3 -B tools/stage_owner.py review
python3 -B tools/stage_owner.py check
```

Only the separate `publish` action adds the shortcut once. The final
`check` above is read-only and expects the entry to exist. The automatic
work loader, prior Pace entry and complete recovery kit must verify.
The seven `--owner-menu` VM cases check both menu choices and saved
variables, not the Surface's actual PCI lifecycle.

**Owner verification, 2026-12-18.** Both drivers matched across two
independent builds each. The 502-test suite and seven menu cases passed.
After publication the Kingston check verified all 391 Owner files,
1,042 recovery files and the rollback helpers. This verifies the USB
contents, not an Owner boot or either new driver on hardware.

## Timed board comparison

**2026-12-18, Pace (previous).** For daily automatic native Wi-Fi use ordinary internal
macOS with the Kingston disconnected at power-on. For attended testing
only, save work and fully shut down. Keep the base, charger, independent
network adapter and verified Kingston attached. Hold Volume Down while
powering on. At GRUB press `c`, enter `configfile /pace.cfg`, press Return:

* No key for five seconds: automatic **work** station and cameras, no GTX test.
* Press `a` within five seconds: manual **Pace** diagnostics, Wi-Fi initially off.
  Choose macOS and sign in promptly. Keep Camera closed and both lights off.

Check `./orchard check-fusion-boot` for **pace.cfg** before any device request.
The observer requires the new GPU UUID and timing marker, the audit camera,
and the retained station together. If the GTX is missing, login is
unconfirmed, or a check fails, stop. Do not use a different boot's report.
The [existing order](#station-or-board-audit) still applies. An untouched
GPU can be retired via `station-only` **before** identification, never
as a fallback from a failed inspection.

**Physical Link result.** Identification returned GP106 A1 and restored
PCI state. The host mapping test released twelve distinct pages. Engine
inspection reported `init-needed-and-released`. Board inspection then
stopped at `rom-compare` / `deadline` with `size-not-confirmed` and
`postconditions-observed`. No retry, radio attach or GPU compute.
On a subsequent login the Link camera and radio drivers were loaded
but no GTX was enumerated under the base bridge. The cause is unknown.

Pace changes only the [GTX reader](NVIDIA-RESEARCH.md#separate-rom-pass-limits)
in the 391-file Link profile. It does not implement VRAM initialization,
CUDA, AWDL or AirDrop. See [the subsequent hardware result](#station-owner).
Two independent `bash scripts/build_gp106.sh pace` builds matched.
The private packaging steps on the recorded host are:

```sh
python3 -B tools/stage_pace.py prepare "$FIRST" "$SECOND"
python3 -B tools/stage_pace.py review
python3 -B tools/stage_pace.py check
```

`check` is read-only and expects a prepared Kingston. Only the separate
`publish` action adds an entry. It refuses replacements, validates the
previous Link and automatic work loaders, and checks the recovery kit
and volume identities again after publication. The seven `--pace-menu`
virtual boots tested the timeout, manual choice, saved variable cases
and return path, not real GPU, camera or radio operation.

**Verification on 24G720.** The 500 Python tests passed with the local
rehearsals enabled, as did all seven offline Wi-Fi menu tests. The
updated menu is staged for the next login with a backup. The ordinary
Wi-Fi power preference is on. A read-only AirDrop check on the
unconfirmed boot found no unique Marvell port. No `awdl` interface
was present. An iPhone or iPad transfer is still untested.

At this login macOS mounted the two Ubuntu volumes at overlapping
paths. Path-based checks stopped before any USB write. Both volumes
were unmounted without force by filesystem ID after checking device
identity and open files. The inaccessible Kingston mount had to be
remounted too. Both Spotlight services were running again afterwards.
The Kingston and read-only internal recovery volume then passed the
separate device checks. Do not infer identity from a mount name or
reuse a disk number from another boot.

**Kingston readback, 2026-12-18.** The additive publication completed.
All 391 Pace files and the shortcut matched. The earlier Link and work
entries, the 1,042 recovery files and the rollback helpers verified
afterward. No internal EFI change or physical Pace boot was performed.

## Retained radio handoff

**2026-12-18, Link (previous).** Use ordinary internal macOS for automatic native
Wi-Fi. For the original Link test only, follow the [startup](#startup)
precautions. With work saved, use a full shutdown, keep the base,
charger, Kingston and independent en1 attached. Hold Volume Down when
powering on. In GRUB press `c`, enter `configfile /link.cfg`, press
Return, then press `a` within five seconds. Choose macOS and sign in
promptly with Camera closed. Without `a` the menu selects the existing
`work.cfg` loader, **not** the experiment. No saved default changes.

Require `./orchard check-fusion-boot` to identify **link.cfg** and the
initial choice of `identify` or `station-only`. The manual entry deliberately
does not start the firmware. The [audit sequence](#station-or-board-audit)
is unchanged. Choose `identify` for an attended GTX check first, or
`station-only` to retire the untouched GTX and prioritize Marvell. Each
step requires the previous release. A blackout, change of power, failed
request or incomplete release ends the experiment for this boot.

Compared with `audit.cfg`, only the Marvell executable differs. The new
[handoff](../trials/native-handoff.patch) requires a four-byte zero
selector and no parent before the first open. After mapping it accepts
the missing selector **only** with the original live mapper, endpoint
and confirmed claim. It checks the provider at probe and on either side
of the controller open and bind. Login requires both the new gate marker
and the exact three driver identities. Old profiles keep the old checks.
The station measures firmware address roles and timing, not AWDL discovery.
The GTX diagnostic reads identity, memory mapping, engines and conditional
board layout, not CUDA. The separate cold-copy worker is not installed.

On the recorded private checkout, after two fresh
`bash scripts/build_marvell.sh native-board-handoff` builds:

```sh
python3 -B tools/stage_link.py prepare "$FIRST" "$SECOND"
python3 -B tools/stage_link.py review
python3 -B tools/stage_link.py check
```

`check` is read-only and requires an already prepared USB. The separate
explicit `publish` action adds the profile and shortcut once. It requires
the exact older audit and automatic loaders and the verified recovery kit.
It refuses to replace an existing entry. This is not a general installer.
The `--link-menu` test in `tools/check_mapper_vm.py` passed seven virtual
boots, including automatic return. Physical startup subsequently passed;
the [board timeout](#timed-board-comparison) blocked radio attachment.

**USB and login checks, 2026-12-18.** After the new entry was written,
the 12-second volume query timed out. No second write was attempted.
A separate read-only `check` confirmed the same Kingston, 1,042 recovery
files and rollback tools, earlier entries, 388 work files and the 391
Link files. The two station builds matched, including the UUID and
all 941 radio imports. All 497 Python tests passed with the private
rehearsal and kernel checks enabled. The updated menu passed its seven
offline tests and was staged for next launch with a verified backup.
The regular Wi-Fi power preference remained on. No internal boot change,
GPU request, camera exposure or live peer test.

## Station or board audit

**2026-12-17, previous Kingston profile.** See the later
[attachment failure](#direct-test-shortcut). Two separate builds of the GPU, camera, station and request
helpers matched. All 428 Python tests including the local kernel and
five private rollback exercises passed. The seven virtual GRUB boots
checked timeout, explicit selection, retained settings and return.
The USB installer read back the new 391 files, 388 automatic work files,
both earlier 391-file profiles, the 385-file native reference and
1,042 recovery files with the rollback helpers. It did not modify
internal startup. These results do **not** verify a radio, a camera
stream or a GPU operation on this new profile.

**24G720 only.** This is an optional extra menu, not a replacement for
the internal boot or any existing shortcut. For automatic Wi-Fi, start
ordinary macOS or use [work.cfg](FIELD-GUIDE.md#automatic-usb) on the
verified Kingston. At `configfile /audit.cfg` the five-second default
also selects that exact **work** loader. Do not press A for daily use.

Only the second entry, **Wi-Fi or GTX checks - manual startup [A]**,
uses the new drivers. Follow the [physical precautions](#startup) with
the base, charger, recovery USB and independent en1 attached. Sign in
with Camera closed. The original login observer must confirm all three
driver UUIDs, the typing guard and a fresh idle state. Require
`./orchard check-fusion-boot` to show `audit.cfg` and both initial
choices. This boot is not authorized by a successful check of any
other profile. No device request runs at login.

Choose one initial action from the [attended terminal](#test-order):

| Intent | First action | Effect |
| --- | --- | --- |
| Prioritize Marvell and passive IR | `station-only` | Irrevocably decline the unused GTX identity request for this boot. No PCI open, BAR read, power change, image capture or radio start. |
| Diagnose the GTX | `identify` | Spend the same choice on identification. A partial or failed GPU request can never take the other path. |

On the station path require `unused-and-retired` with no hardware
evidence and `map-camera` as the **only** next step. The two companion
drivers check this state independently. To skip infrared, seal the
unused sensor phase after the camera mapping. Only after that can
the radio mapping, attachment and single firmware request be tested.
This still requires local checks between individual actions; never
script a chain. Power changes, a failed cleanup, stale results or a
per-boot stop cannot be converted to a retirement. No GPU result is
reported on this path.

The GTX, camera and station phases validate ownership of DMA mappings.
Selecting all three drivers does not mean they can all be started at
login. The next phase needs proof of release from the preceding one.
An idle screen or an earlier successful PCI read is not such proof.

On the GTX path follow the same inventory order. If initialization is
needed, `inspect-board` uses the [bounded layout audit](NVIDIA-RESEARCH.md#bounded-layout-audit).
An error is terminal even if a cleanup label looks good. Use
`./orchard gpu` to read the failure and record the stop. A completely
released survey can hand off to the camera phase. **Neither path**
boots the PMU, runs CUDA, creates an AWDL interface or authorizes a
peer. The [station role](NATIVE-WIFI.md#station-role-survey) and
[timing](NATIVE-WIFI.md#station-receipt-survey) observations are separate
from Wi-Fi association and real iPhone transfers.

### Direct test shortcut

**2026-12-18, radio attachment blocked on Max.** On the Surface the
station-only retirement, camera map, seal and radio map all succeeded.
Attachment returned an error before firmware upload. The provider had a
device mapper (`iommu-parent`) but no longer had `iommu-selection`.
The shipped audit gate requires a four-byte zero selector even after
mapping. This condition alone prevents attachment; the exact kernel
return code was not logged. No retry. Use ordinary macOS on AC for daily
devices. Neither a Wi-Fi password change nor toggling AirDrop fixes this.

The isolated source check is
`bash scripts/check_radio_handoff.sh <native-board-audit-build-directory>`.
It builds a disposable controller object. The candidate keeps the initial
selector check, then verifies the same retained mapper and endpoint at
handoff, probe and start. A failed claim cannot confirm the handoff.
The object compiled and host lifecycle tests passed. The full build is
now separate in [Link](#retained-radio-handoff); the original audit,
Max and normal drivers remain unchanged. Do not synthesize the missing property.

With the [physical precautions](#startup) in place, use
`configfile /max.cfg` from the Kingston GRUB prompt. No A key.
This explicit choice goes straight to the loader at
`/SB2/audit/OpenCore.efi`. The OpenCore picker still has its five-second
timeout. The [manual checks](#test-order) report **audit.cfg**, because
it is the same profile. No new identity, request, firmware startup or
different order of operations is implied. The typing guard is present.
The station, camera and GTX requests are still manual. Use `work.cfg`
for automatic station startup, not `max.cfg`.

On 2026-12-17 the [installer](../tools/stage_max.py) added only
`max.cfg` to the already prepared Kingston. An independent
`python3 -B tools/stage_max.py check` verified the shortcut, both existing
menus, 391 audit files, 388 work files and 1,042 recovery files plus
rollback helpers. This is USB readback, not a physical test. The original
GRUB, normal boot and `audit.cfg` timeout are unchanged.
On the recorded private setup only, `publish` in place of `check`
requires both existing profiles and refuses to overwrite a shortcut.

### Private staging

Use separate builds of `scripts/build_gp106.sh audit`,
`scripts/build_camera.sh mapped-audit`,
`scripts/build_marvell.sh native-board-audit` and
`scripts/build_fusion_helper.sh` with the previously reviewed private
inputs. Build commands are not installation commands. On the original
checkout, with the recorded extended board reference:

```sh
python3 -B tools/stage_audit.py prepare "$GPU" "$CAMERA" "$RADIO" "$HELPERS"
python3 -B tools/stage_audit.py review
```

The candidate changes only the configuration, GPU plist and three
driver executables among 391 files. The local request pair stays off
the USB. The two previous profiles, the daily fallback, the complete
rollback inventory and the old shortcuts must still pass readback.
Only a separate `publish` on the verified medium adds the entry;
`check` verifies it without installing anything. Never copy a private
EFI to another machine. The VM command accepts `--audit-menu` with
the existing [GRUB test inputs](NVIDIA-RESEARCH.md#grub-path-check).

## Extended timed menu

**2026-12-17, 24G720, manual branch stopped. Do not repeat.**
On the 10:22:45 (UTC+8) boot, the correct profile, Type Cover guard,
AC, en1 and independent recovery were confirmed. The owner confirmed a
stable local display after identification. GP106 A1 returned the expected
BOOT0; the PCI command was restored. The private device mapper qualified,
the training image passed and all 12 direct host pages were released.
Inventory returned `init-needed-and-released`. This is not a GPU submission.

The subsequent one-shot board request returned `read-not-confirmed`.
This driver combines read, validation and final release errors in one
status. The earlier decode-restored property belongs to identification,
not this request. No board layout, PMU capacity or clean final release
can be inferred. The per-boot stop was recorded and checked (exit 77).
No camera, radio, Bluetooth firmware, clock or peer action followed.
This is why selecting **All devices** did not turn Wi-Fi on. Use ordinary
macOS or the [automatic USB setup](FIELD-GUIDE.md#automatic-usb).

On a stopped combined boot, `./orchard startup` and `./orchard gpu`
can display the existing board failure without opening the controller.
The startup check compares two registry snapshots against the same
login, boot and PCI instance. The earlier PMU driver has only a combined
failure label; it cannot identify the failed substep. Only the audit
driver supplies the finer error and cleanup categories. Do not interpret
a restored identity read as confirmation that a later request released.
Both tools returned 77 on the original stopped boot, with the same
unconfirmed board message. Do not reset Wi-Fi settings, forget a network
or try a different password to start a missing controller. No diagnostic
here removes the per-boot stop or makes a new hardware request.

**Bluetooth on the stopped boot.** No Marvell USB controller appeared.
The service could be running at one instant and still be restarting.
An aggregate 25-second log sample saw two Bluetooth processes and USB
transport initialization failures. A separate
`./orchard bluetooth --seconds 45` check observed two additional
launches with a nonzero last exit (status 2). No controller reset,
pairing change or service restart was requested. This does not establish
the cause of a stall or a panel blackout. Thermal throttling was also
observed with the compiler paused.

After an automatic station boot, check the controller and the launch
counter together. A stable counter with a visible USB function is a
prerequisite, not evidence of AirPods playback or AirDrop. Do not reset
pairing records when the USB function is absent.

The following describes how the historical profile was constructed.

**Ordinary startup is unchanged.** On the original Surface only, after
`check-pmu` passes for the inserted Kingston, `configfile /next.cfg`
opens the same five-second menu as [go.cfg](#timed-menu). It does not
change startup disk, firmware boot order or the internal OpenCore.

| Selection | Expected result |
| --- | --- |
| Wait five seconds | The original `SB2/native` automatic Wi-Fi, Bluetooth and dual RGB camera loader. No GPU experiment. |
| `a` while the menu is visible | `SB2/next` with the direct mapper, 12-page host check, engine survey, conditional ROM and power-controller report, Type Cover guard, mapped RGB and passive IR, radio timing and second-role survey. |

For the second choice use the attended conditions below. Leave the
independent network connected, Camera closed and both indicators off.
Check the physical display, keyboard, drag, gestures and releases first.
Require `./orchard check-fusion-boot` to show **next.cfg** and **identify**
before any request. A previous stop or another name is not clearance.
The startup job observes only. No simultaneous camera, GTX and radio
initialization. The Wi-Fi icon can be off until the manual radio stage.

Follow the [test order](#test-order). If the first map succeeds, the
driver must report the direct mapper and release all twelve additional
pages. The engine survey determines whether the firmware layout can
be inspected. Only a known layout permits a PMU reading. A reset, busy
or undersized controller ends GPU work. Missing, changed or contradictory
evidence blocks the handoff. A fit is a size comparison only. No action
here starts firmware on the GTX, runs a CUDA kernel or brings up AWDL.
Use the read-only `./orchard gpu` report and check the screen between
steps. Stop on any blackout or uncertain release. Do not repeat a request.

### Preparing the entry

Use the four builds from the [PMU rehearsal](#read-only-pmu-rehearsal).
The new commands are separate from both the temporary rehearsal and
the existing `go.cfg` path. Run as the signed-in desktop user:

```sh
python3 -B tools/stage_lease_all.py prepare-pmu "$GPU" "$CAMERA" "$RADIO" "$HELPERS"
python3 -B tools/stage_lease_all.py review-pmu
```

Both run locally. Check the original profile first, match all three
driver UUIDs against the login observer and verify the two dedicated
command binaries. The existing helpers are not replaced. Only after
review, the explicit `publish-pmu` action can add the new menu and
391 files to the original, verified Kingston. It refuses an existing
destination. Run `python3 -B tools/stage_lease_all.py check-pmu`
independently for readback. This also requires the prior `go.cfg`,
native, earlier entries, recovery payload and rollback helpers.
Do not distribute EFI copies, firmware or machine-specific inputs.

**2026-12-17, host evidence.** The login decoder agreed with the
[driver predicate](../gpu/gp106/PmuReport.h) on 21,648 input combinations.
The focused suite passed 60 tests. The virtual GRUB fixture with
`--next-menu` passed seven boots including timed return to the daily
loader; the saved synthetic argument was unchanged. This is not a
physical Surface boot or a hardware result.

## Timed menu

For ordinary startup use internal macOS, no command. After verified
publication to the original Kingston, `configfile /go.cfg` is one
additional GRUB menu, not a change to firmware boot order.

| Choice | Startup behavior |
| --- | --- |
| Wait five seconds or select the first entry | Chainload the existing `SB2/native` loader. Sign in promptly on AC for the normal native Wi-Fi attempt, Bluetooth provisioning and dual RGB cameras. |
| Press `a` or choose **All devices** | Chainload `SB2/go`. The GTX, cameras and station must be checked in order. Keep en1 connected. No automatic firmware, capture, GPU or peer traffic. |

The selector does not save the selection or fall back to a hardware
test on failure. A normal login is not a test login. For the manual
choice only, use a cold start with work saved, the physical screen
visible, AC and base attached, both camera lights off and local
recovery available. Keep the viewer closed. Verify the actual boot
with `./orchard check-fusion-boot`. Require `go.cfg` and `identify`
at first sign-in; `./orchard startup` deliberately returns 77 here.
If the display goes black or a request fails, stop for this boot. A
display refresh does not authorize retrying the failed test.

The manual choice adds a retained device mapper to the power-aware,
board and engine reader, the typing guard, mapped RGB and passive IR,
the station receipt clock and second-role survey. The mapper check
distinguishes a private mapper from a registered one. It still rejects
the system mapper or a different object at the next open. An early
host build leaked one reference in a concurrent shutdown test. That
private build was rejected before USB publication. The replacement
pairs publication and removal with atomic exchanges, including when
removal saw no object. A fresh boot is required to change kernel code.
These checks do not initialize a cold GPU or send an AirDrop file.

On the exact original checkout and OS build, build with
`bash scripts/build_gp106.sh lease`, `bash scripts/build_camera.sh mapped-lease`
(see [camera inputs](CAMERA.md)), `bash scripts/build_marvell.sh native-board-lease`
and `bash scripts/build_fusion_helper.sh`. Keep the four output paths.

```sh
python3 -B tools/stage_lease_all.py prepare "$GPU" "$CAMERA" "$RADIO" "$HELPERS"
python3 -B tools/stage_lease_all.py review
```

These steps use private, machine-specific references. Only the explicit
`publish` action adds the new entry to the original removable drive.
It requires the daily jobs, a verified read-only installed Ubuntu
volume separate from the USB, the original recovery files and unchanged
earlier entries. Run `python3 -B tools/stage_lease_all.py check` for an
independent readback. Do not use a partial check or reuse these private
files on another machine. The `--choice` option in the GRUB VM fixture
checks both the automatic timeout and manual key with synthetic
observers. It does not boot macOS or access the GPU.

**2026-12-16, 24G720, before the first physical boot.** Two independent
builds of the replacement components matched. The focused host suite
passed 58 tests. Seven synthetic GRUB boots exercised both choices and
left the saved test argument unchanged. The Kingston publication verified
the new 391-file test tree, the existing 385-file daily tree, earlier
entries and 1,042 recovery files plus rollback helpers. The installed
startup check passed with the previous boot still stopped. This is media
and startup configuration evidence, not an observed login, an AirDrop
transfer, or a successful GTX memory allocation.

## Read-only PMU rehearsal

**2026-12-17, temporary copy only.** The existing `go.cfg` uses
the retained mapper reader. A separate build combines the
[host-page survey](NVIDIA-RESEARCH.md#direct-copy-page-survey) and
[PMU limits](NVIDIA-RESEARCH.md#comparing-pmu-capacity-2026-12-17)
with both mapped camera and station companions. This checks more
prerequisites in one profile. It does not initialize the chip,
program its interrupts or clocks, or authorize a CUDA submission.

Use the same private checkout and pinned camera inputs as above.
Keep the fresh build directories in the order shown:

```sh
bash scripts/build_gp106.sh pmu
bash scripts/build_camera.sh mapped-pmu
bash scripts/build_marvell.sh native-board-pmu
bash scripts/build_fusion_helper.sh
python3 -B tools/stage_lease_all.py rehearse-pmu "$GPU" "$CAMERA" "$RADIO" "$HELPERS"
```

The final command verifies the old profile first. In a temporary
private tree it adds three markers to the GTX endpoint, replaces
the GPU executable and plist and the two companion executables, and
checks all 391 files. The other 386 are unchanged. Neither helper is
invoked. No shortcut, disk write to the ESP or USB, helper replacement,
new boot authorization or login observer change. Do **not** substitute
these components into the working menu by hand.

The [shared release check](../fusion/BoardGate.inc) requires the same
retained provider, matching markers, a complete twelve-page release,
power window, policy and a consistent terminal report. Reject a stale
size or PMU word, a missing pre-OS requirement, a partial report or
an inactive provider. Even a valid rejection by the PMU can report
released resources. This is not a successful firmware start; obey the
stop result from the request helper. A camera or station cannot start
an operation just because this predicate is true.

On 24G720 the original and rehearsal GPU bundles resolved 325 and 326
imports respectively. Both combined checks matched 386 Apple and
three serial imports for the camera and 941 for the station. The
station build checked 577 C++ and 895 MLAN stack frames. The combined
gate grew from 136 to 184 bytes; each variant has its own check.
The temporary tree passed the baseline OpenCore comparison and was
removed. These counts are not hardware measurements.

## All Devices

**Original experimental entry, stopped 2026-12-16.** Do not retry
`all.cfg` or chain older profiles. The following records refer to
the original, unchanged entry, not the manual option in `go.cfg`.

**First all.cfg login, 2026-12-16, 24G720.** The observer and the
read-only preflight agreed on `identify`. The viewer and active extension
were both build 11. PCI enumeration showed GP106 A1 at 8 GT/s x4, with
no physical identity request on this boot. There was no station port,
Bluetooth USB device or `awdl0`. The USB-only check verified the profile,
but the two Ubuntu paths resolved to one mount. No hardware test followed.
The automatic Wi-Fi and camera setup on ordinary macOS was not changed.

**Later on this same boot:** the owner reported a black panel after
display idle. A [single mode refresh](references/DISPLAY-WAKE.md#all-devices-idle-wake-2026-12-16)
restored the visible desktop. The per-boot stop was recorded and verified
before any hardware trial. Do not try to advance from `identify` on this
boot, even after logout.

**Next attended cold boot, 2026-12-16.** After independent recovery and
power checks, GP106 returned BOOT0 `0x136000a1` from the physical BAR.
The driver restored the original PCI command (zero) in D0. The next
single request returned `no-device-specific-mapper` before allocating
the training image. Capacity stayed at `awaiting-memory`. The stop was
recorded and a read-only check returned 77. No camera, firmware, radio,
engine or CUDA request followed. The [later panel wake](references/DISPLAY-WAKE.md#second-all-devices-wake-2026-12-16)
was recovered without a reboot. Do not retry on the original all.cfg.

`./orchard startup`, `./orchard gpu`, `./orchard cameras` and
`./orchard airdrop` distinguish this profile from `fusion.cfg` using
the station-video marker. An incomplete or stopped observation does not
establish either profile. Station publication alone is not proof of a
Wi-Fi join or a working peer link.

This does **not** fix the [black panel](references/DISPLAY-WAKE.md#fusion-identification-2026-12-16).
The GTX and Intel drivers have not changed. No hardware requests after
a display loss or sleep/wake. Keep en1 primary, require independent
recovery, a physically visible display and a person able to recover it.
Check the local panel, AC and temperature before and after every request.
During a short attended session `caffeinate -di -t 900` inhibits idle
sleep without changing persistent power settings. It cannot prevent
all blackouts. Use the per-boot stop below if the screen fails.

The [manual sequence](#test-order) is still one action at a time.
The system does not perform it at login. GTX has to release its resources
before the camera can check its host layouts. Skip IR with `seal-camera`
while the sensor is idle, or finish the attended IR checks first. The
radio still requires a sealed camera, its own mapper and manual firmware
startup. A menu alone does not establish a connection. Neither a verified
GTX inventory nor a station clock establishes CUDA or AirDrop.

Only on the new profile, after a verified Wi-Fi join and with both
lights off, `python3 -B tools/trial_fusion.py resume-color` can permit
the signed camera extension to request RGB streaming again. No picture
is taken by the handoff. The same Marvell controller must keep its
dedicated mapper, different from the one used for the camera. The
driver checks that distinction during allocation, before bus mastering
and while receiving frames. IR and GPU remain closed. Video after the
handoff is unverified until tested with both real cameras. No automatic
restart or retry after a refusal.

Build the isolated variant with `bash scripts/build_camera.sh mapped-station`
using the [camera inputs](CAMERA.md), then `bash scripts/build_fusion_helper.sh`.
The original private checkout and exact earlier combined trial are
required. `python3 -B tools/stage_all.py prepare "$CAMERA_BUILD" "$HELPER_BUILD"`
validates a private copy. Only the explicit `publish` action adds a new
entry to the verified removable Kingston. It never replaces an entry.
`python3 -B tools/stage_all.py check` verifies it without writing.
It looks for separate mounted Ubuntu volumes, including numbered paths
such as `/Volumes/ubuntu 1`. For nonstandard mount names use
`check --volumes "$KINGSTON" "$INSTALLED"` in that order. The second
volume must already be mounted read-only. Device numbers, the actual
mount points, both buses and the backup manifest must match. Alternate
paths are never inputs to `publish`.

On a case-insensitive filesystem, `Ubuntu` and `ubuntu` can both open the
USB drive even when Disk Utility lists two devices. To check **only** the
USB profile, run `python3 -B tools/stage_all.py check --usb-only "$KINGSTON"`.
Status 77 means partial verification only. It does not clear the recovery
requirement, unmount anything, change Spotlight settings or start a device.
Never force an unmount to make a test proceed.

Use the isolated GRUB fixture with `--all-devices` instead of `--fusion`.
For automatic everyday networking, start internal macOS without any CFG.

Two independent builds matched. The kernel dependencies resolved to
the same 386 Apple and three serial camera imports. The offline handoff
test accepted one valid transition and rejected 23 inconsistent states.
Seven virtual firmware boots selected the expected observer and retained
the original synthetic boot argument. None of these checks is evidence
of physical capture, Wi-Fi, a peer transfer or GPU execution.

### Board reader rehearsal

**Private revision 2, not on the Kingston.** The existing `all.cfg`
uses the inventory driver. This [separate rehearsal](../tools/stage_board_all.py)
keeps that shortcut and prepares a different private tree. There is no
publish command. Do not overwrite a booted profile or assume this
revision is active from its name.

The goal is to avoid another restart just to check whether this GP106
exposes its [board ROM](NVIDIA-RESEARCH.md#if-the-card-needs-initialization).
It does **not** initialize the card, run CUDA or turn on Wi-Fi. The
reader requires a separate attended invocation and can access the
device only if the inventory shows a clear initialization marker. Do
not run after any blackout or partial release.

| Inventory result | Eligible next phase on revision 2 |
| --- | --- |
| Size and engine masks confirmed | Camera mapping. No ROM request. |
| Engine table unknown but device released | No more GPU work. Camera mapping only after physical checks. |
| Initialization needed, PCI restored, board reader waiting | Separate `inspect-board` only. The camera and radio must wait. |
| Any ambiguous or incomplete result | Stop. No repeat. |

The [companion predicate](../fusion/BoardGate.inc), [local helper](../fusion/GpuHandoff.h)
and [observer](../tools/fusion_state.py) require a terminal state. On a
successful layout read the report contains only a version, number of
images and PRE_OS presence. A shadowed ROM, absent header or unrecognized
layout with a verified release means status 77, not a usable ROM. Never
change the shadow setting. The app and helpers cannot provide a ROM,
select a PCI address or start a GPU program. The older inventory-only
profile cannot use the new helper.

Use the same pinned private inputs as the original `all.cfg`, including
the [signed camera extension and sensor sources](CAMERA.md). Build each
component independently and use its printed output directory:

```sh
bash scripts/build_gp106.sh board
bash scripts/build_camera.sh mapped-board
bash scripts/build_marvell.sh native-board
bash scripts/build_fusion_helper.sh
python3 -B tools/stage_board_all.py prepare "$GPU" "$CAMERA" "$RADIO" "$HELPERS"
python3 -B tools/stage_board_all.py check
```

Two independent builds matched on 24G720. Five of the 388 files differ:
the GPU property list, three driver executables and configuration. Only
the board marker changes in the configuration. The GPU resolved 324
imports. The radio and camera retained their original sets of 941 and
389 imports. No new validator findings. The login observer requires all
three matching executable UUIDs and the station-video markers. None is
added to the automatic station or standalone GPU allowlist.

The [host tests](../tests/fusion_board.mm) compared helper and kernel
decisions, including all 289 engine-mask combinations. The new
[camera test](../tests/station_video.cpp) reproduced acceptance of a
changed Wi-Fi PCI client after acquisition. This revision retains the
three registry identities and checks the station's client, properties
and system mapper around the retained mapping check. The test rejects
36 bad attachments and 25 subsequent changes, and verifies reference
release. These are simulated registry changes, not proof of streaming
alongside a live radio. The original station video build is unchanged.

### Receipt and typing rehearsal

**Private revision 3, 2026-12-16.** The boot name is still `all.cfg`.
The running entry and Kingston remain revision 1. This separate local
copy builds on the [board rehearsal](#board-reader-rehearsal). Only the
station executable and configuration change among existing files. The
three added files form a signed standalone [Type Cover trial](DAILY-USE.md#type-cover-compatibility-rehearsal)
for exactly Darwin 24.6.0. The original nested plugin, Intel graphics,
camera, IR, Bluetooth and GPU payloads remain intact. No daily promotion.

Use the original checkout with the verified private board revision and
daily reference. Set `RADIO_BUILD` and `COVER_BUILD` to the output
directories of the two build commands, not their kexts:

```sh
bash scripts/build_marvell.sh native-board-rx
bash scripts/build_typecover.sh --compare
python3 -B tools/stage_receipt_all.py prepare "$RADIO_BUILD" "$COVER_BUILD"
python3 -B tools/stage_receipt_all.py check
```

There is no publish or boot action here. The [rehearsal](../tools/stage_receipt_all.py)
verified the 391-file copy, helper, unchanged inherited validator
findings, stock schema projections and kernel dependencies. The input
comparison still has 20 unresolved legacy symbols shared with stock.
An attended trial needs independent input and recovery. Confirm ordinary
typing, dragging, four-finger gestures and releases before device tests.
Check wake on a separate run, never across a manual GPU or mapper phase.

The combined observer requires the existing board and camera builds,
the new radio UUID and receipt marker, the exact input plugin UUID and
an active guard marker at login and during checks. For this set only,
the existing manual clock step includes a
[bounded descriptor count](NATIVE-WIFI.md#station-receipt-survey).
No additional clock command, automatic firmware start or AirDrop claim.

### Engine domain rehearsal

This [private revision](../tools/stage_paths_all.py) keeps the same
`all.cfg` name. It adds an [engine domain readout](NVIDIA-RESEARCH.md#engine-domain-readout)
to the existing `inspect-engines` stage. It does not add a boot or
manual operation. Only the GPU plist, GPU executable and configuration
change in the 391-file receipt/typing copy. The camera, radio, keyboard
and their handoff code stay byte-identical. A separately pinned GPU
helper handles all four GPU requests on this build only.

Start with the verified receipt copy above. Set `GPU_BUILD` to the
output directory of the following build, not to the kext:

```sh
bash scripts/build_gp106.sh paths
./orchard verify-gpu --paths "$GPU_BUILD/OrchardGP106Qualification.kext"
python3 -B tools/stage_paths_all.py prepare "$GPU_BUILD"
python3 -B tools/stage_paths_all.py check
```

The observer requires the new marker and driver UUID as well as the
receipt radio, board-aware camera and active typing guard. A missing,
premature or malformed domain report blocks handoff. Older board copies
remain as build references: their firmware version can be interpreted
as negative by macOS. Do not use those copies to qualify a new board.

No publish, login installation, device start or disk selection is
provided here. The current Kingston and normal system do not contain
this reader. It cannot enable the radio or run a GPU workload by itself.

### Second radio role rehearsal

Private revision 5 keeps the same entry name and stage order. It replaces
only the radio executable, radio plist and the radio device properties
in the 391-file domain rehearsal. The GPU, typing guard, camera and
separate helpers do not change. This is a private build check, not an
instruction to replace the everyday Wi-Fi driver.

Start with the verified domain rehearsal. Set `RADIO_BUILD` to the output
directory from the first command. The optional flag selects the new
copy; without it the domain rehearsal remains unchanged.

```sh
bash scripts/build_marvell.sh native-board-roles
python3 -B tools/stage_paths_all.py prepare "$GPU_BUILD" --roles "$RADIO_BUILD"
python3 -B tools/stage_paths_all.py check --roles
```

The [firmware readback](NATIVE-WIFI.md#station-role-survey) is part of
the existing **manual** station start, after GPU and camera handoff.
There is no additional startup task, boot menu, CLI request or access
to a second network. The observer matches the driver, both role markers
and both pre/post observations. A result before start, a missing result
after publication, or an unknown value is not a successful trial. Shared
addresses allow station testing but cannot establish an independent
peer. This is not installed on the Kingston or internal disk's EFI.

### Power-aware rehearsal

Revision 6 keeps `all.cfg`, including the role readback, clock helper,
mapped cameras and typing guard. It changes the GPU executable, plist
and GPU markers, with a separately matched request helper. It adds no
new boot selection, operation or automatic startup task. This is a
private rehearsal only. No driver or boot change happens on the Surface.

Use the same inputs as revision 5, except that `DRAIN_BUILD` is the
output directory of this GPU build:

```sh
bash scripts/build_gp106.sh drain
./orchard verify-gpu --drain "$DRAIN_BUILD/OrchardGP106Qualification.kext"
python3 -B tools/stage_paths_all.py prepare "$DRAIN_BUILD" --roles "$RADIO_BUILD" --drain
python3 -B tools/stage_paths_all.py check --roles --drain
```

The login observer and command helper require `domains-v2` and a live
`drain-v1` window. A [power event](NVIDIA-RESEARCH.md#power-change-during-qualification)
also withdraws the `board-v1` marker required by the camera and radio.
Do not retry or bypass a revoked report. This does not add a sleep or
hot-detach test, solve the earlier blackout or authorize use unattended.

## Original Fusion

**Testing of fusion.cfg paused after a [physical panel blackout](references/DISPLAY-WAKE.md#fusion-identification-2026-12-16).**
Use ordinary macOS. The sequence below is for review only. Do not
repeat it on another boot pending investigation.

**2026-12-16, Intel Surface Book 2, Sequoia 15.7.7 (24G720) only.**
The optional Kingston entry is `fusion.cfg`. It is a separate test profile,
not an installer, not a new default and not a claim of CUDA or AirDrop.
The independent adapter has to stay connected for this whole trial.
For automatic onboard Wi-Fi and the proven color-camera setup, use
ordinary macOS with no GRUB command.

## Startup

Save work, keep the base attached and use AC. Stay at the Surface with
a visible display and a verified recovery path. Close Camera and check
both camera indicators are off. Do not do this from a remote-only session.

1. With the checked Kingston attached, hold Volume Down at power-on.
2. In Ubuntu GRUB press `c`, enter `configfile /fusion.cfg` and press Return.
3. Select macOS at the five-second OpenCore picker. Sign in promptly,
   leave Camera closed, and run `./orchard check-fusion-boot` from this checkout.

The first check must report **identify**. It does not open a camera or
request GPU, firmware or radio activity. A missing login observation,
a changed PCI lifetime or a different trial is a stop, not permission
to infer identity from a menu or an icon. Keep the machine awake and
the separate en1 connection primary. Never detach the base in a trial.
A black panel, loss of remote access, thermal warning, light that stays
on or unconfirmed shutdown is reason to stop. Do not repeat a request
or continue to a different device after a fault.

After a panel failure, use `python3 -B tools/trial_fusion.py --stop`
in the local checkout. This records a boot-specific veto under the
ignored private directory for the coordinated trial tool, not a driver
unload or a way to interrupt an in-flight request. It survives logout.
`./orchard check-fusion-boot` should now exit 77. Never call a helper
directly to get past it. A successful panel refresh does not clear it.

The local tool reserves a separate **pending GTX request** directory
before starting any of the four hardware helpers. Until it sees the
same login and the exact next phase, the other coordinated checks see
a veto for this boot. A timeout, terminal exit or ambiguous reply leaves
the veto in place. A helper exit of 77 is not sufficient: an unavailable
board must also have a confirmed release and only the camera mapping
as the next step. The manual stop can be recorded during a request and
is never removed. These directories are not grants and cannot cancel
hardware already in flight. Do not remove them to repeat a test.

The terminal reports elapsed time around each GPU helper, including
startup and system scheduling. This is not device time or evidence of
a timeout inside the driver. A separate process was terminated inside
the guard in a temporary directory: the same boot stayed blocked and
a different boot was unaffected. No device helper ran in that test.

The Apple Wi-Fi icon can be disabled here. This is expected until the
manual radio phase. The Orchard menu identifies the combined test and
does not scan, join, poll saved passwords or initiate a Bluetooth reconnect.
Use `./orchard wifi` for the current reason. A status of 77 before
publication is not a command to reinstall the radio. On the first check
after login, allow the existing observer to finish. If its report is still
missing or unconfirmed, check the observer rather than editing the record.

To return to everyday operation, shut down normally, disconnect the
Kingston and power on directly. No internal loader, NVRAM setting, boot
order or existing shortcut has to be restored by this procedure.
If a fallback is needed use the [recorded recovery path](FIELD-GUIDE.md).

## Test order

Only use a local, attended terminal on the qualified host. The manual
entry point is `python3 tools/trial_fusion.py`; no argument reports status.
Hardware actions use pinned helpers with an existing local administrator
authorization. The optional Apple switch check runs as the login user.
Never put a password on a command line. Select **one**
action at a time. Check the physical panel, AC, temperature, indicators,
independent link and read-only status between actions. Do not script a
sequence. Some stages intentionally expire.

| Phase | Manual action | Evidence and limits |
|---|---|---|
| Audit only | `station-only` | Alternative to identification before any hardware request. No GTX test this boot. |
| GTX | `identify` | Requires exact GP106 A1 BOOT0 and restored PCI state. |
| GTX | `map-and-release` | Prepares, compares and releases the training image in host memory. Not a kernel launch. |
| GTX | `inspect-engines` | A separately bounded [inventory](NVIDIA-RESEARCH.md#firmware-and-engine-inventory). No writes to VRAM, firmware upload or CUDA. |
| Conditional GTX | `inspect-board` | Only if explicitly listed after inventory. A missing release stops the entire test, even if the earlier identity read restored PCI. |
| Camera | `map-camera` | Opens idle CIO2, checks all five buffer layouts and releases the mappings. No camera light, BAR mapping or sensor request in this step. |
| Optional IR | `ir-pulse` | White indicator only. Physically confirm it came on and went out, and no other light came on. |
| Optional IR | `ir-standby` | Verify standby only after that physical check. |
| Optional IR | `ir-pattern` | Within 60 seconds, verify the OV7251 internal pattern, complete shutdown and lights off. Not an image. |
| Optional IR | `ir-still` | Only with local consent. Follow the on-device prompt and the displayed deadline in [Orchard Camera](CAMERA.md#one-passive-ir-still). One passive image, no IR emitter or authentication. |
| Camera | `seal-camera` | With lights off and no client, close the camera phase for this boot. No automatic transition to Wi-Fi. |
| Audit only | `seal-expired` | Alternative only for a verified unused, expired IR approval. No new exposure. |
| Wi-Fi | `map-radio` | Native gate checks the 8897 host span under its own open. No firmware upload. |
| Wi-Fi | `attach` | Match the native controller, verify a second dedicated mapping and idle controller. |
| Wi-Fi | `start` | A separate firmware request. Confirm the station, Bluetooth power and a first native menu join before measuring timing. |
| Optional audit Wi-Fi | `power-on` | After station publication, before resuming color, if the Apple switch is still off. One unprivileged power check, independent of clock measurement. |
| Color return (station video profiles only) | `resume-color` | Separate attended grant after the station link. No capture or renewed IR permission. |
| Timing | `measure-clock`, later `clock-status` | A single pair of station clock reads. Inspect the result separately. No peer exchange. |

The inventory helper returns 77 for a clear firmware marker or unknown
engine table **even when PCI state has been restored**. Do not repeat
a GPU operation. Where the next step is `inspect-board`, check that
result separately. Only an independent status read that shows the exact
released state and `map-camera` makes the camera phase eligible. A failed
or uncertain release blocks the other devices.

`./orchard gpu` now checks the combined login and two live observations
separately from the isolated compute profile. Until inventory finishes it
reports the pending GTX phase, not a missing driver. `./orchard cameras`
and `./orchard doctor` report the combined camera phase and the viewer
and extension versions. On a released, idle Dock or One camera with
build 11, the command also reads AVFoundation format and processing
controls and checks release again. On other combined paths it returns
77 without probing formats. It never requests a frame. These are
status reports only; use `./orchard check-fusion-boot` for the manual gate.

The RGB paths use the installed signed build 11 extension. Test only
after `map-camera`, while the radio remains detached, with the viewer
and physical lights checked between uses. Opening a color stream cancels
pending IR work. To skip IR, seal directly after the host check or an
idle color check. After a successful pattern it is also possible to seal
without permitting a photo. Do not try to seal partway through an IR test.

**On the current USB, only authorize a still when ready to take it.**
If the local authorization expires unused, the driver can still report
`armed`. This is not permission to open the sensor or start Wi-Fi.
Do not repeat the approval. If skipping the picture, choose `seal-camera`
before authorizing it.

On the manual `audit.cfg` entry (including `max.cfg`), close the viewer,
confirm both lights are off and run `./orchard check-fusion-boot`.
Only if it offers `seal-expired`, run
`python3 -B tools/trial_fusion.py seal-expired`. The tool compares the
same absolute deadline on two reads. The [camera gate](CAMERA.md#unused-ir-approval)
independently checks its private ticket under lock. Expect `expired`,
no remaining deadline, a sealed camera, and `map-radio` as the only
next step. No radio request is made. On any discrepancy, failed
exposure, or earlier driver, stop. This does not clear a GTX failure.

For radio checks leave Camera closed. Standard startup flags are absent.
The combined controller uses the [device-mapped station](NATIVE-WIFI.md#device-mapped-station-candidate)
with the [clock trial](NATIVE-WIFI.md#separate-station-clock-trial) and
a separate binding-18 gate. The older `pair.cfg` host-only client is
**not** injected alongside the network controller. The new gate calls the
same [closed-device check](../radio/mapper/RadioMapper.cpp), requires a
successful release and admits one subsequent attachment. The mapped
controller independently qualifies the live mapper before enabling decode.

After publication use `./orchard wifi` to check CoreWLAN and power,
then `./orchard wifi-link` after a native join. With en1 still primary,
`./orchard wifi-link --https --sustain` requests six interface-bound
checks. It requires a stable port, controller, join and local address.
Only then check `./orchard airdrop` for local prerequisites. A menu item or a
clock value is not evidence of an Apple peer link. This build does **not**
publish an AWDL interface or implement the peer synchronization, channel
schedule and frame exchange. A real iPhone transfer is unverified.
The GPU test does not initialize graphics, run an NVIDIA kernel or enable
`nvidia-smi`. Use ordinary macOS for the daily driver set, not this test.

### Apple Wi-Fi switch on the audit boot

On `max.cfg` or the manual `audit.cfg` entry, if `start` completed and
the Apple switch is still off, check the physical panel and both indicators.
Leave the camera sealed and en1 connected. Run
`python3 -B tools/trial_fusion.py power-on` once from the signed-in
terminal. This is an optional action beside the clock choices; it does
not consume the clock measurement. It cannot attach hardware, clear a
stop or recover missing firmware. Do not repeat an uncertain request.

The [gate](../tools/fusion_power.py) checks the current login, firmware
role result, unchanged controller, native port and station IDs and
records use before invoking the [CoreWLAN helper](../tools/fusion_power.m).
The helper requires one active service with those exact identities and a
stable interface index, never en1. It uses Apple's
[CWInterface](https://developer.apple.com/documentation/corewlan/cwinterface?language=objc)
power setter at most once and requires two on readings. It issues no
scan or join command. macOS can auto-join saved networks when powered.
Recheck the independent route, `./orchard wifi` and `./orchard wifi-link`.
Association, traffic and AirDrop are separate results.

On 24G720 the helper compiled and refused nine invalid inputs without
requesting power. Tests covered both role values, port reuse, wrong
boot and phase, timeout, refusal and repeat prevention. A physical switch
result on this profile is pending. Daily login policy is unchanged.

## Local review

This source tree intentionally excludes machine-specific EFI files,
camera signing identities, firmware blobs and the assembled USB.
The commands below are for reviewing the recorded private inputs on
the same system. They are **not** a general installation recipe.

1. Keep the pinned `compute-inventory` profile, its matching
   `request-qualification` and all the earlier recoverable entries.
   Use the known signed camera extension, Voodoo dependencies and pinned
   OV8865/OV7251 inputs from the camera build. Never use a placeholder team.
2. Build in separate directories. The compiler scripts do not install
   or activate a driver. Use the same new helper build directory for
   both manual commands (station clock and phase handoff). Its
   `diagnose` executable checks the pre-attachment registry only;
   it has no property setter and never authorizes a transition.
3. Prepare a private candidate from those build directories and
   compare it with the reviewed hash set. The stage command with
   `check` only reads the USB. It does not publish or select an entry.

```sh
bash scripts/check_camera_mapper.sh
bash scripts/build_camera.sh mapped-video
bash scripts/build_marvell.sh native-fusion
bash scripts/build_fusion_helper.sh
python3 tools/stage_fusion.py prepare "$GPU_BUILD" "$MAPPED_VIDEO" "$FUSION_RADIO" "$HELPER"
python3 tools/stage_fusion.py review
python3 tools/stage_fusion.py check
```

The separate, explicit `publish` mode refuses an existing target.
It verifies a distinct external Kingston, the installed Ubuntu volume,
an independent route, AC, existing loaders and rollback inputs. It first
copies a temporary folder, checks it, renames it and only then creates
the shortcut with exclusive creation. A failure means stop; never assume
the media is ready from a partial write. The five-second timer belongs
to OpenCore, not to the preceding Surface boot selection or GRUB.

If the system disk listing stalls but both volumes are **already
mounted separately**, the following read-only alternative uses the
two mount points directly. These names are examples from the test
machine, not device identities. Never force an unmount or name a
directory on the macOS system disk as a recovery volume.

```sh
python3 -B tools/stage_fusion.py check --volumes /Volumes/ubuntu /Volumes/Surface-Installed-Ubuntu
```

This mode requires a removable Kingston FAT volume and a distinct,
read-only internal PCI-Express ExtFS volume. It checks the filesystem
device behind both paths, the recorded recovery manifest and all
files, and repeats the identities across readback. Explicit mount
points are refused for preparation and publication. On this boot
the 1,042-file recovery verification passed twice, both paths stayed
distinct, and the 388-file Fusion profile, shortcut and earlier
protected entries matched. No boot files were changed.

## Evidence

- Two clean builds matched for the new radio, camera and request helper.
  On the recorded host the GPU resolved 321 boot imports, the camera
  386 Apple and three VoodooSerial imports, the radio 941. The radio
  retained the nine class sizes and 1,458 local/inherited virtual slots.
  Static stack reports covered 571 C++ and 862 MLAN functions.
- The [camera checks](../scripts/check_camera_mapper.sh) replay five
  layouts, 123 allocations, 18,233 pages and 54,699 segment checks.
  The mapped capture ABI also passed the five layouts and 24 injected
  failures with simulated PCI. Actual DMA still needs a hardware test.
- [OpenCore validation](../tools/stage_fusion.py) required the same
  inherited MOD diagnostics on the private files and clean validation of
  both stock-schema projections. The candidate keeps the private GPU
  trial's variable policy and adds only five driver files and the
  configuration delta. The daily profile is unchanged.
- All seven [isolated GRUB boots](../tools/check_mapper_vm.py) with
  `--grub-dir "$UBUNTU_BOOT" --fusion` returned the expected observer.
  The synthetic disk remained byte-identical and the original stored
  boot argument was still present after each case, including return to
  the control. The VM uses a sample plist, no physical hardware or macOS.
- The Kingston passed both publication readback and a separate read-only
  verification. All 388 files and the GRUB shortcut matched. The 8,079
  pre-existing files under SB2, 20 other shortcuts and the 1,042-file
  recovery check were unchanged. The disposable rollback rehearsal
  restored the known 401-file daily profile and both daily loaders.
- The old physical-v2 boot refused the fusion preflight. Do not promote
  this profile to the internal disk based on build, mock, VM or USB evidence.

## First Fusion logins

**2026-12-16, 24G720.** The first real login failed closed before a
request. The original auxiliary camera module was loaded with zero
references even though the marked CIO2 device had only the mapped
FrontVideo child. The new observer records this exact auxiliary UUID
and version separately. It refuses an attached legacy service, either
client at login, another camera child, a changed module set, or a
different lifetime of any of the seven required registry objects.
The ordinary profiles keep their original checks.

Independently, IOKit returned success and a null iterator for every
absent service tested on this boot. The previous helper called
`IOIteratorIsValid` on the null handle. The [shared absence check](../fusion/ServiceAbsence.h)
handles the successful empty case described in the macOS 15.2 SDK
`IOKitLib.h`, while rejecting failed queries and invalidated iterators.
The [host test](../tests/fusion_absence.c) also checks object releases.
Three local builds of the updated helpers matched. No kext changed.

On the next real boot the login observation and the separate live read
agreed on **identify**, idle camera, locked IR pattern and preview, and
waiting radio. AC, the Intel panel, en1 and the recorded remapping table
passed. The refreshed menu identified the waiting station; the installed
daily jobs and camera release 11 passed their separate file checks.
This is boot and preflight evidence, not GPU execution, camera capture,
a Wi-Fi join or a peer connection.

**First attended identification on that login.** The GP106 returned
BOOT0 `0x136000a1` via the confirmed physical BAR. The original PCI
command (zero) was restored and the device reported D0. The registry
still reported an 8 GT/s x4 link and the same seven lifetimes, with AC,
Intel graphics, closed camera clients, independent en1 and separate
recovery mounts. Two further status reads agreed on `map-and-release`.
This establishes identity only, not initialization, VRAM or computation.

**Stopped on this boot.** The owner subsequently reported a black panel.
One display-only refresh restored the picture and the owner confirmed it.
The new boot veto was applied and the read-only command confirmed refusal.
There was no memory request or camera or station test. Return to ordinary
macOS. See the [timeline](references/DISPLAY-WAKE.md#fusion-identification-2026-12-16)
before planning any further combined experiment.
