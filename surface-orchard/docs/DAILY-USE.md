# Surface Orchard daily-use checkpoint

**December 31, 24G720:** [Retry](FUSION.md#retry) is the next optional
Kingston entry for native AirDrop. Use plain boot for daily use. After
the next-launch helper update on plain boot, an HTTPS request bound
to the Marvell interface returned HTTP 200 without changing the primary
route. The USB Bluetooth controller was present, but Apple's service
did not pass integrity checks. Neither AirDrop delivery nor CUDA was
verified. Camera availability at boot does not switch either sensor on.

**December 29 update:** On [Wake](FUSION.md#wake), both native Wi-Fi and
Bluetooth worked after boot. [Join](FUSION.md#join) also passed the
[radio startup checks](#join-files) on hardware. Do not repeat its
[peer request](references/STALLS.md#join-desktop). On [Host](FUSION.md#host), Bluetooth recovered
on the same boot and Wi-Fi passed traffic. Check [Host startup](#host-bluetooth)
separately from the older plain boot. On Port, native Wi-Fi was on
before login and passed bound HTTPS. Bluetooth was off. Both enhanced
color cameras were registered, not capture-tested. An earlier plain boot
[timed out before the radio claim](NATIVE-WIFI.md#deferred-login).
One plain boot [stopped before firmware](#wake-files). On the next two
plain starts the revised helpers published the Wi-Fi port at 182 and
183 seconds of uptime. Both passed an interface-bound HTTP 200 check.
These were **login fallback** runs, not proof of pre-login Wi-Fi.
On the second desktop, `./orchard wifi-link --https --sustain`
returned six HTTP 200 responses over two minutes with the same recorded
join, the Marvell source address and the separate primary route intact.
That confirms sampled Wi-Fi traffic, not an iPhone hotspot.
HCI connected but Apple's Bluetooth service still failed verification.
Keep using the working connection. Do not replay a radio request or
authorize a hardware trial from that result. [Signal](FUSION.md#signal),
[Carry](FUSION.md#carry), [Wave](FUSION.md#wave),
[Near](FUSION.md#near),
[Send](FUSION.md#send),
[Burst](FUSION.md#burst),
[Reply](FUSION.md#reply) and [Flow](FUSION.md#flow) are independently
selected USB builds, not yet booted. On those entries, sign in promptly
on AC without sleep.
For Join, sign in promptly and leave the
independent adapter connected. Never remove pending directories to force
another attempt.

The [station catalog](../menu/StationCatalog.swift) is shared by the
Wi-Fi menu, pre-login power helper, USB Bluetooth helper and Hotspot
app. It identifies the loaded driver, not a filename on the stick.
Wi-Fi power accepts 25 reviewed independent desktop stations in
addition to the original bindings. Twelve match the USB Host startup path;
eleven of those support the mixed-mode hotspot check in Hotspot 20. The internal
binding keeps its own firmware and Bluetooth paths. Renaming an old
manual trial does not equip it with automatic startup.

On [Retry](FUSION.md#retry), [Signal](FUSION.md#signal), [Carry](FUSION.md#carry) and
[Wave](FUSION.md#wave) the USB Bluetooth helper checks the loaded
station **identity**, not a successful network join. It checks for a
specific failed first Apple service launch and the exact HS06 USB pair.
It leaves a healthy controller alone. A Wi-Fi login fallback is not a
reason to restart Bluetooth or the cameras. The saved early-start
interruption guard on the normal path remains in force. File verification
does not demonstrate a cold start.

macOS 15.7.7 (24G720), Surface Book 2 15-inch. The [normal station
pair](NATIVE-WIFI.md#normal-station-recovery) has been installed and
verified on disk. The login-timed profile passed on December 18. On
December 21 [early startup](NATIVE-WIFI.md#early-normal-startup) passed
the startup and first-join checks; all six `check-normal-boot --sustain`
samples returned HTTP 200 over the Marvell port with the matching IPv4
address. This verifies the recorded join, not who selected the network.
The separate adapter remained primary. Keep AC connected,
sign in promptly, leave Camera closed and wait for the Wi-Fi menu.
Use `./orchard check-normal-boot` before changing any network selection.
The earlier front-only camera and radio remain available for recovery.
For the automatic USB equivalent with the typing guard use
[`work.cfg`](FIELD-GUIDE.md#automatic-usb); leave the independent
adapter attached. The [audit menu](FUSION.md#station-or-board-audit)
also defaults to that loader. Pressing A selects manual diagnostics,
**not** automatic Wi-Fi.

## What works without a restart

- **Color cameras:** On the dual-video driver, front and rear can each stream
  through Orchard Camera and its macOS extension, one at a time. Enhanced is
  the default in third-party camera clients as well as the viewer. Rear
  mirroring defaults on; front mirroring defaults off. Both are adjustable
  in Orchard Camera. The [signed app update](DISTRIBUTION.md) normally does
  not require a reboot. Quit the viewer and stop camera clients before
  installing. Both previews were confirmed on the automatic native USB boot.
- **Networking and phone sharing:** Keep the working USB network adapter
  for remote access during driver development. The earlier Orchard Wi-Fi
  driver joins networks but presents Ethernet, not Apple Wi-Fi. The
  [binding-12 lab](NATIVE-WIFI.md#binding-12-live-traffic) passed repeated
  bound HTTPS samples and rejoined through the Apple menu. The
  [native.cfg trial](NATIVE-WIFI.md#native-startup-trial) also passed
  automatic power, first join and traffic. Keep independent remote access.
  Real AirDrop needs
  Apple's peer Wi-Fi transport and Bluetooth; [Universal Clipboard](https://support.apple.com/en-gb/102430)
  also requires the Continuity/Handoff path. Neither is restored merely by
  renaming Ethernet. The [same-LAN workaround](NATIVE-WIFI.md#same-lan-alternative)
  is optional and does not implement either Apple feature.
- **Compute:** The [Intel Metal trainer](METAL-TRAINING.md) is already
  usable in macOS for small regression workloads. It does not use the GTX
  1060 or support CUDA applications. The [attended GTX check](FUSION.md#extended-timed-menu)
  confirmed the private mapper and release of 12 direct host pages.
  Two later [board reads](NVIDIA-RESEARCH.md#surface-board-window)
  matched. No workload ran on the GTX.
- **Infrared:** The OV7251 returned its identity and a
  [640 x 480 RAW10 pattern](CAMERA.md#ir-vertical-pattern) on a lab build.
  This tested the receiver, not a scene, streaming or facial authentication.
  No daily infrared stream. Keep the emitter off.

## Pre-login Wi-Fi

**Port, December 29.** The v2 helper observed the native interface about
25.6 seconds into boot and found power already on at 25.7 seconds. No
additional power request was necessary. The Marvell link on channel 36
passed HTTPS before and after Bluetooth diagnostics. On plain and Work
the new [login wait](NATIVE-WIFI.md#deferred-login) handles an incomplete
previous attempt. That path intentionally waits for an active user; it
does not override the earlier startup guard or force pre-login attachment.
Later on Port, [traffic stopped despite an active link](NATIVE-WIFI.md#association-without-traffic).
The station reached its gateway again after a Wi-Fi toggle and a saved
network request. The pre-login job is not a connection watchdog.

**Twin, December 28.** The original job ended about 19 seconds after
boot, before driver initialization at about 21 seconds. The Wi-Fi
service powered on around 27 seconds and the saved network joined.
The bound HTTPS check passed. This is not proof that the original job
powered on the radio. Version 2, installed for the next boot, waits
through unknown and transient system console owners without requesting
power. It gives macOS five seconds after the native port appears, stops
if already powered, and rechecks AC, the station and console immediately
before any request. The firmware gate and per-user login fallback are
unchanged. This cannot enable a driver missing from the selected profile.

**December 28, 24G720.** On Combo, the Marvell driver initialized about
21 seconds after boot. The Apple power-on request came from OrchardWiFi
about 109 seconds after boot. On this machine the new opt-in
[launchd helper](../radio/BootPower.swift) is installed for the next
boot, without replacing the menu or firmware job. It is a separate
system preference, not controlled by Turn On Wi-Fi at Login.

It uses the same accepted driver builds and native station checks as
the menu. On AC, before a console user signs in, two stable off samples
on the same CoreWLAN service can trigger one power-on request. No scan,
password, network selection, Bluetooth restart or firmware upload.
The service stops at login, a changed station or 180 seconds of uptime.
The original login menu remains the fallback. It cannot repair a missing
station or guarantee that a saved network is accessible before login.

The [installer](../tools/boot_power.py) accepts the exact signed helper
reproduced by two local builds, not arbitrary replacements. Run it as
the desktop user; installing and rolling back need an existing sudo session.
For this workspace with the original Xcode and the macOS 15.2 SDK:

```sh
work=$(mktemp -d build/boot-power.XXXXXXXX)
xcrun swiftc -swift-version 5 -O -warnings-as-errors -framework IOKit -framework CoreWLAN \
  menu/StationCatalog.swift menu/StationLink.swift menu/AutoJoin.swift \
  menu/NativePower.swift radio/BootPower.swift \
  -o "$work/boot-power"
codesign --sign - --identifier art.lazying.surface-orchard.boot-power "$work/boot-power"
"$work/boot-power" --inspect
```

Use `python3 -B tools/boot_power.py enable "$work/boot-power"` only for a
first install. For the reviewed v1 or v2 installation use
`python3 -B tools/boot_power.py upgrade "$work/boot-power"` instead. This
keeps a verified root-owned backup. Use
`python3 -B tools/boot_power.py restore` to put the prior version back; the check below
requires the current revision. Installation never loads a job or requests power at install
time. A different build must be reviewed separately. Verify installation
and actual startup independently:

```sh
python3 -B tools/boot_power.py check
launchctl print system/art.lazying.surface-orchard.boot-power
log show --last boot --predicate 'process == "boot-power"'
./orchard wifi-link --https
```

Check job state and events after reboot. A one-shot job may already
have left launchd; its absence does not prove it never ran. Check the time
and issuer of the first power request separately from successful join
and HTTPS. To remove the two reviewed files for the next boot, use
`python3 -B tools/boot_power.py rollback`. The login menu stays installed.

## Bluetooth at boot

### Join files

On December 29 the owner confirmed Wi-Fi and Bluetooth on Join.
After the [stall and restart](references/STALLS.md#join-desktop), the
binding-18 station was on channel 44. HTTPS bound to the Marvell interface
returned 200 without replacing the independent default route. The Apple
USB Bluetooth controller was powered and the daemon signature passed.
Both enhanced RGB formats registered in Camera 14. This is not a fresh
headset, camera-stream or video-call test. The complete internal and
Kingston startup check passed with the EFI mounted read-only; the EFI
was then unmounted. This did not boot or modify the internal loader.

After the attended [GTX capacity check](NVIDIA-RESEARCH.md#wake-and-join)
on a fresh Join desktop, Marvell HTTPS still passed and Bluetooth was
powered. Neither this check nor opening the camera is required for
normal radio startup. Keep both sensors off until a client opens them.

On the first physical Wake boot, native Wi-Fi powered on, joined on
channel 44 and returned HTTP 200 through the Marvell interface. The
independent primary route stayed unchanged. Apple Bluetooth selected USB,
both scripts completed, and the powered controller and service were stable
over two checks ten seconds apart. The owner confirmed both radios.

The [Join update](../tools/join_startup.py) installed signed power and
Bluetooth helpers and the matching menu for the next startup. It changes
the exact station identities recognized by these helpers, not when a GTX
or peer test is required. Neither test is a boot prerequisite. No running
daemon or network service was restarted. The camera app and extension
were [build 14](DISTRIBUTION.md#independent-upgrade) at that check.
[Build 15](CAMERA.md#video-call-recovery) subsequently activated without
a reboot on plain 24G720. The new signed app and both color formats passed
readback; no physical preview was requested.

* Join, Wake and Host share the USB [Host Bluetooth](#host-bluetooth)
  policy. They do not change the user's pairing list or force a device
  that is already powered to restart.
* Internal boot and the Work fallback retain the separate binding-12
  snapshot helpers, original Bluetooth plugin and existing login jobs.
  After an incomplete early attempt, sign in within the first hour on
  AC, without sleeping. Do not remove pending markers. Both installation
  checks passed, **not** a new plain cold boot. Historical manual and
  recovery entries are deliberately unchanged.
* The internal loader uses stock Type Cover input. The 400 ms typing
  guard on Wake and Join still needs physical drag, gestures and wake
  checks before any internal activation. A touchscreen client is not
  confirmation of a physical tap.

Only on the recorded workstation, verify with
`python3 -B tools/join_startup.py verify`. Recovery to the previous
desktop set is `python3 -B tools/join_startup.py restore`, using the
verified Wake menu, boot-power-v3 and boot-bluetooth-v2 backups. Do not
restore the helpers while intending to use Join. Neither operation selects
a firmware entry.

### Direct station checks

**December 29, 24G720.** The internal and Work binding-12 launch
helpers now use [one retained traversal](../radio/StationOwner.swift)
per ownership check instead of three separate `ioreg` processes.
The PCI children and independent controller and gate views still have
to agree. A stale iterator may be discarded up to twice **before**
classification. A change seen during classification is not retried
by the owner reader. Neither path repeats a claim, attach or firmware
command. The role markers are read alongside the readiness classes.
No change to the separate Flow station driver, launch conditions,
pending guards, camera service or network preferences.

With the internal station published, the two builds each ran three
read-only comparisons. Owner queries took 34-37 ms directly vs
306-318 ms in three CLI queries. Six readiness classes and two
markers took 180-216 ms vs 957-1,003 ms in eight CLI queries.
The latter baseline is **not** the previous snapshot helper, which
already read the six classes directly. This is a comparison on a
running system, not a cold-start timing or pre-login guarantee.

The two independent builds per target matched; the exact earlier
`snapshot` and `snapshot-usb` builds also reproduced. On the original
Mac only, use `bash scripts/build_native_boot.sh direct` twice and
`direct-usb` twice. In each output folder `compare-owner` and
`compare-registry` are read-only. The file transaction uses:

```sh
python3 -B tools/flow_startup.py review-direct "$NORMAL1" "$NORMAL2" "$USB1" "$USB2"
python3 -B tools/flow_startup.py install-direct "$NORMAL1" "$NORMAL2" "$USB1" "$USB2"
python3 -B tools/flow_startup.py verify
```

The installed pair and root-owned `normal-boot-v6` and `native-boot-v6`
backups were verified on disk. Do not install again. If necessary use
`python3 -B tools/flow_startup.py undo-direct` before rolling back
the Flow desktop. No EFI or firmware writes. The next plain boot still
requires AC, a console login within the first hour and no previous
wake when the early pending guard exists.

### Wake files

After the Host session, the next plain boot claimed its attached
station at 107 s. It reported an unstable registry before firmware at
120 and 139 s and stopped at 153 s, **before** the firmware command.
The native port and Bluetooth USB device were absent. The Apple service
signature check failed with the old plugin loaded. No retry, security
exception, Apple service restart or change to the internal EFI.

The signed binding-12 startup helpers now collect up to 4,096 retained
IOService entries before classifying them. A changed traversal is a
discarded sample, not an empty device list. Relevant entries are checked
for continued plane membership and every retained reference is released.
See [XNU registry iteration](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IORegistryEntry.cpp#L2348-L2384).
Only instability of the registry can extend the settling window from
30 to at most 60 seconds within the original total deadline. No
reattachment or second firmware request. The existing interruption
guards can still defer startup until sign-in. In a read-only comparison
one sample was unavailable; twelve later complete rounds matched all
six registry classes against ioreg. The attached-only check passed.
These are not a cold-start measurement.

Build with `sh scripts/build_native_boot.sh snapshot` twice and repeat
with `snapshot-usb`. Then run `bash scripts/build_boot_power.sh` and
`bash scripts/build_boot_bluetooth.sh`. On this Mac only, the
[file-only update](../tools/wake_startup.py) takes the paths of the two
normal executables, two USB executables, power helper and Bluetooth
helper in that order. `review` performs all checks without installing.
`enable` repeats them and installs the matched set and login menu.
It requires a stopped plain job, a trusted uninterrupted log for this
boot, no published controller, an active independent route, AC and
verified separate recovery media. This is not a way to authorize a
live request on a failed boot.

Verify with `python3 -B tools/wake_startup.py verify`. Restore the
previous helpers and menu with `python3 -B tools/wake_startup.py restore`.
Backups are the two `-v5` station executables, `boot-power-v2`,
`boot-bluetooth-v1` and the menu's previous-content file. No daemon is
reloaded. The USB-only Bluetooth workaround applies to [Wake](FUSION.md#wake)
and Host, never the legacy normal plugin. On plain boot the changes
target timely station and USB publication; they do not certify Apple
Bluetooth integrity or power.

### Plain host rehearsal

**December 29, 24G720. Not installed.** The latest ordinary
login fallback published the radio at 183 seconds of uptime. The USB
Host assistant normally begins checking at 52 seconds and waits 16
three-second intervals. The legacy internal boot loads BlueToolFixup
instead. A delayed station and the Apple service signature problem are
separate issues.

The [internal rehearsal](../tools/review_daily_host.py) keeps the
binding-12 radio, RGB cameras, Intel display and ACPI unchanged. It
uses the prepared typing guard, omits selection of BlueToolFixup, and
uses the exact Host HS06 personality. The temporary guest policy
retains `dart=0`, adds the USB transport setting and uses the reviewed
OpenCore variable driver. See [OpenCore NVRAM configuration](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Docs/Configuration.tex#L4581-L4587).
Unlike the internal loader, the **copy** does not register a launcher
or allow setting a new default. These are reasons to test independently,
not instructions to replace the internal boot manager. No variable was
written to the Surface.

The selected files passed the same OpenCore validation comparison as
the original (no new findings). In a private scratch directory 409 OC
files were read back, then the original 401 and both loaders were
verified after reversal. In seven **synthetic** firmware boots with
`tools/check_mapper_vm.py --daily-host` (no GRUB arguments), the
candidate kept both intended arguments in RAM, ignored stale variable
files, and the control saw the original stored value. The old allowlist
controls still exposed the saved arguments, as expected.

Build the separate candidate with
`bash scripts/build_boot_bluetooth.sh daily-host`. Its
[read-only observer](../radio/DailyBluetooth.swift) waits for the
specific internal radio until 240 seconds of uptime. A changed owner,
wake, clock reversal or unverified Apple executable prevents recovery.
The original USB deadline and first-failure checks are not relaxed.
Two builds matched. The observer matched the published plain
controller twice and refused changed or duplicated inputs. No change
was made to the installed service. These checks do not establish
pairing, reconnect, an early power-on, or a repair of Apple files.

**December 31 follow-up.** The [Pulse helpers](FUSION.md#pulse) are staged
for the next launch, preserving the Retry copies. The built-in station
still returned HTTP 200 on plain boot with its own interface and the
independent default route unchanged. Camera 15 published both color
formats. Apple's Bluetooth daemon still failed strict signature verification
with the legacy plugin loaded; we did not restart it or claim that
Bluetooth audio passed. The disposable host rehearsal and both signed
helper builds passed again, without changing the internal EFI. Do not
substitute the unbooted host rehearsal for the original loader.

**December 31, Receipt deployment.** The Wi-Fi and Bluetooth startup
helpers, menu and Hotspot 23 were installed and read back. The Pulse
helper pair and menu and the Hotspot 22 app were retained for rollback.
No running service was restarted. [Receipt](FUSION.md#receipt) is an
optional USB boot, not the daily default. The updated files do not
repair the current plain-boot Bluetooth signature failure.

### Host Bluetooth

**December 29, 24G720.** On the [Host boot](FUSION.md#host), both USB
views, not just the legacy view, need the matching HS06 compatibility
properties. Port still failed the external selection test. The separate
[helper](../radio/BootBluetooth.swift) is installed as a one-shot
LaunchDaemon for Host and Wake startup. It is not a login requirement,
a pairing repair or a driver for arbitrary adapters. The live operation
worked. The automatic launch still needs a cold-boot observation.

The helper requires the recorded OS, model, USB boot argument, loaded
station UUID, no BlueToolFixup, no wake and the exact reciprocal device
IDs and interface layout. It waits through the original boot script,
then accepts only the first failed BlueTool exit (1) with the original
Apple daemon still running. Both signed binaries must verify. Two USB
power-off samples, unchanged job state and the same registry pair are
required before releasing just that daemon once with SIGTERM. No
forced power-on preference or pairing changes. An already powered
controller, unknown result, existing settings directory or changed
identity blocks intervention. No action on ordinary boot or legacy USB.

The [upstream helper](https://github.com/acidanthera/BrcmPatchRAM/blob/master/BrcmPatchRAM/BlueToolFixup.cpp)
identifies the automatic firmware-update opt-out path. Orchard does
not patch an Apple executable. During the one recovery window it
creates an empty `/private/etc/bluetool/SkipBluetoothAutomaticFirmwareUpdate`
for at most 15 seconds of waiting, then removes only its own unchanged
file and directory. If power is lost during this interval, check for a
leftover before testing again. Never delete a pre-existing setting.

Maintainer on this original Surface only:

```sh
bash scripts/build_boot_bluetooth.sh
python3 -B tools/boot_bluetooth.py check
./orchard bluetooth --health
./orchard bluetooth --controller
./orchard bluetooth --seconds 45
./orchard audio
```

The build tests the identity, service state and cleanup on disposable
files, then compares two signed builds. For a first install, pass the
printed binary path to `python3 -B tools/boot_bluetooth.py enable PATH`
on a verified, already powered Host desktop. Use `rollback` instead of
`check` to remove just the two matching installed files for the next
boot. Neither operation reloads a job. Use `./orchard startup` to verify
the files and distinguish actual power from the presence of USB.

### Earlier Bluetooth results

**December 29, Port.** Both HS06 interfaces appeared. The Apple service
passed verification, but still rejected the Marvell device after seeing
the physical vendor ID. An off controller prevents testing AirPods and
Instant Hotspot. [Host](FUSION.md#host) is a separate USB trial, not a
change to the plain boot driver. The signed Orchard Hotspot build 8
probe saw the active station and independent route. No switch to the
phone was attempted.

**December 27.** There are three distinct checks: the shared station
must start for the original USB device to appear, macOS must select the
right controller, and Apple's Bluetooth service must stay healthy. The
[station update](NATIVE-WIFI.md#station-readiness) addresses startup
timing only. After the update a plain boot showed the USB controller
and a connected Apple HCI transport. The service had launched twice,
with the same process for the next 45 seconds. The
[system file](references/STALLS.md#after-maintenance) still failed
verification. Do not change controller preferences to address this.
The diagnostic skips Bluetooth power queries on a failed integrity check;
this is not a report that the controller is off.

**Surface Book 2, 24G720, 2026-12-20.** On Auto, macOS saw the original
internal USB device `1286:204c`, but kept looking for a different internal
controller. The Bluetooth service timed out after 15 seconds (reason 114).
Both controller-selection settings were absent. Supplying the missing data
on this boot led to the next service instance selecting the actual Marvell
USB controller. macOS calls this an external transport even though HS06
is physically internal. It powered on and stayed up. The owner heard
AirPods, saw the iPhone hotspot and saw both nearby devices in Finder.
This was not a service reset, Wi-Fi reload, unpair or product rename.
The [similar Sequoia report](https://github.com/OpenIntelWireless/IntelBluetoothFirmware/issues/513)
concerns different hardware; the Surface result is from this machine.

The [startup prefix](../radio/start-bluetooth.sh) is installed ahead of
the existing radio dispatch, not as another service. It requires the
recorded model and OS plus exactly one marked Surface PCI card, including
its subsystem IDs. Only if **both** variables are missing does it supply
`bluetoothExternalDongleFailed` (one zero byte) and
`bluetoothInternalControllerInfo` (14 zero bytes). Unknown, partial or
existing controller settings are preserved. No NVRAM reset or key deletion.
This applies to marked native Wi-Fi boots, including internal, Work and Auto,
not to recovery systems or profiles with the Marvell driver omitted. Boot
firmware still determines whether these variables are volatile. The script
does not start the driver twice or depend on a successful network join.
Normal boot retains the original input driver. Auto includes the typing guard.

For this installation with its existing, verified daily radio job:

```sh
python3 -B tools/bluetooth_startup.py check
./orchard bluetooth --health
./orchard bluetooth --controller
./orchard bluetooth --seconds 45
./orchard audio
```

The installed dispatch passed readback; verify again after the next cold
boot. Only after verifying the live fix can the owner install with
`python3 -B tools/bluetooth_startup.py enable`. The commands that replace
the dispatch use an existing local sudo authorization. Run
`python3 -B tools/bluetooth_startup.py rollback` to restore the exact
previous script. This never deletes variables or changes current pairings.
The [USB log notes](references/STALLS.md#auto) distinguish this result from
One T's later HCI failure. AirDrop **receiving** and Universal Clipboard
are separate tests.

## iPhone hotspot

Separate [Instant Hotspot](https://support.apple.com/en-gb/guide/mac-help/mchl7403f0ee/mac)
discovery (needs Wi-Fi and Bluetooth) from an ordinary Wi-Fi join.
If `./orchard bluetooth --health` reports [read errors](references/STALLS.md#bluetooth-system-file),
save work and verify a backup first. Do not restart the driver.

With the same Apple Account, **Instant Hotspot normally needs no
password prompt**. The iPhone can appear before its Bluetooth LE
connection is ready. A failed activation is not a rejected Wi-Fi password.

For a **manual Wi-Fi join**, open **Settings > Personal Hotspot** on
iPhone, enable **Allow Others to Join** and keep that page open.
If available, temporarily try
**Maximize Compatibility**. [Apple documents](https://support.apple.com/guide/security/secfd166f620/web)
the default WPA2/WPA3 mode and the 2.4 GHz WPA2 alternative. It may
[reduce speed and security](https://support.apple.com/en-us/119837).
Restore the original setting after comparison. Use the ordinary network
entry in Apple's Wi-Fi menu (not the Instant Hotspot shortcut) or build
the optional local [Orchard Hotspot app](../hotspot/main.swift):

```sh
app="$(bash scripts/build_hotspot.sh)" && open "$app"
```

This builds and checks an ad hoc signed app on the logged-in Mac with
Xcode. It does not install a driver. **Find Networks** lists visible,
uniquely named WPA2 Personal candidates, even while you are connected.
It will not disconnect the current network. Build 13 recognizes
some WPA2/WPA3 Personal advertisements on **Wake, Join, Flow, Reply,
Burst and Send, 24G720**. Build 15 adds Near, build 17 adds Wave,
build 18 adds Carry and build 19 adds Signal. Updating the app does
not disconnect the active station.
It still uses WPA2, not WPA3. Other driver builds, including the
original internal station, retain the WPA2-only check.

1. Type the exact iPhone name from **Settings > General >
   About > Name**, then click **Find Networks**. No password is needed
   for this check. The app checks that name even when other Wi-Fi
   networks appear. A matching entry is not a connection. If the app
   says compatibility will be checked during Join, macOS did not supply
   the complete advertisement. The driver can still reject it. If the
   app asks for Maximize Compatibility, use the comparison above.
2. Enter the iPhone's **Wi-Fi Password** in the secure field and click
   **Join**. If already connected, the app checks the hotspot and
   backup adapter first. **Switch** explicitly releases the current Wi-Fi
   connection. Cancel is the default. A failed join can leave Wi-Fi disconnected.
3. If no backup route is available, the app will not disconnect Wi-Fi.
   At the Surface, disconnect the old network in Apple's Wi-Fi menu
   before trying Join. **Do not do this over your only remote connection.**

Never put a password in chat, shell arguments or reports.
Since build 10, pressing **Join** with a name but an empty password first
checks a scan and focuses the password field on a usable match. It
does not try an empty password. After granting Location access, review
the result and press **Join** again. Edits, stale scan results and a
cancelled switch cannot silently resume a pending connection.

Build 14 can keep a confirmed switch when a missing advertisement
becomes verifiable on the fresh scan of the **same** hotspot. Going
from a verified mixed advertisement to a missing one still stops the
switch. If [CoreWLAN](https://developer.apple.com/documentation/corewlan/cwnetwork/supportssecurity(_:))
reports both Personal modes, require explicit WPA2 and
[transition mode](https://developer.apple.com/documentation/corewlan/cwsecurity/wpa3transition),
a valid address, a supported mixed-mode driver and the complete
driver-compatible advertisement. WPA3-only, malformed, enterprise,
open and ambiguous matches do not qualify. This does not change
Instant Hotspot activation over Bluetooth or add WPA3 support.

Build 21 also recognizes a [transition-only CoreWLAN result](https://developer.apple.com/documentation/corewlan/cwsecurity/wpa3transition)
on the same mixed-mode drivers as build 20. If the separate WPA2 flag
is absent, require the complete PSK+SAE advertisement, a valid address,
a supported band and no conflicting Personal, enterprise or open claim.
Missing or malformed information cannot qualify this way. The driver
still checks its own fresh advertisement. This does not enable mixed
mode on the old internal station. The network field now keeps literal
quotes and hyphens instead of applying smart punctuation. It does not
guess an alternate spelling or send a password to a near match.

Build 16 repeats the scan **before** releasing a working connection.
After the confirmation sheet closes, the phone must still advertise
the same network and address, the original network must still be active
and the separate adapter must still have a usable primary route. A
newly verified mixed advertisement must stay verified on the final
disconnected scan. Neither browse scan supplies the network object
for association. Both the confirmation and subsequent handoff have
30-second limits that include time asleep. Losing the phone after
release can still leave the station disconnected.

Build 17 gives a recently enabled hotspot one more chance to appear
in **Find Networks**. If the exact typed name is missing, the app can
wait 1.5 seconds and repeat one wildcard scan. Edits or a changed
connection stop the retry. Results at 12 seconds or later cannot
replace the first scan. A name conflict, ambiguous match or unsupported
offer is never overwritten by a second scan. No directed probe, password
retry, automatic switch or change to Apple Instant Hotspot.

The [local updater](../tools/update_hotspot.py) checks two separate
matching builds and the exact prior installation. Use `--from-version 16`
for 16 to 17, `--from-version 15`
for 15 to 16, `--from-version 14` for 14 to 15, `--from-version 13`
for 13 to 14 (same option on restore), `--send` for
the 12 to 13 pair, `--burst` for 11 to 12, no release switch for 10
to 11 or `--previous` for
9 to 10. Its default is a dry run. With both builds supplied and
`--apply`, it exchanges the
app with a verified copy and retains the original in a private
non-app directory. Use `--restore --apply` without build arguments
and the same release switch for rollback. On the
original desktop a copy of the signed app passed 10 to 11, back to 10
and forward to 11. The installed app and its version 10 rollback were
then verified. The 11 to 12 pair also passed the two-build check and
the installed version 12 and its version 11 rollback were read back.
The same checks passed for version 13 and its version 12 rollback.
On December 30, two separate signed builds of 14 matched. A private
copy passed 13 to 14, restore, then 13 to 14 again. The installed
build 14 and its build 13 rollback passed readback on the original Mac.
The 14 to 15 pair passed the same two-build and round-trip checks.
The installed build 15 and retained build 14 were also verified.
Two independent builds of 16 matched. The installed build 16 and its
build 15 rollback passed readback and a dry-run restore on the same Mac.
This did not disconnect Wi-Fi or test an iPhone join.
These hashes are for this Mac, not a public installer.
Neither updating nor the app's compatibility check proves a tethered
connection; verify link, DHCP and traffic separately.

macOS may request Location access
for Wi-Fi identifiers. The app does not request coordinates, store
credentials or switch away from an active Wi-Fi link without confirmation.

On this Surface switching requires the independent en1 link, primary
IPv4 route and a usable address. This does not prove internet access.
The approval expires in 30 seconds. The app checks the original access
point again before leaving and requires two disconnected samples.
It never disconnects twice. A rejoin, lost backup, changed access point
or changed station stops the switch. Sleep cancels pending confirmation.
The selected access point and security classification must match the
confirmed switch on the fresh scan. For **every** join, the app checks
the exact access point on association and after IPv4 appears. A different
access point with the same name cannot confirm a connection.
The backup route was observed on the live Mac. The switch and refusal
cases were exercised with test inputs, not an actual phone join.

Join never reuses a result from Find Networks or the switch confirmation.
The helper rechecks the original Orchard station, requires it to stay
unassociated through the final check, scans without a
name filter, requires a single matching visible network and uses
CoreWLAN for the join. The driver can perform its own directed
confirmation during association. There is no fallback to an open
network. Success requires the requested network and a usable IPv4
address on the same interface, not a connection through a USB adapter.
This does not verify internet service. A real phone join is still unverified.

Run `./orchard wifi-link --watch`, then choose the phone once in the
Apple menu. The 60-second comparison counts driver scans, selections,
submissions and associations across the same controller and port. It
does not scan, join, read passwords, identify the phone or send traffic.
Background joins can affect the counts. When no selection reached
the station, the watcher also checks that interval for an unambiguous
Instant Hotspot BLE timeout in the current boot's Wi-Fi service log.
It prints neither raw events nor device identifiers. Missing evidence
does not rule out a Bluetooth problem. An active link without usable
IPv4 is distinct from association failure. Exit 0 does not prove cellular
internet access. See [the offline driver test](NATIVE-WIFI.md#hotspot-compatibility).

On December 26, the same plain boot later recorded a third completed
association. Six HTTPS requests bound to the Marvell interface passed
over two minutes with the independent adapter still the default route.
This confirms station traffic on that join, not which device provided
internet access or a successful iPhone tether.

## Continuity

On this Surface, use these read-only checks as the desktop user:

```sh
./orchard continuity --events
./orchard continuity --handoff
./orchard continuity --handoff --events
./orchard wifi-link
./orchard airdrop
```

The [Continuity check](../tools/check_continuity.py) compares the Marvell
USB controller and service before and after observing Handoff settings,
sharing services and the station's own Apple peer interface. With
`--events` it also counts fixed Bluetooth log phrases for the first minute
of the current process. It never prints the log, reads the clipboard,
picks a recipient, or changes visibility. Missing preferences or events
are inconclusive. Exit 77 means a local prerequisite wasn't confirmed;
it does **not** rule out other Continuity features. Even exit 0 is not a
transfer or a paste.

Both checks include Bluetooth system file health. The full check now
requires a stable peer owner, completed binding and, on late desktop
profiles, a confirmed discovery filter release. A published name alone
does not pass. Handoff-only mode does not require an AirDrop peer.

With an active native link, `--events` also compares the Wi-Fi addition
and peer-service rejection for that port in the first minute of this
boot. On the Auto test, `wifip2pd` ignored the port as non-Wi-Fi 587 ms
after `airportd` added it. The wording is specific to 24G720. Compare
with [the wireless trial](NATIVE-WIFI.md#wireless-medium). Missing or
repeated events do not prove acceptance. The check matches the boot
UUID and full port name, rechecks the station identity after the query
and never infers a current claim from history. This query is omitted
with `--handoff`.

**Ready, December 21.** The iPad saw the Surface and the Surface had
seen both nearby devices. Files failed in both directions. The Wi-Fi
service recognized the station; the peer service then reported a missing
AWDL capability. The [Peer change](NATIVE-WIFI.md#peer-startup) targets
that startup path. The event check pairs the station with the same
boot and peer-service instance. It refuses ambiguous or repeated
events instead of assigning a failure to the wrong adapter. On Ready
the local advertising, scanning and user-activity listeners were present.
No cross-device paste was confirmed.

**Plain boot, December 22.** After the Steady stall, a new observation
found the Marvell link up, Apple Wi-Fi power on, Bluetooth stable and
the advertising, scanning and activity listeners active. The AirDrop
listener was present, but no matching AWDL pair or Apple claim. The
BSD medium was still Ethernet on this daily driver. The check did not
read a clipboard, select a device or send a file. A separate
`./orchard wifi-link --https --sustain` run returned HTTP 200 on all
six samples over two minutes through the same Marvell join on 36.
The default interface was unchanged at every check. Camera 13 advertised
front 640 x 480 and rear 800 x 600, both at 24 fps, Enhanced on both
and mirror on the rear only. No camera was opened. Touch was running.
The plain Type Cover reported 400 ms but no guard marker.

**Plain boot, December 21.** A Mac-first AirDrop check found the built-in
Bluetooth controller powered, the Marvell station active in CoreWLAN
and the AppKit action available. The BSD medium still reported Ethernet.
There was no matching AWDL interface. The check stopped **before** file
creation or recipient selection. The Handoff-only check passed on the
same boot. Neither result establishes receipt.

**After the Visit stalls, plain macOS.** The single-advertiser setting
persisted. Two failed starts 42 seconds into the Bluetooth service launch
were followed by five status-zero starts and four status-zero stops in
the first minute. A later one-minute window also showed a successful
stop and start. The Marvell station was joined on channel 36 and local
Handoff listeners were present. No paired AWDL port was reported.
The owner saw no test text on the iPhone. Do not count that local
clipboard write as a transfer or reset working Bluetooth for it.

Use the combined Handoff and event flags within three minutes of copying
to count local availability flags. Only the activity agent for the current
desktop login, launch and boot is considered. The check does not print
activity names, item descriptions, version bits or clipboard contents.
On the December 21 plain boot, the 20:01-20:04 local window had seven
distinct activity advertisements with the pasteboard available bit set.
The following advertisement lacked the bit. This is neither seven copies
nor evidence that any particular text reached Bluetooth or another device.
The iPhone result is still negative. No event on this OS build is
conclusive proof of delivery. The flags do not change the exit status.

Use `--handoff` to check the Mac side independently of AirDrop. It checks
the three signed-in Apple services twice and requires matching launches
with active Handoff advertising, scanning and user-activity listeners.
It still requires the powered Surface Bluetooth controller and the same
linked Marvell station. The separate AirDrop listener is informational.
On Auto these local checks passed, even though the Marvell AWDL interface
was absent. An active listener is not a radio transmission. The check
does not inspect accounts, passwords, nearby devices or clipboard data.
It cannot tell whether the other device received anything.

The check also reads the effective Boolean and both signed-in user host
scopes for Handoff, the [clipboard-sharing preference](https://sindresorhus.com/guides/turn-off-universal-clipboard-mac)
and Apple's [restriction keys](https://developer.apple.com/documentation/devicemanagement/restrictions)
`allowActivityContinuation` and `allowAirDrop`. An explicit off switch,
unexpected value, conflicting scopes or a change during the check stops
that result. The separate AirDrop restriction does not block `--handoff`.
Absent keys are not proof that a feature is enabled. This is not a
management profile audit. No preference is written.

**Auto, 24G720, December 20.** A powered controller could receive
advertisements, play audio and find nearby devices, but multiple LE
advertising initialization returned status 152. The previous process
reported that its advertising stack had not started. The same symptom
and the single-advertiser setting were described for a different
[Bluetooth controller](https://github.com/hamedafra/WiFiTahoeBridge).
This Mac's system-wide `/Library/Preferences/com.apple.MobileBluetooth.debug`
domain was absent. The only preference added was the boolean
`LE.SupportsMultipleAdvertising = false`, in that system domain alone.
With no Bluetooth clients connected and a separate network, a single
service restart applied it. In its first minute the service logged
one single-instance selection, **12 successful starts and 11 successful
stops**, two failed starts and no more stack-not-started messages.
The previous count of 23 combined both directions. On this build even
a stop with a nonzero status can say "successfully". The check now
requires the named operation and status zero. These are Bluetooth
service events, not packets, distinct peers or proof of remote reception.

This is an OS-specific workaround, not part of any kext or a generic
installation step. Neither startup nor these checks change it. To undo
on this machine, first check that the system domain still contains
**only** the LE dictionary with that one false boolean. Only in that
case, `sudo defaults delete /Library/Preferences/com.apple.MobileBluetooth.debug LE`
removes exactly the added key; let it take effect at the next ordinary boot.
If there are other settings, preserve them and review individually. Do
not restart Bluetooth during a call or with Bluetooth-only input.

The working Auto station was on channel 36. That is outside Auto's
[same-channel peer policy](../radio/peer/PeerCapability.hpp) (6, 44, 149).
The [wireless trial](FUSION.md#wireless-medium) also admits a primary
of 36, subject to the active channel list, and uses wireless media.
No paired AWDL interface was published. On an outside channel,
`./orchard wifi-link` compares the existing [Wi-Fi cache](https://developer.apple.com/documentation/corewlan/cwinterface/cachedscanresults%28%29)
with Apple's supported 20 MHz channels twice. On Auto it found entries
on 44 and 149. These can be stale or belong to someone else. The check
does not request a scan, show network names or change connections.
For an attended comparison only, on a network you control, try primary
channel 6 at 20 MHz if allowed locally. Keep the separate connection,
verify the actual channel with `./orchard wifi-link`, then compare
`./orchard airdrop` with Finder open. No new driver boot is needed for
that comparison on Auto. Don't change security settings
or infer that using one of those channels is sufficient. For acceptance,
use a small non-sensitive file in each direction in Apple's AirDrop
and verify its contents. Test [Universal Clipboard](https://support.apple.com/en-ie/102430)
separately, with Handoff, Wi-Fi and Bluetooth on and both devices signed
into the same Apple Account. Copy a new harmless phrase and paste it
promptly on the other device; reverse with a different phrase.

**Auto, 24G720, December 20, second send.** With receiving set to
Everyone, Finder and the native AirDrop share panel each showed the
same owner iPad. Sending a new disposable three-line text file changed
from Waiting to **Failed** on the recipient button. While it waited, the
controller reported no peer capability offer or paired Skywalk port.
No AWDL interface appeared in 66 seconds of interface samples. The
system Wi-Fi service reported AWDL interface failures and Rapport
reported discovery timeouts. Wi-Fi stayed joined on channel 36 and
Bluetooth stayed powered. The share panel's application delegate got
`didShareItems` after Done, **despite** the visible failure. Do not
count that callback, a nearby-device tile or a Handoff listener as
delivery. There was no confirmed receipt on the iPad, reverse visibility check
or clipboard test in this run. Across the send window the Bluetooth
service reported five successful starts, five successful stops and no
failed starts. These counts do not identify a specific advertisement.
No recipient names or payloads in Git.

In a later five-minute window on Auto, the owner reported an iPad
cancellation after dragging an item. The Mac had no AWDL interface or
confirmed claim. The Wi-Fi service logged 151 AWDL interface failures
(including periodic retries, **not** 151 transfers). Peer service
resolution failures and timeouts preceded cancellation messages.
The local logs do not establish an intentional decline on the iPad.
The [private-address change](NATIVE-WIFI.md#a-peer-request-before-joining-wi-fi)
is a separate regression fix in [Share](FUSION.md#share), not a demonstrated
explanation of this particular cancellation.

The [Ready trial](FUSION.md#ready) checks the other order as well:
the Wi-Fi station may join before macOS requests a peer. In
`./orchard airdrop`, "enable requested, waiting for timing" is not
an active link. Do not keep retrying a send when the Mac lacks an
active peer interface. Check both directions of visibility and receipt
independently. The [reader](NATIVE-WIFI.md#configuring-the-named-peer)
only reports setup categories, never devices or their preferences.

### Check receipt on an iPad or iPhone

These manual tests run as the signed-in user in Terminal. They are
separate from the read-only checks and never run at startup.

* `./orchard share-test airdrop` creates a disposable text file and opens
  [Apple's AirDrop chooser](https://developer.apple.com/documentation/appkit/nssharingservice/name/sendviaairdrop).
  Select your own device. Open the text file **on that device**. No
  personal files, recipient list or network names are read by the helper.
* `./orchard share-test airdrop --round-trip` checks local transport
  first. Select the iPad in Apple's chooser, then send that **same file**
  back from the iPad with AirDrop, unchanged. No Terminal response.
  For up to two minutes after the panel closes, the helper checks just
  the new random filename in Downloads, not a directory listing. An
  existing file, extra link or different content cannot pass. The
  received file stays in Downloads. A match checks the content, not
  which device sent it or how it returned.
* `./orchard share-test clipboard` requires typing `COPY` before it
  **replaces** the Mac clipboard with a fresh label. It does not read,
  save or restore previous clipboard contents. Paste immediately into
  a new note on the other device.
* `./orchard share-test clipboard --return-word` checks Handoff locally
  first, independently of the AirDrop result. It requires **Copy Test
  Text** on the unlocked Mac to replace the clipboard. Cancel is the
  default. Paste immediately in an empty note on your nearby iPhone
  or iPad. If nothing arrived, select **No Test Text**. This reports
  a successful Mac copy but unsuccessful paste on the other device,
  separately from a cancelled copy, timeout or different word.
  If the label arrived, copy just the eight
  letters after the colon there. On the Mac, paste the word into the
  dialog and choose **Check** within two minutes. No Terminal input.
  Pasting the original line cannot pass. The helper compares only
  the submitted field and never fetches clipboard contents. A match
  is an operator-assisted check, not proof of the device or transport.

On December 21, plain macOS passed the local listener check, but the
owner reported no text on the iPhone. The earlier helper did not record
which step stopped. No successful Universal Clipboard transfer is known.
Apple requires [the same Apple Account, Wi-Fi, Bluetooth and Handoff](https://support.apple.com/en-us/102430)
on both nearby devices. The helper does not inspect accounts or change
any of these settings.

For the two one-way checks, type only the resulting eight-letter Orchard label back into Terminal.
Press Return if it never arrived. The label stays out of the command
arguments and program output. A match is operator-reported receipt,
not a programmatic assertion about the transport. Check the reverse
direction separately. The Apple service accepting the file type on
Auto was not a transfer test.

## Check startup without mounting EFI

On the recorded installation, log in and run
`python3 tools/surface_orchard.py --check-startup` as the GUI user.
This reads the running drivers, current front field, active extension, radio
and camera startup files, launch configuration, disabled overrides and job
status. It expects the radio and field selectors to have exited successfully
and the per-user touch and menu jobs to be running. A **CHECK** line or
nonzero exit indicates a mismatch or missing evidence. A deliberate trial
or a locally rebuilt radio binary may differ. Do not reinstall on this
result alone.

All ten checks matched in the 2026-12-12 session after staging continuous
normal startup. A separate check requires nonzero firmware bands and a
single named Ethernet port directly below the Marvell controller. This
doesn't use a fixed interface number or the default route. An unrelated
working USB adapter cannot satisfy the check. Published properties do not
guarantee a current association or a working radio after sleep.

The tested USB and internal profiles can use identical drivers. The chosen
device and file paths observed here describe the NVMe macOS volume and
Apple's `boot.efi`, not the OpenCore image that started it. This audit cannot
identify the bootloader path. It does not read
Keychain passwords, mount a disk, request firmware, enable a sensor or test
audio. After a normal boot, separately check a moving picture and clean
Stop, touchscreen input, actual Marvell traffic and Bluetooth playback.

## Remote restart check

For the [combined camera trial](CAMERA.md#combined-camera-trial) on the
recorded Surface, run as the desktop user. Supply the actual distinct mount
paths, not two guesses based on the word Ubuntu. The removable Kingston is
FAT; the installed Ubuntu volume is on the internal SSD.

```sh
python3 tools/surface_orchard.py --check-restart "$KINGSTON" "$INSTALLED_UBUNTU"
```

- **0:** the packed camera build is already attached with matching viewer
  and extension, and the sensor is idle. This says nothing about the disk
  that launched it or actual image quality.
- **77:** the Kingston camera profile, original Ubuntu menu and recovery
  files match. The running driver is different. This is **not** a restart
  authorization or a failed install. Leave the desktop connected while away.
- **1:** incomplete evidence, unsupported setup, busy camera or fault.
  Investigate before proceeding. Do not force logout or retry a failed stop.

UU process status, its LoginWindow agent, the normal en1 link, AC and a
count of other regular apps are observations only. They never certify that
documents are saved or remote access will survive a restart. Close apps
normally before a supervised restart, resolve any save prompts locally
and keep Terminal and UU until the end. The check neither quits apps nor
changes EFI, NVRAM, login, passwords or sleep policy. No account password,
document name, network address or session ID is needed in the repository.

On 2026-12-12 this check returned **77**. The installed OS was on the
internal SSD. That does not select the USB loader. The recorded Kingston
GRUB menu selects Ubuntu after 30 seconds. Its `camera.cfg` is a GRUB script
that starts a separate OpenCore image; the **five-second** picker comes
after this step. The profiles request
[boot variable routing](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Docs/Configuration.tex#L8410-L8430).
OpenCore also [rejects an already active bootstrap](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Application/OpenCore/OpenCore.c#L280-L291).
Neither a macOS APFS selection nor nesting OpenCore is proof of firmware
selection. See the [earlier restart result](CAMERA.md#ordinary-restart-and-live-source-discovery-2026-12-04).

With someone at the Surface, use the [Surface USB boot procedure](https://support.microsoft.com/en-us/surface/drivers-firmware/boot-surface-from-a-usb-device).
At Kingston GRUB press `c`, enter `configfile /camera.cfg`, then start macOS.
Verify the reported driver after login. A login-window remote agent cannot
operate GRUB. [Automatic login](https://support.apple.com/en-us/guide/mac-help/mchlp1158/mac)
would not solve that and would expose the desktop to someone with physical
access. The installed login observer reads driver state; it does not log in
or resume an interactive coding session.

## GPU trial versus normal boot

Some combined trials include the driver but still withhold camera and
radio startup until the preceding hardware checks finish. An unconfirmed
release on `next.cfg` stopped both on that boot. A Wi-Fi password,
restarting the menu or toggling power cannot clear the stop.

The earlier passive GPU trial intentionally omits the Marvell kext. Orchard's
"driver not available" is expected there; entering a wireless password or
restarting the menu cannot load that driver. On this trial the **actual
internal EFI**, mounted read-only, was compared to the known normal
installation: the config and entire Marvell bundle matched, including its
Darwin 24.6.0 bounds. The normal radio launch daemon and startup script also
matched. The EFI was then unmounted. This is a file check, not a live normal
boot or connectivity test. After booting normally, check the Orchard driver
status and association before changing any settings.

## Display wake

On the passive GPU trial, the Intel panel stayed black after display wake
while UU Remote still worked. With privacy mode off, one app-scoped 60 Hz
mode cycle restored the physical screen without rebooting. See the
[tested recovery and evidence](references/DISPLAY-WAKE.md).

## Native Wi-Fi and AirDrop

On the installed station build use the Apple Wi-Fi menu. Orchard's
**Turn On Wi-Fi at Login** defaults on for supported station pairs.
This is a one-time power preference, not a firmware retry. The daily
menu now waits for a late port for up to four minutes. On the manual
[Bridge profile](FUSION.md#return-to-wi-fi-and-cameras), the foreground
station helper applies this preference after startup, not at login.
Run `./orchard check-defaults` as the
desktop user to distinguish an absent key (on by default) from a saved
choice. Off or an unexpected value returns 77. Use the menu on a daily
boot to change it. The check reads only that preference, not saved
networks. An enabled preference does not establish a connection.
Check `./orchard wifi` before changing
a network. **AirDrop in Finder** opens Apple's own window. A visible
window does not establish a working link; check `./orchard airdrop` and
test discovery and transfers separately.

## On the earlier Ethernet-style radio boot

- **Wi-Fi:** Click **Orchard**, then a saved WPA2 name. The scan-list trial
  also lets you click a nearby name. An unlocked network uses
  the open join command without a password; there is no automatic downgrade
  from WPA2. A lock means the network advertised privacy, not necessarily WPA2.
  For WPA2 Personal, **Remember this network** saves the password in the login
  Keychain after association. **Forget a Network** removes that credential
  without disconnecting. For manual entry use **Join Other Network...** and
  explicitly choose **WPA2 Personal** or **Open (no password)**. There is no
  enterprise, WPA3-only or Enhanced Open implementation. This is Orchard, not
  Apple's Wi-Fi item. A captive portal may still need browser sign-in after
  association. The helper cannot switch away from an active Wi-Fi link.
- The earlier driver completed a scan reporting 24 BSS entries, but
  its ABI cannot return names. It does not fabricate a list from prior profiles.
  The administrative scan reader returns unsupported on that build. The menu
  can be used for manual joins. This earlier driver does not provide
  native Control Center Wi-Fi or AirDrop/AWDL.
- **AirPods:** Connect one pair in Bluetooth Settings first, then choose
  **Orchard > Remember Connected AirPods for Login and Wake**. Grant Bluetooth
  access if macOS asks. Selection requires exactly one connected, paired device
  whose name contains AirPods. The selected address stays in the local user's
  preferences, not this repository. With prior Bluetooth authorization, the
  menu checks controller power and paired devices after 12 seconds on launch
  or 8 on wake. A late controller and a still-missing pairing record share
  up to five additional checks after delays of 4, 4, 8, 16 and 32 seconds.
  Only at daily native login, four more 36-second waits cover late
  combo firmware. This does not turn on a disabled controller or fix
  an unavailable USB transport.
  These are readiness checks, not repeated connection attempts.
  Revoked access, ambiguous pairing
  records or another connected audio device stop automatic reconnect. It makes at
  most one authenticated link request, skips a different connected Bluetooth
  audio device, and never switches audio output or disconnects a peer. A
  manual reconnect checks once. Sleep, changing the selection or turning
  reconnect off cancels pending checks and late selection results, not a link
  command already issued. A simultaneous macOS reconnect is reported by the
  paired device's actual connection state, even if Orchard's own request fails.
  **Turn Off AirPods Reconnect** forgets the selection without unpairing it.
  Keep using Apple's Bluetooth settings for pairing and [automatic switching](https://support.apple.com/en-us/104988).
- On the earlier normal-radio check Bluetooth was on, three AirPods-named entries were saved, none
  connected, and no Bluetooth audio output was present. No pair was selected
  on the owner's behalf. A remembered device is not a successful reconnect.
  Run `./orchard audio` before/after connecting, after sleep,
  and after login. Confirm audible playback on the intended pair; neither a
  Bluetooth link nor an available Core Audio endpoint proves audible output.
  On the subsequent full trial the owner confirmed automatic AirPods reconnect;
  the connected device and Bluetooth default audio route were also observed.

The menu has no elevated privileges itself. The existing root-owned Marvell
client receives the Wi-Fi password on a pipe. Scan names are held in memory;
no network names, peer addresses, or passwords are included in diagnostics.
No blanket sudo or privacy permission changes are required or installed by
this update. On another Mac without authorization, the menu reports failure.

### Rejoin a saved network on normal macOS

Open **Orchard** and click the name under **Saved WPA2 Networks**. On a
disconnected Marvell interface this requests WPA2 using the login Keychain.
If the secret cannot be read, Orchard opens the WPA2 password field; it does
not fall back to an open connection. **Forget a Network** removes the local
credential without disconnecting an active link.

If the password changed, choose **Orchard > Join with New Password...**
and select the saved name while disconnected. This opens a blank password
field locked to that name and WPA2 Personal. Leave **Remember this network**
checked to update Keychain after association. Cancel or a failed join does
not erase the old entry. Unchecking Remember removes the stored password
and Auto-Join selection only on success.

Saved names do **not** mean the AP is in range. Nearby protected rows are
shown only once, open networks are still offered without a password, and an
open row sharing a saved protected name is disabled. On the normal driver
opening the menu no longer requests a scan or a cached list. **Count Nearby
Networks** is a manual count, not a list. On the exact 24G720 scan-list
trial, opening the menu can request a fresh scan while idle with no saved
profiles, or a cached snapshot when connected or with saved profiles.
**Scan Nearby** manually refreshes the list when disconnected. Neither
build starts a new scan while connected or the join window is open. This
is the Orchard menu, not Apple's Wi-Fi provider or AirDrop.

**Apple Wi-Fi trials (24G720).** On binding-6 through binding-12 the updated Orchard uses
a leaf symbol beside its name, leaving the Wi-Fi symbol to macOS. Open
**Orchard > Wi-Fi Settings...** for Apple's network list and passwords.
The status row checks the Marvell station and its matching data port.
"Link active" is a link status, not an Internet test. "Station not ready"
can be expected before an attended manual start. The menu never starts
that radio. The settings shortcut does not populate Apple's cache or fix
an empty list; see [scan checks](NATIVE-WIFI.md#apple-scan-handoff).
On the optional native.cfg boot, allow the system startup job to run after
login. Do not attach or upload manually. Run `./orchard check-native-boot`
and check the result before doing a [traffic test](NATIVE-WIFI.md#verify-station-traffic).

**Forget an Orchard Network** removes the old Orchard password and its
Auto-Join selection only. It does not remove a network saved in macOS.
Use Apple's Wi-Fi settings to manage those networks. Orchard's Bluetooth
controls remain available on both kinds of boot.

For its own joins the menu requires one initialized, recognized Marvell Ethernet port.
Join, password replacement and scan stay disabled on unknown, retired,
native or unstarted trials. Saved credentials can still be forgotten.
`build/OrchardWiFi --radio-status` prints the reason and returns 77 if
Orchard cannot own a join, including on an active native link. Use
`./orchard wifi-link` to check that link. Sleep clears pending joins,
scans, form secrets and nearby names;
late client results cannot update Keychain on wake. Association also
requires an active link on the port where the request started. The older
helper reports phase and association, not a verified SSID or Internet access.

The menu reads and writes the login Keychain on a serial background queue.
A newer list refresh replaces an older one. Closing or editing the open
network form cancels that pending choice. Scans and joins check the driver
build, BSD interface name **and** registry entry ID, so reusing a port name
after sleep does not transfer a pending join or a cached list. A delayed
password update rechecks the active port before starting. Sleep drops queued
work and ignores late results; it cannot undo a system call already underway.

### Auto-Join after login or wake

Choose **Orchard > Auto-Join >** a saved WPA2 name. The check mark selects
one network for the next login or wake. This does not connect immediately.
Choose **Off** to keep the password but stop automatic attempts. Forgetting
that network also clears the selection. Upgrading the menu leaves this off
by default; saving a password does not silently opt in.

The login item waits 10 seconds on launch or 8 seconds on wake, with at most
two more readiness checks five seconds apart. It accepts only the normal
24G720 radio build pinned in `radio/start-trial.sh` and an initialized core.
There is at most one WPA2 join request per event. An active Marvell link,
manual join, scan, open form or sleep cancels the pending attempt. There is
no automatic open join, retry loop, service-order change or firmware upload.

Only a SHA-256 identifier of the exact network name bytes goes into user
preferences. This is not a secret or protection against guessing an SSID.
The password stays in the login Keychain. An updated executable might need
Keychain approval on a **manual** join. If unattended access is unavailable,
click the saved network instead. The menu never falls back to open security.

Build and verify without connecting. The queue test uses a simulated delay,
not the real Keychain:

```sh
bash scripts/build_menu.sh
build/OrchardWiFi --test-refresh
build/OrchardWiFi --test-radio-menu
build/OrchardWiFi --test-airpods
build/OrchardWiFi --test-new-password
build/OrchardWiFi --test-autojoin
build/OrchardWiFi --test-saved-menu
build/OrchardWiFi --test-keychain-queue
build/OrchardWiFi --test-open
build/OrchardWiFi --test-decoder
codesign --verify --strict build/OrchardWiFi
# Stage for next launch on an existing per-user installation:
python3 tools/update_menu.py build/OrchardWiFi
```

The separate optional `--test-keychain` creates and removes a random
test-service entry. It is **not** run by the installer.
Or use `./orchard install-menu` for build, non-UI tests and staging together.
For immediate replacement append `--restart` to the Python command **at
install time**, while idle. A byte-identical install does not restart.
On this Surface the staged build passed eight offline policy and menu tests, matched
the executable on disk and left the running menu PID unchanged. The original
`devices.cfg` reported a retired Wi-Fi build and no powered Bluetooth
controller. No on-air reconnect was attempted on that boot.

On the earlier normal boot, the refresh policy, synthetic Keychain and three join-window
checks passed. The installed binary matched the tested one, the login agent
was running and the Auto-Join, new password and Forget submenus were visible.
The normal menu opened with the scan phase still zero and the default route
unchanged. No network
was selected on the owner's behalf. Real association, DHCP and traffic after
login and wake still need verification; do not infer them from a check mark.

## Offline candidates

1. **Wi-Fi names:** `bash scripts/build_marvell.sh scan-list` applies the optional
   patch to a fresh pinned source tree. The normal build and its verification
   file remain separate. Both scan-completion paths copy a bounded snapshot of
   inline SSID bytes and the privacy bit. Selector 17 returns that snapshot to
   an authorized client. It does not expose BSSIDs, beacon memory, credentials,
   or a publicly readable IORegistry property. A privacy bit does not identify
   the authentication suite. Textual names are capped at 96 distinct name/flag
   pairs; hidden, malformed or non-displayable names are not selectable.
   Install just the built `orchard_scan_reader` in the root-owned Radio directory
   beside `marvell_fwupload`. It cannot write a register, start the radio, or join.
2. **Type Cover:** `bash scripts/build_typecover.sh` builds the pinned BigSurface
   HID plugin with an override confined to the USB Type Cover class. The live
   Type Cover has keyboard elements and a 400 ms quiet period. In the inspected
   upstream code, its keyboard dispatch did not update the last-typing time.
   The patch records only the time of ordinary key-downs. It blocks a new
   contact sequence begun in that interval until lift, forwards releases and
   lets an existing drag finish. Modifier-only shortcuts do not arm it. Host
   tests cover these boundaries. **USB only on December 19.** Before promotion, test actual
   typing, tap-to-click, intentional drags, four-finger gestures, wake, an
   external mouse, and the unchanged touchscreen on a separate boot.
3. **GPU:** The offline `gpu-visibility` profile removes the injected GPU-off
   behavior while preserving the Intel display configuration. No graphics
   driver is supplied by that change. `python3 gpu/cuda_pascal.py` returned
   unavailable on the normal boot, before issuing any GPU commands. See
   [GPU research](NVIDIA-RESEARCH.md) for the transfer and compute acceptance gates.

### Type Cover typing guard

`./orchard typing` reads only static I/O Registry properties. Exit 0 means a
single matching driver explicitly reports the guard enabled. Exit 77 means
that is unconfirmed. The unmodified driver on this Surface advertises a
400 ms quiet time **without** a guard marker. This command does not open a
keyboard, capture input or report identifiers.

On the tested USB 045e:0922 cover, keyboard/consumer reports 1–3 and
five-contact pad report 4 are separate. The upstream parent can process the
cached pad state again on keyboard reports. The candidate routes them
separately and looks at tip and mechanical button state, since a release
can still carry the previous contact count. It keeps no key identities or
positions. A missing or out-of-range quiet time, different product or
unrecognized layout leaves the upstream path intact. The touchscreen,
external mouse and gesture directions are outside this change.

Build with `bash scripts/build_typecover.sh`. For an offline rebuild,
set `ORCHARD_TYPECOVER_SOURCE` to the **Dependencies** directory from an
earlier build; only pinned Git objects are used, not its working files.
The build runs the patched callbacks and upstream count/power paths with
synthetic input under ASan/UBSan before compiling the kext. This checks
768 report routes, 16 fallback layouts, held palms, media keys, releases,
drag, four-finger input and sleep/wake state. It cannot test actual HID
timing or gesture recognition. Do not hot-swap the active input driver.

### Type Cover compatibility rehearsal

**2026-12-16 local, offline only.** At the time of this rehearsal the
Type Cover reported 400 ms without the guard marker. No boot entry
selected the change yet. On the original Surface checkout, after verifying
the [private daily reference](FIELD-GUIDE.md#daily-reference):

```sh
bash scripts/build_typecover.sh --compare
./orchard review-typing build/typecover.XXXXXX
```

Replace the last argument with the build directory printed by the
script, not the kext path. The script builds unmodified and patched
sources from the same commits, without local debug paths. Two builds
matched byte for byte for both executables and property lists. The
[replay](../tests/typecover_callbacks.cpp) now includes the actual
precision-mode wake method, alternating 32 normal wakes with 32 simulated
allocation failures. A failed allocation uses the scalar mode setter
instead of sending a null data object. Actual wake behavior remains untested.

The 10.12 project default picked the wrong property setter in three
classes, including the touchscreen. Raising the whole deployment target
to 15.2 changed unrelated slots. Instead, the build uses a
[private copy of the pinned SDK declaration](../trackpad/hid-property.patch)
for the property override. The shared SDK is unchanged.
[The comparison](../tools/review_typecover.py) checks these boundaries:

- All 4,018 dispatch slots in 16 unmodified classes matched the recorded
  daily binary. Only slots 253 and 322 on the Type Cover change with the
  guard. Matching slots do not establish identical function bodies.
- Of 549 imports, 512 resolved in the recorded boot collection and 17
  matched BigSurface and VoodooSerial exports. The same 20 reserved names
  were unresolved in the original and the candidate. Their 74 inherited
  table references matched; none was a direct external branch. This
  is not proof the candidate can load.
- On a temporary native-station and dual-video copy, a separately signed
  plugin took the existing entry's place for Darwin 24.6.0. The nested
  original plugin and all other files remained intact. OpenCore 1.0.6
  reported the same three inherited findings. Restoring the configuration
  and removing the temporary plugin restored the exact input tree.

The offline review does not write to USB, read keys or load a driver.
On 2026-12-17, `./orchard typing` on the manual `next.cfg` trial reported
both the 400 ms interval and the enabled marker. The automatic
[`work.cfg` profile](FIELD-GUIDE.md#automatic-usb) also carries the reviewed plugin. This is
not proof of correct palm rejection, clicks, drags or wake behavior.
Keep independent input and recovery for the physical checks above.
The internal daily driver has not been replaced.

For the original private checkout with the verified `work.cfg` inputs,
run `python3 -B tools/stage_work.py review-normal` as the desktop user.
This does not require mounting EFI. On 2026-12-17 it added the three
signed files to a disposable copy, checked the inactive and selected
configurations and found no additional OpenCore diagnostics. It then
restored the old selection before removing the inactive copy. The full
401-file reference and both loaders matched again. This is a rollback
rehearsal, not an installation or an input test.

### Plain boot input

**2026-12-19, this Surface only.** Internal boot on AC already has native
Marvell startup, combo Bluetooth support, front and rear video on demand,
Intel graphics, the touchscreen login agent and the five-second picker.
The Type Cover still uses the original plugin. The experimental USB
session reported the 400 ms guard but had zero sleep/wake cycles.
Do not force sleep during a GPU or radio trial.

The [internal candidate](../tools/normal_typing.py) starts with the private
401-file daily reference. It retains every original bundle. It selects the
signed Work guard only for Darwin 24.6.0. Older kernels select a separate
byte-identical stock copy because OpenCore rejects duplicate paths. Newer
kernels select the original nested plugin. This is selection policy, not
qualification of any other OS build. Recheck before upgrading.

The private checkout has a candidate at `private/everyday-plain/internal/EFI/OC`.
All eight feature groups matched. Both signatures passed, OpenCore reported
only the three inherited findings, and a disposable 407-file activation
and rollback restored all 401 originals and both loaders. The Kingston
contains the checked backup and recovery helper. No input hot swap, new
boot menu, live sleep test or internal installation was part of preparation.

For maintainers on the original machine, `python3 -B tools/normal_typing.py
review "$ESP"` uses an existing read-only internal EFI mount and the
two verified recovery volumes. `prepare` adds the USB recovery files only.
After the physical checks above on the guarded USB driver, the separate
`install "$ESP" --confirmed-input-and-wake` action requires the recorded
writable internal EFI, AC, working USB guard and complete recovery kit.
Afterwards, remount read-only, run `verify "$ESP"` and unmount. These are
actions of the same script as the desktop user, not startup commands.
No mode changes the running driver or reboots the machine.

For a guarded profile only, use UEFI Try Ubuntu with the internal EFI
unmounted. Inspect first; restore only if needed:

```sh
sudo python3 -B /cdrom/SB2/undo_typing.py
sudo python3 -B /cdrom/SB2/undo_typing.py --restore
```

This restores only the daily configuration and leaves six inactive files.
It refuses changed original files or an unknown configuration. Run this
before any older station rollback. The Linux command itself has not
been run against the real EFI. Keep all private backups out of Git.

## Isolated boot and rollback

### Dual video with network names

**Status: optional Kingston entry verified, not booted.** For this exact 24G720
Surface, one optional profile combines both color cameras with the earlier
scan-list radio. It keeps the five-second OpenCore timer, Intel display,
GPU-off policy, startup jobs and recovery profiles. It does not include
the retired native attach path or IR. This remains an Ethernet-style port
with Orchard's menu, not Apple's peer-to-peer Wi-Fi.

From a regular desktop on the original Surface, with its recorded Kingston,
Ubuntu recovery volume and private build trees:

```sh
python3 tools/stage_daily.py "$KINGSTON_MOUNT" "$INSTALLED_UBUNTU_MOUNT"
```

The default command reads the Kingston but writes only under the local
`private/` directory. The 385-file video and 382-file Wi-Fi inventories
are pinned. Independent readback found exactly one change relative to
`video.cfg`: Marvell executable UUID `858EAD68-CA1F-37AD-880B-770E1636FDD7`.
No profile, firmware, recovery manifest or hardware identity is distributed.

After private review, with AC and an independent network,
`--add-reviewed-usb` on the same command can publish
an additional `/SB2/daily` directory and `/daily.cfg`. Use `--check-usb`
for readback. Neither action changes the boot order or restarts macOS.
On 2026-12-13 the two new entries passed readback, including the
pre-existing SB2 inventory, shortcuts and 1,042-file recovery check.
Do not boot a trial without saved work and an operator present.

When qualified, the attended GRUB command is `configfile /daily.cfg`.
The existing radio startup job intentionally skips this UUID. Verify the
loaded scan-list driver, unstarted firmware and both idle cameras first.
The initial radio test is **manual**. Use `python3 tools/trial_devices.py status`
as the desktop user. Only on this profile with AC and the independent
en1 route, a local administrator can authorize one
`python3 tools/trial_devices.py start-daily` request (the helper uses
`sudo -n`). No retry on missing completion. Neither this command nor
the native station commands can start the other radio.
The full joint boot, traffic,
Bluetooth power, AirPods audio and camera switching are not confirmed.
Return via the separate `video.cfg` for color cameras and count-only radio
or the regular internal boot for the previous normal setup. Never select
`devices.cfg` to recover Wi-Fi.

### Earlier isolated candidates

`tools/stage_experiments.py` takes the private original EFI, matching 1.0.6
validator, and a new local folder under `private/`. It prepares two **separate**
OpenCore directories plus a GRUB menu and SHA-256 manifest. No USB or internal
EFI writes. The Wi-Fi trial keeps GPU power behavior unchanged and enables only
the optional Marvell kext on Darwin 24.6.0. The GPU trial contains no experimental
Marvell driver. Neither includes the new Type Cover plugin. The GRUB menu has
no automatic timeout. [OpenCore's loader](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Application/OpenCore/OpenCore.c)
uses its actual loaded image path for its storage root; this has **not yet been
boot-tested on this machine's modified loader**.

The prepared folders added no validator findings relative to the private
baseline; the baseline itself has findings. The Kingston was not present.
On its return, positively identify the previously boot-tested Ubuntu stick,
check recovery hashes, copy the kit as a **new** `/SB2/experiments` directory,
and compare every file against the manifest. Do not replace `EFI/OC`, the
original GRUB menu, or the normal EFI. Only after readback and saved work,
choose the isolated trial in GRUB via `configfile /SB2/experiments/menu.cfg`.
The normal radio startup service must skip the new driver's UUID: qualify it
manually on the trial boot, never relax that service's checks. Returning to
normal boot means restarting without this opt-in choice. An EFI fallback is
not a system-volume backup for graphics root patches.

For a menu-only rollback, pass the previous executable retained in
`~/Library/Application Support/SurfaceOrchard/Menu/OrchardWiFi.previous-*`
to `tools/update_menu.py`. This does not require a reboot. Turn off Auto-Join
and AirPods reconnect in the menu before switching to an older version.
