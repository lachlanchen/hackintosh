# Intermittent stalls on Surface Book 2

## Plain desktop, December 29

Two ordinary starts published native Marvell Wi-Fi at uptime 182 and
183 seconds. Both passed an interface-bound Apple HTTPS check on
channel 36 with the independent default route intact. The Marvell USB
controller and Apple HCI were present. The owner reported working
Wi-Fi and Bluetooth. The live Apple bluetoothd executable failed
strict verification on both starts with BlueToolFixup loaded.
Do not infer a powered-off controller from this failure.

During the first desktop, the system reported display off at 18:42
and on at 19:06. These are not physical visibility measurements.
At 19:27 a read-only comparison against the base System volume
overlapped a gamecontrollerd SIGBUS report with an APFS compressed
inode page-in failure. The snapshot was busy. Several unrelated
utilities including umount and mount failed with SIGBUS as well.
The comparison is inconclusive. Do not repeat this mount or attribute
the storage failure to a specific plugin. Neither a GPU nor an AirDrop
request was being run. The system restarted.

The [startup gate](../../tools/bluetooth_health.py) now checks other
recent crash reports for explicit APFS page-in or data mismatch evidence
on the same boot, separately from the Bluetooth-only count. Replaying the
saved reports found one additional incident on the affected boot and
none on the next boot. The Bluetooth-only counts were zero on both.
Missing reports do not establish disk health. Back up important files;
do not run hardware tests on a boot with this evidence or failed
system verification.

## Join desktop

**December 29, 2026, local time, 24G720.** The first Join desktop
froze according to the owner. The last saved peer-client event found
was an observer at 16:20:17; the inspected kernel log stopped at
16:20:25. The next boot began at 16:22:10. No matching submission
record, panic, watchdog report, GPU restart or APFS read fault was
found in the surviving evidence. Missing final events cannot establish
which operation was running when the machine stopped responding.
Spotlight document-ID messages are not APFS data hash failures.

On restart, Apple Bluetooth verified, the native station passed HTTPS
and the two cameras were registered. A file-provider CPU report and a
later thermal limit occurred on the **new** boot. Neither attributes
the earlier stall. The attended test stopped on the thermal limit
before issuing any hardware request on that attempt. Leave thermal protection enabled.

**Second stall.** Later temperature samples fell to 82-84 C. A fresh
attended check completed the media, channel, service, graphics, thermal
and identity checks. The owner saw the local alert, selected **Start
Once** and reported a freeze. Only `prompt` survived at 17:18:22.
The retained kernel log ends at 17:18:06, **before** the observed
prompt. There is no reliable last kernel call. In particular, the
absence of `confirmed` or `submitting` after a forced restart does
not exclude an actual submission. Do not repeat the Join request.

The third boot started at 17:23:59. The station again passed bound HTTPS
on 44, Bluetooth powered up, the camera extension was registered, and
the typing guard and touch client were present. The peer service saw
the station but reported a missing capability 33.196 seconds later;
no AWDL interface was present. No GTX result, transfer or IR frame
was established by these checks.

The peer command now syncs an ordered `preflight` record under the private
station directory. It records only completed checks. The separate
`progress` file belongs to the signed client's request path. A timeout
at `prompt` is not an AWDL pairing failure. A truncated record, a
missing result after `submitting`, or a changed record is not permission
to replay the request. Never publish either directory or user logs.

## Bluetooth system file

**Update:** After First Aid, the separately mounted System volume passed
verification. See [Bluetooth plugin isolation](#bluetooth-plugin-isolation)
before planning a repair installation on this machine.

**December 26, 2026, macOS 24G720.** The running station matched the
plain boot marker and binding-12, not Relay. The Marvell USB controller
was present while launchd reported repeated bus errors restarting
`bluetoothd`. Of 15 distinct current-boot SIGBUS reports, 14 contained
APFS compressed page-in failures and 13 contained data hash mismatches
(overlapping counts). Strict verification of Apple's system
`/usr/sbin/bluetoothd` repeatedly failed for x86_64. The same check
passed for `airportd`, `sharingd`, `rapportd`, `WiFiAgent`, `WindowServer`
and `ControlCenter`. The Bluetooth service recovered
and controller power returned without changing firmware, but verification
still failed. This does not establish SSD failure, tampering, a driver
fault or the cause of the earlier blackout.

The prior session's power log contains display-off and display-on events
without a matching system sleep transition in the inspected interval.
A panel can be black while macOS is still awake. Neither the user's
reported Relay attempt nor a black panel proves a particular boot path.

1. Save work. Confirm an independent, readable backup of important files.
   An EFI recovery stick is not a backup of user data.
2. Run `./orchard bluetooth --health` as the desktop user. It checks the
   Apple signature and counts matching incidents among at most 64 recent
   reports, without printing identities or raw logs. Missing reports do
   not prove health. Exit 77 stops trial readiness, not the daily services.
   `--controller` checks power separately. A timed-out profiler probe
   terminates its own process group, not the Bluetooth daemon.
3. If verification fails or APFS faults recur, pause experiments. Plan
   [Disk Utility First Aid](https://support.apple.com/en-us/102611)
   from a known compatible recovery environment after backup. A clean
   filesystem check does not restore a damaged signed executable.
   If needed, plan a [macOS repair installation](https://support.apple.com/en-us/102655)
   compatible with this bootloader and the pinned build. Do not replace,
   re-sign or exempt the daemon or assume a newer build supports these drivers.
4. Verify the installed system, recovery pair and fresh boot again
   before considering attended checks. Do not treat clearing crash
   history, a changed boot UUID or a working audio session as repair.

The plain `./orchard check-defaults` command now includes the same
system-file and current-boot incident check as Relay. Missing boot
identity, an unverifiable file or a matching read failure returns 77
even when all startup jobs match. The other results are still printed.
With `--usb`, a failed prerequisite suppresses boot recommendations
without treating the media as bad. This is a readiness check only. It
does not unload drivers, turn off daily services or repair the disk.

### Recovery route on the original Surface

**December 26 follow-up.** The user confirmed an independent backup.
Among 95 readable local system incident reports checked, only the 14
Bluetooth reports above contained APFS triage entries. A clean quick
check at the previous startup predates these errors. It was not a full
filesystem check. Live verification can stall this running system and
cannot repair it (`man fsck_apfs`, option `-l`).

Read-only checks matched the Recovery volume to the startup APFS group,
found a chunklist and 15.7.7 (24G720) version record, and passed
`hdiutil verify` on its BaseSystem image. This checks a stored checksum,
not a successful recovery boot, an installer version or disk health.
The installed internal EFI matched the original daily tree and both
temporary mounts were removed. Its picker is enabled for five seconds,
with auxiliary entries hidden and signed DMG loading selected.

The same image mounted read-only with a 24G720 system version inside.
Its `bluetoothd` passed strict verification against Apple's anchor. Its
x86_64 CodeDirectory hash matched the installed executable's declared
one, but the installed executable failed verification. Comparing only
the 11,045,248 bytes of each Intel slice (not the differently packaged
files), three 4 KiB page ranges differed. Both mounts were removed. A
matching declared hash is not a successful verification of the code.
This is evidence of a content discrepancy, not a diagnosis of its cause
or proof that it explains every Continuity failure.

The [full installer list](https://support.apple.com/en-us/102662)
on this Mac did not offer 24G720 at inspection time. A matching Recovery
image does not guarantee that a reinstall will offer this exact build.
Do not transplant individual binaries from Recovery into the
[system volume](https://support.apple.com/guide/security/signed-system-volume-security-secd698747c9/web).

For an **attended** maintenance boot on this specific installation:

1. Save work and connect AC. Keep the separate backup safe. Use the
   ordinary internal OpenCore picker without the Kingston, not a GRUB
   driver trial. Press **Space** at the picker to reveal the hidden
   [macOS Recovery entry](https://github.com/acidanthera/OpenCorePkg/blob/master/Docs/Configuration.tex#L3192-L3207).
   Choose Recovery for the installed macOS. Do not reset NVRAM or
   change the default. If missing, go back to ordinary macOS.
2. In Disk Utility choose **View > Show All Devices**. Follow
   [Apple's First Aid order](https://support.apple.com/en-us/102611)
   for the affected macOS volumes, working upward to the APFS container.
   This is a shared Windows/Linux/macOS disk. Stop for review before any
   operation on the whole partition map. Do not erase, repartition,
   update or accept a different OS build as part of this check.
3. Return to plain macOS. Verify `./orchard bluetooth --health`,
   `./orchard startup` and current device state. If the same executable
   still fails, plan a compatible system repair, not an experimental
   USB boot. A backup and clean filesystem metadata alone do not
   demonstrate that the executable is readable and valid.

### Bluetooth plugin isolation

**December 27, Work, macOS 15.7.7 (24G720).** The running system used
an APFS snapshot. A second, read-only mount of the corresponding sealed
System volume had the same build, inode and size for `/usr/sbin/bluetoothd`.
Strict all-architecture verification against Apple's anchor passed there,
but failed on the running path. One comparison found a single differing
byte. A later comparison found four differing 4 KiB pages. At that check
`BlueTool`, `airportd` and `sharingd` matched and verified on both mounts.
The temporary mount was removed. Current-boot SIGBUS count at inspection:
zero. This comparison is not a full disk check, nor are the two mounts
guaranteed to expose identical snapshots.

Work loaded Lilu 1.7.2 and BlueToolFixup 2.6.9. Upstream reports describe
[Bluetooth APFS page-in failures](https://github.com/acidanthera/BrcmPatchRAM/pull/46)
and [unintended changes on macOS 15.4+](https://github.com/acidanthera/BrcmPatchRAM/pull/45).
These are leads, not proof of cause on this build. Neither proposed patch
was installed. No Apple file, signature policy or crash report was changed.

The separate Kingston entry `clean.cfg` changes only the Enabled flag
for BlueToolFixup in the 388-file Work profile. The plugin stays on the
stick but is not selected. No new kernel extension, boot argument, default
or firmware request. The same automatic station, camera services, Intel
display and typing guard remain selected. Bluetooth power and audio
without the plugin need a real test. This option is not a GPU or peer trial.

1. On this original installation only, the maintainer uses
   `python3 -B tools/stage_clean.py prepare` for the private copy and
   `publish` once on the affected Work boot with the paired recovery volumes.
   Use `check` for readback. A failed health check still blocks hardware trials.
2. After confirmed readback, save work and shut down. Keep Kingston,
   keyboard base, AC and independent en1 attached. Hold Volume Down on
   power-on. At GRUB press `c`, enter `configfile /clean.cfg`, then choose
   macOS and sign in promptly. Leave Camera closed.
3. The maintainer runs `python3 -B tools/stage_clean.py after`. It requires
   a different boot, the USB station and 400 ms guard, and a recognized
   extension inventory without the plugin. It checks strict verification
   and recent bus errors before requesting controller power, then rechecks
   after that query. Review service integrity separately from Wi-Fi,
   controller power, audio and video. Recheck `./orchard bluetooth --health`
   after normal use. No new crash in a short interval is not proof of repair.
4. If startup or Bluetooth regresses, return to the unchanged `work.cfg`
   or ordinary internal boot. Those profiles still include the suspect
   plugin. Do not promote the change to the internal EFI without evidence
   of both integrity and working devices.

### Clean result

**December 27, new physical USB boot, 24G720.** The recorded boot changed,
the USB station and 400 ms Type Cover guard matched, Lilu loaded and
BlueToolFixup was absent. Apple verification passed before and after
the controller query, with zero current-boot SIGBUS, compressed page-in
or data mismatch reports at inspection. This supports a runtime interaction
on the previous boot. It does not prove that every stall had the same cause.

The radio job completed, Wi-Fi joined once, the same link returned HTTP
200 on six Marvell-bound samples over two minutes and the independent
default route stayed in place. The camera extension advertised front and
rear color formats and the touchscreen had one login client. No new image
or physical input test. No GTX endpoint, passive IR or AWDL pair on Clean.

The Marvell USB function and connected Apple HCI existed. However,
`./orchard bluetooth --controller` reported PCIe and power off. The
first launch picked PCIe and BlueTool timed out. Restarting the service
after USB enumeration alone did not change selection. A temporary
external-controller preference did not help and was removed, restoring
its previous absence. A one-launch USB transport setting was recognized
but a later decision still picked PCIe. No firmware retry or pairing reset.
Strict verification continued to pass. Do not automate those service
restarts or promote Clean to internal boot. See [Mesh](../FUSION.md#mesh).

### Mesh and plain restart

December 27, macOS 24G720. Mesh selected USB instead of PCIe and the
Apple service verified. Native Wi-Fi joined once, selected an IEEE 802.11
medium and passed six interface-bound HTTPS checks over two minutes.
Both color formats were published; the touchscreen client and 400 ms
typing guard were present. No live GTX, peer request, camera capture
or infrared exposure was issued in this session.

The Marvell USB device was initially unconfigured. The
[USB probe](../../tools/marvell_hci.c) verified the internal port,
revision and two-interface layout before a normal, non-seizing open.
Configuration 1 published the HCI and synchronous audio interfaces.
A subsequent Read Local Version returned HCI 8, LMP 8 and manufacturer
72. This is physical communication with the controller, **not** a powered
macOS transport. The probe is not a startup job. The diagnostic build is:

```sh
xcrun clang -std=c11 -Wall -Wextra -Werror -Wno-deprecated-declarations -O2 \
  tools/marvell_hci.c -framework IOKit -framework CoreFoundation -o build/marvell-hci-inspect
build/marvell-hci-inspect --inspect
```

Inspect reads the device layout. Configuration and version requests are
separate maintenance operations, not appropriate on an in-use controller.
The [parser tests](../../tests/marvell_hci.c) do not open hardware.

The Apple boot script timed out. A temporary automatic firmware update
opt-out let boot and init finish. Controller selection then explicitly
rejected the Marvell vendor as an external dongle and could not locate
the internal controller. The external-controller preference was read but
did not change the outcome. Both previously absent settings were removed.
The cached helper was restarted after repeated reason 114 failures.
Zero additional launches in a 48-second window; Bluetooth remained off.
Do not automate this experiment or overwrite pairing settings.

The owner reported a blackout and restarted. A short log search did not
identify the cause. Plain boot was identified by the normal station marker,
binding-12 and the dual video driver. A bound HTTPS request succeeded.
The Bluetooth daemon opened Marvell USB, but its live signature failed.
A separate read-only mount of the sealed System volume verified at the
same build, inode and length. One 4 KiB page differed in the first sample,
zero in the next; live verification failed again after unmount. No recent
current-boot SIGBUS or APFS page-in fault was found. A transient good
result is not repair. Leave live hardware trials paused and recheck on Clean.

### Start and plain restart

December 27, 24G720. On Start, both the USB selection and internal HCI
match were present. The Marvell device was initially unconfigured.
One non-seizing configuration request published HCI and audio. A single
Read Local Version request encountered a status event before completion.
The [probe](../../tools/marvell_hci.c) can now receive a pending reply
without submitting another command. It observed a credit event (opcode
zero) and a queued completion showing HCI 8, LMP 8, manufacturer 72.
This identifies the queued event, not its sender. The reader still stops
on malformed input or a failed version status and limits the wait to four
events within two seconds. This is not a startup task.

The Apple service verified on Start. After one service restart, USB was
selected but the boot script timed out after 30 seconds. The owner
reported a freeze during the subsequent graphics observation in peer
preflight. No peer confirmation or GPU request was sent. Timing alone
does not attribute a freeze to a driver.

On plain restart the Bluetooth executable failed strict verification.
No current-boot SIGBUS or compressed page-in failure was reported by
the health check. The station stopped at configuration before firmware.
Both color formats were advertised and one touch client was present.
No radio retry, camera activation, EFI or startup replacement.

The unmounted 62 GB Kingston retained its MBR and matching FAT32 layout
fields in the main and backup boot sectors. Read-only `fsck_msdos -n`
reported incorrect parent clusters in `/SB2/START` and `/SB2/HCI`
(exit 206). All 1,042 recovery files **on the installed Ubuntu volume**
matched its own manifest. That does not verify the USB rollback helpers
or prove the stick will boot. Do not initialize it. Image the physical
stick before repair, then check the filesystem, recovery pair and
boot payloads before using it again.

The previous copy into a temporary subdirectory followed by a move
to its parent reproduced the same error on a disposable macOS FAT32
image. The [publisher](../../tools/stage_front_id.py) now stages and
renames within the same parent, refuses replacement and checks the final
tree before writing the shortcut. The new image passed all three check
phases. This prevents that move, not a repair of existing entries.
To run the opt-in test from the project root on macOS:

```sh
ORCHARD_FAT_FIXTURE=1 PYTHONPATH=tools:tests python3 -B -m unittest test_daily_profile.DailyTests.test_fat32_parent_on_disk
```

### Kingston repair

**December 28, 24G720.** The original external DataTraveler was identified
by its USB descriptor, size and partition layout, separately from the
internal Ubuntu volume. Both FATs agreed. The private backup included
the MBR, partition headers and all clusters through the last allocation;
the unallocated tail was left sparse. A repair on a separate copy changed
only four bytes in the two parent cluster fields. The copy then passed
all three phases of the read-only filesystem check.

On the unmounted physical partition, only the two matching parent
corrections were accepted. A fresh read-only check exited zero with
29,919 files and the same free space. Disk Arbitration still reported
no filesystem until a normal mount at a separate mount point succeeded.
The Kingston mounted read/write as FAT32 without formatting.

The stored recovery pair identity, 1,042 installed recovery files, USB
rollback helpers, boot chain, menus and reviewed driver profiles including
HCI and Start all verified. No internal volume, startup driver or boot
selection was changed. This is a file check, not a physical boot test
or clearance to repeat a stalled hardware trial.

### After maintenance

**December 27:** after the owner reported completing First Aid, the
next plain boot still failed strict verification of the x86_64 slice
of Apple's Bluetooth service. No new SIGBUS reports were found at
that check. This does not repair or validate the executable. Continuity
diagnostics now skip Bluetooth profiling on a failed check and can still
inspect Handoff preferences and listeners without reading the clipboard.
The full installer request for 15.7.7 returned "Update not found".
Check the offered build before considering a
[macOS reinstall](https://support.apple.com/en-us/102655); the driver
review is specific to 24G720. No OS upgrade, root volume modification
or hardware trial was performed for this check.

Keep the [short Disk Utility instructions](../FIRST-AID.md) on a
second device. For the original Surface, run
`./orchard after-restart --prepare` once on plain 24G720 **before**
shutdown. It writes only a boot-session fingerprint to a private 0600
file. No startup task, USB write, automatic restart or camera activation.
An unhealthy check can return 77 after recording the baseline. Do not
mistake a baseline for permission to run experiments.

After signing back in on AC, the maintainer runs
`./orchard after-restart`. It refuses the same boot, absent or unsafe
markers, a different OS build and trial markers. It never replaces a
previous baseline. For a later cycle, use a new short lowercase name
with `./orchard after-restart --prepare --checkpoint daily-1`, then
`./orchard after-restart --checkpoint daily-1` on return. Neither
operation replaces the original First Aid record. A missing named
record does not fall back to it. A boot change alone cannot prove
First Aid ran.

The check reports the Marvell startup claim and existing IPv4 link,
the matched dual camera extension and idle drivers, touchscreen client
ownership, Type Cover marker and Bluetooth USB enumeration separately.
Only on a new plain boot with clean service verification and no recent
current-boot bus errors does it ask for controller power. It rechecks
the service afterwards. A stock Type Cover can still return CHECK
without implying a failure of disk repair. No automatic retry.

**December 26 baseline:** verified the known link and dual camera
state. The old touch client was still present but disabled for the
next launch. The stock cover had no enhanced guard marker. The USB
controller was present but the service still failed verification.
The same-boot comparison correctly refused a post-repair result.

**December 27, next plain startup with the settled helpers.**
The [station published](../NATIVE-WIFI.md#station-readiness) and both
the Marvell USB function and Apple's HCI transport were present. The
service launch count did not increase over 45 seconds. No new bus
error was found, but strict verification of the installed Bluetooth
executable still failed. The controller check reads the registry, not
controller power, pairing or audio. Any current-boot SIGBUS now stops
trial readiness even without an APFS diagnostic. The available full
installers did not include 24G720. No system file was replaced.

**December 27, reboot preparation.** The read-only internal EFI matched
the original daily files, stock Type Cover and five-second picker.
The Kingston and read-only Ubuntu copy verified all 1,042 recovery files
and the rollback helpers. `./orchard daily-base --rehearse` completed a
fallback, interrupted switch and exact restoration on a disposable copy.
The three fresh private copies (internal, Work and Native) matched their
respective references. A full `check-defaults --usb` now checks the
original `native.cfg` shortcut and 385 files as well as the 388-file
Work profile. The short live check still hashes only Work and the
running trial. No boot media changed. The current `daily-1` checkpoint
recorded the unresolved service failure in the check output, not as a
repair result. Stay on plain macOS; another trial boot is not a fix.

## Steady desktop

**December 22, 2026, 24G720.** The operator reported a stall, followed
by a manual restart into plain macOS. The local single-use progress record
contains `prompt`, `confirmed`, `submitting`, `accepted`, `prepared`,
`attached`, `published`, in order. It ends at 10:44:37 local time.
There is no paired result, explicit refusal or timeout. Step 10 means
the worker returned from `registerService()` and rechecked the station.
It does **not** prove that BSD attachment completed. A sample can miss a
transition. The last saved step does not identify the blocked thread.
No corresponding new panic report was found. Do not repeat this request.

Earlier on this boot, the GTX completed the private double read and
released PCI. The infrared approval expired without an exposure; the
next color preview cancelled the ticket. Both color streams were stopped
and the viewer had quit before the peer request. No further GPU read is
needed to parse the saved data. The subsequent plain boot powered Bluetooth,
registered Camera 13, started touch and returned HTTP 200 via the Marvell
station on 36 without changing the default route. The subsequent
[Relay build](../FUSION.md#relay) moves binding out of the data-link
attachment callback and records [three intermediate steps](../NATIVE-WIFI.md#desktop-peer-startup).
This change is not yet a confirmed fix for the stall.

## Intel display watchdog

**December 21, 2026, plain internal macOS 24G720.** macOS restarted
after WindowServer missed 120 seconds of watchdog check-ins. Both sampled
stacks put its main thread inside IOAcceleratorFamily2 and
AppleIntelKBLGraphics. This was not a normal shutdown. Neither the discrete
GTX nor a manual peer request was active. This is distinct from a dark
physical panel with an otherwise responsive remote desktop.

| Local time | Retained evidence |
| --- | --- |
| 20:00-20:03 | 113 camera activity records on build 11 during the [WeChat call](../CAMERA.md#video-call-recovery), no matching GPU restart messages. No proof of delivery. |
| 21:26:04 | First recorded graphics hardware error on channel 22. This preceded the last Intel training run and installation of Camera 13. |
| 21:26-21:43 | 195 restart signals on that channel. 194 recoveries skipped with no channel associated. These are not 195 completed GPU resets. |
| 21:42-21:43 | WeChat, Terminal, a video decoder associated with UU Remote and a registry query were among the clients blocked behind WindowServer. Camera 13 was idle in the snapshots. |
| 21:44 | Next boot. Original station startup, Bluetooth power, touch service and Camera 13 registration verified. HTTP 200 over the Marvell interface; the independent route stayed unchanged. |

The watchdog identifies a missing check-in, not the triggering application.
Earlier that day 12 separate encoder-service crash reports named UU Remote's
server with AppleGVAHEVCEncoder on the triggering stack. All predated the
call. They are not evidence that WeChat, UU, the camera or a physical
GPU defect caused the reboot. No remote app was restarted or disabled.
For a controlled comparison, try the remote client's 1080p quality and
30 fps cap, with HDR and True Color off if available. Record whether the
local display also freezes. Do not disconnect the only recovery session.

### Before another hardware request

Run `./orchard graphics` from the signed-in user. The
[check](../../tools/graphics_health.py) observes 12 seconds of kernel graphics
events. It does not open IOAccelerator, make a display request, read chat
messages, save a log or run a background job. It checks the KBL framebuffer
activity on this particular target, including gaps and the stream trailer.
An ordinary display change at log level Fault is not itself a restart.
A current recovery event from the kernel is not discarded when the
stream ends early or loses its trailer.
Replaying the first 12 seconds of the incident caught both restart signals;
the preceding sample and a live post-restart window passed.

- A restart signal is a **stop**, even if the desktop is still moving.
  Save work if responsive. Do not cycle modes, kill WindowServer, repeat
  hardware requests or turn off the watchdog. Shut down normally when safe.
- Missing data also returns 77, not permission to launch a test. A clean
  sample cannot establish the state of the physical screen or predict
  future stability. It does not clear any previous stop on that boot.
- The attended board, IR and peer paths and the panel restore wrapper
  require this check. Positive live evidence inside an attended trial
  sets the existing private stop for this boot; an incomplete trace
  simply refuses that request. Before new device work, the three attended
  paths also require two usable thermal samples with no THERMAL, PROCHOT
  or junction-limit reading. Standalone graphics checks are read-only
  and need no administrator authorization.
  The Metal and SGEMM scripts also check it on the
  recorded CPU/build. Raw binaries do not provide the wrapper's guard.
  Daily station startup, camera availability, Bluetooth and touch never
  wait for these tests.

The attended peer request, AirDrop round trip, GTX status/ROM requests
and CUDA acceptance test keep a bounded observation open during the
operation as well. A live kernel recovery event records a private
per-boot stop. Missing or stale framebuffer events prevent a clean
result. Before opening Finder or submitting the next CUDA kernel, the
wrapper requires a current observation. The observer never interrupts a
driver call already in flight or skips its normal cleanup. It does not
save messages or use a camera. A software observation cannot see a black
physical display or continue once macOS itself stops running.

Some panel failures were reported **after** an apparently successful
GTX response. For the attended GTX power-status check and the separate
CUDA acceptance command, a single fresh framebuffer event after release
is no longer sufficient. Both keep the shared test lock and observe
another 30 seconds of Intel framebuffer events. A missing heartbeat,
stream error or detected recovery prevents a successful result. The
GTX status request keeps its pending marker through this interval.
The operator must still watch the physical panel. This is a diagnostic
interval, not a reset, a guarantee against later blackouts or an added
startup wait.

On the original plain boot the passive 12-second sample and a separate
30-second live observation completed; a second process could not take
the same lock. No GTX or peer request was made during that test.

No change to EFI, graphics firmware, power limits, sleep, remote access or
the system watchdog. The earlier [Visit stalls](#visit-desktop) have no
matching panic and must not be attributed to this failure without evidence.

## Visit desktop

**December 21, 2026, 24G720.** Two Visit sessions reached macOS.
The owner reported a stall near the peer startup workflow in both. The
retained evidence ends around the manual confirmation, not a proven
registry submission, Apple claim or driver fault. Neither session has a
confirmed GTX command or IR exposure at the stop. No matching panic
was found. The shorter second preflight did not prevent the second stall.
Do not diagnose a cause from the last line, or repeat the Visit request.

The machine returned to plain boot. The two recovery volumes were separated
and the 1,042 recovery files verified. Native Wi-Fi joined on channel 36
and passed six of six interface-bound HTTPS checks over two minutes
without changing the independent default route. Bluetooth was powered,
and the touchscreen service ran. The normal input
path reported 400 ms but lacked the USB typing-guard marker. The separate
[WeChat freeze](../CAMERA.md#video-call-recovery) is not proof of the
same failure. One battery pack reported 100% charge at 4.1% full/design.
The other pack had no fresh sample. This is not combined capacity.

A later sample during preflight had 151 readings in 15 seconds. Peak
open files were 6,721 of 10,240, with no low-headroom reading. The OS
reported a 100% CPU speed limit at the check. Neither sample covers
the earlier freeze. No system file limit, sync or power policy changed.

[Steady](../FUSION.md#steady) separates the startup stages and records only
fixed step names in the private checkout. This is a testable change, not
a demonstrated cure. Plain startup and its Intel display remain separate.

## Run desktop

**December 21, 2026, 24G720.** Run reached the desktop before a stall
and forced restart. A peer confirmation expired without submission.
Another preflight reached the required-channel report. No confirmed
peer-start, GTX board command or IR capture was recorded in this session.
The earlier iPad send failure is not evidence of a completed peer startup.
The last retained kernel messages included Intel graphics and flip events;
the same kinds of events also occurred on plain boot. No corresponding
panic report was found. The last log line is not a diagnosis.

After restarting without the test loader, the Surface showed the RP05
bridge without the GP106, powered Bluetooth, the camera service and the
touch job. The native station passed six interface-bound checks. The two
Ubuntu volumes were separated and all 1,042 recovery files verified.
A four-second thermal sample on this **later** boot showed 91-100 C.
It does not establish the temperature at the stall. No power policy
change was made. Keep the display and independent adapter available
for attended work; stop if the panel goes black or the system stalls.

## Earlier observations

**2026-12-12, macOS 15.7.7, i7-8650U, AC connected.** These are short
observations, not a controlled load test or proof of hardware failure.
The frontend and sensor emulation on this non-Apple machine are not
independently calibrated. Do not infer a temperature from clock speed.

| Sample | System average clock | CPU die reading | Reported flags |
| --- | --- | --- | --- |
| Busy Spotlight, 4 seconds | 2.51 GHz | 100 C | THERMAL |
| AC Low Power Mode, 4 seconds | 2.46-2.48 GHz | 99-100 C | THERMAL |
| Slow interval, 4 seconds | 401.9 MHz | 63-64 C | PROCHOT |
| Subsequent 5 seconds | 2.43-2.53 GHz | 77-81 C | RATL or no recognized flag |

Intel lists a [100 C junction limit for this CPU](https://www.intel.com/content/www/us/en/products/sku/124968/intel-core-i78650u-processor-8m-cache-up-to-4-20-ghz/specifications.html).
The later low-frequency readings coincided with significant lag. They do
not identify the initiator of the limit. The ordinary power-management
summary still showed all eight logical CPUs and a speed limit of 100%.
Microsoft's [October 2019 Surface Book 2 notes](https://support.microsoft.com/en-us/surface/updates/surface-book-2-update-history)
mention a 0.4 GHz fix in System Aggregator 182.1004.139.0. The local
Windows driver store has a later package, 182.2304.139.0. That is **not**
confirmation of the active firmware version or a diagnosis of the same bug.

## What changed

Several Spotlight PDF workers were active simultaneously. A count of open
PDFs linked the work to the **internal Ubuntu ext4 volume**, not macOS or
the Kingston installer. After checking the actual mount with Disk Utility,
Spotlight indexing was switched off on that one volume (`mdutil -i off`).
The filesystem stayed mounted. No index erase, filesystem edits by the
driver installer, sync database changes or changes to USB indexing. Existing
PDF work drained; a slow interval was still observed before recovery.
This reduces one source of background load, not proof of a permanent fix.
The AC-only Low Power Mode experiment did not clear THERMAL and was reversed.
The full power settings then matched the pre-test snapshot.

**Tradeoff:** Spotlight will no longer index files on that Ubuntu volume.
To reverse, first locate the current internal Linux mount using
`diskutil info`. Do **not** assume the old path or disk number: both Ubuntu
volumes have appeared under overlapping names. Verify internal PCI-Express,
UFSD_EXTFS4 and the expected size before running
`sudo mdutil -i on "$CONFIRMED_INTERNAL_UBUNTU_MOUNT"` and checking with
`mdutil -s "$CONFIRMED_INTERNAL_UBUNTU_MOUNT"`. Never use the all-volumes
switch. See [Apple's Spotlight disk settings](https://support.apple.com/guide/mac-help/mchl1bb43b84/mac).

## Independent sync activity

After the PDF work drained, `fileproviderd` still used more than one logical
core. Two short, in-memory filesystem samples contained 381 and 351 distinct
paths, with just four in common. In a separate sample, 455 of 459 paths
were under development `node_modules` inside synced Documents. These counts
are consistent with traversal of a large dependency tree, not proof of a
loop, an upload, or the cause of the 402 MHz clock drop. The corresponding
four-second thermal check showed 79-81 C with no THERMAL or PROCHOT flag.
No filenames, file contents or cloud database were saved.

Keep future high-churn checkouts and build products outside synced folders
(the driver checkout already uses `~/Local/Projects`). Moving or deleting
existing files under [iCloud Desktop and Documents](https://support.apple.com/en-euro/109344)
can affect other devices. No sync process was restarted, no project was
moved and no cloud setting was changed.

## System file pressure

Run `./orchard pressure` as the desktop user. It reads three kernel counters;
it does not enumerate documents, processes or network connections. Exit 2
means at least 90% used, fewer than 256 free slots, or system-wide ENFILE.
Those are warning thresholds, not evidence of a leak. Exit 1 means no
reliable sample; 0 means adequate headroom at that instant.

For brief peaks use `./orchard pressure --seconds 15` just before the
slow operation. This samples in the current process at 100 ms intervals
for 1-30 seconds without starting a new utility on every reading. It prints
the highest usage, free slots at that point and the number of low readings.
A gap of 250 ms or more stops sampling with exit 1 (2 if pressure was
seen); it cannot identify why the sampler didn't run. A changing ceiling
invalidates the window. Neither check changes a limit or saves a report.

**2026-12-13 local time, 24G720.** A local file read failed with **ENFILE**.
Two immediate samples showed 10,216 then 10,233 in use out of 10,240 total.
A pre-existing 2019 `limit.maxfiles` startup job ran once successfully with
both arguments set to 10,240. Hours later, usage had already fallen to
about 7,600 before intervention. No single app was established as the cause.
This is separate from the thermal observations above and the
[native Wi-Fi startup panic](../NATIVE-WIFI.md#startup-panic).

Apple's corresponding XNU source checks the
[system limit before allocating a descriptor](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/kern/kern_descrip.c#L1266-L1276).
The 64-bit [initial value](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/conf/param.c#L102-L106)
is three times [OPEN_MAX](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/sys/syslimits.h#L101).
These source values are **not** a recommendation to lower another Mac's limits.

On this host only, `sudo sysctl -w kern.maxfiles=30720` changed the
system-wide ceiling **for this boot**. Readback: 30,720 system-wide,
10,240 per process, launchd limits unchanged. An open/close check with
256 temporary handles passed. A subsequent 15-second window peaked at
7,627 of 30,720 in 151 readings, with no low samples and a longest gap of
110 ms. A separate four-second CPU sample measured
52-53 C with no THERMAL or PROCHOT flag. Neither proves future peaks are gone.
The installer never changes these settings. No login job was added, removed,
or edited. An ordinary restart reapplies the existing startup policy. For
an immediate rollback on this machine only, first verify usage is well
below 10,240 and the current limit is still the trial value, then use
`sudo sysctl -w kern.maxfiles=10240`. Recheck with `./orchard pressure`.

**December 26, plain boot:** the system-wide ceiling was again 10,240.
At 9,291 files in use that left 949 free. Repeating the temporary change
on this machine left the per-process and launchd limits unchanged.
Over the following 15 seconds, 151 samples peaked at 9,309 of 30,720,
leaving at least 21,411 slots free (longest gap 109 ms). This did not
correct the separate [Bluetooth file verification failure](#bluetooth-system-file).
Do not infer that file pressure caused the camera call to freeze.

## Read-only thermal check

During a stall, run from the checkout as the logged-in user:

```sh
sudo -v
./orchard thermal
# A longer sample instead:
./orchard thermal --seconds 10
```

The command invokes only the system powermetrics sampler with noninteractive
sudo, for 1-15 seconds. It prints frequency, available die temperature,
estimated package power and recognized flags. No report is saved. Exit 2
means a THERMAL or PROCHOT flag was seen or the die reading reached
the i7-8650U's 100 C junction limit. Exit 1 means no reliable reading,
and 0 means no such event was seen in that interval. The count of
sub-500 MHz samples with PROCHOT highlights the observed 402 MHz
pattern. A low clock alone does not establish throttling. Missing
sensors are not zero. A single quiet window cannot clear a system for
sustained GPU work.

Reduce sustained work when limited. Follow [Microsoft's Surface cooling
guidance](https://support.microsoft.com/en-us/surface/performance/fan-behavior-and-fan-noise-in-a-surface-device)
and check the physical cooling system before a sustained GPU experiment.
Do not disable PROCHOT, force fan settings, alter power limits or flash
firmware on the strength of these samples.

## Compute boot, 2026-12-15

On AC with Intel graphics active, the same two patterns occurred with
no GPU command submission. File Provider, Spotlight and a low-priority
local build were busy. The ordinary power summary did not flag a
performance warning. The sensor sample did:

| Window | CPU MHz | Die reading | Flags |
| --- | --- | --- | --- |
| Busy, 5 seconds | 2524-2549 | 100 C | THERMAL |
| After compilation, 4 seconds | 402 | 65-66 C | PROCHOT |
| After recovery, 5 seconds | 2936-3066 | 89-93 C | Neither |
| Follow-up, 4 seconds | 2930-3079 | 87-89 C | Neither |
| No compiler active, 4 seconds | 402 | 59-60 C | PROCHOT |
| Later, 4 seconds | 2459-2540 | 95-100 C | PL2_PL3, THERMAL |

Both Ubuntu mounts reported Spotlight indexing enabled on this boot.
The worker sample included 19 open data paths on the internal Linux
volume. No filenames were saved. The internal 184318689280-byte
UFSD ExtFS volume was checked against the recovery kit, volume identity,
PCI-Express bus and mount device, and its previous exclusion was
restored. Readback: internal Ubuntu disabled, Kingston enabled. No
global indexing, sync, power, fan or thermal policy changes. Check
the current mount again after restarting. Neither open files nor the
timing of recovery proves a cause. See the reversal steps above.

The slowdown returned with no build running. Media analysis and file
sync were busy. The battery service exposed one full pack at 143 mAh
of 3064 mAh design capacity with AC connected, not a combined reading.
These observations do not identify what asserted PROCHOT. System
services and charger settings were left alone. Pause hardware tests
and heavy builds during limiting.

## Bluetooth service restarts

On the second compute boot on 2026-12-15 the Marvell PCI endpoint was
present but the station driver was intentionally absent. There was no
Marvell 1286:204c USB controller. Two live Bluetooth service messages in
a 28-second interval reported failure to find the USB controller. A
separate 45-second check saw the launch count rise from 248 to 251
and the last exit code was 1. That is repeated service activity, not a
measurement of which process caused a stall. The modification date of
an older diagnostic report did not match the time of the incident.

Use `./orchard bluetooth` for a single snapshot, or
`./orchard bluetooth --seconds 45` to compare the USB presence and
launchd service on the same boot. The command doesn't start a radio,
use a Bluetooth API, enumerate peers or change pairing. Exit 2 means
at least two additional launches; 77 means the service or comparison
was not confirmed. A stable comparison (zero) is not a playback test.
On ordinary macOS wait for the native station to start, repeat the
comparison and check `./orchard audio` separately.

Do not disable the system Bluetooth service as a workaround. Marvell
firmware startup on the native profile previously brought the USB
controller online and the owner confirmed automatic AirPods reconnect.
The separate GPU qualification profile has no Marvell firmware loader.
No controller reset or agent change was made.

**Combined test, 2026-12-17.** After the 8897 firmware stage was
blocked on the previous evening's All Devices boot, the Bluetooth
USB controller remained absent. In 48 seconds the service launched
three more times with a nonzero last exit. A separate 39-second
live sample contained two messages about not finding the USB
controller. Counts only; no peer identities or raw messages retained.
The menu [skips its AirPods reconnect timer](../../menu/main.swift)
on the manual test profiles. Neither observation proves the cause of
the earlier panel loss or lag.

A later 55-second sample on the **same stopped boot** counted four
missing-USB-controller reports and four transport-initialization
failures. The service had passed 2,000 launch attempts on this boot.
This is an initialization problem before any pairing request. In the
same period, CPU-heavy document processing was also active with no
project documents open in those workers. The service count does not
establish the cause of CPU protection flags or a display failure.

The Bluetooth diagnostic now distinguishes a stopped combined trial,
a pending combo-radio stage and a station with no Bluetooth USB
function. Discard a comparison across stages. For a stopped test,
do not retry firmware, unpair headphones or restart system services.
At the next ordinary startup, verify that USB is present and the
service is stable **before** investigating audio or AirDrop.

### Dock and One

Physical One T on 2026-12-20: the HCI personality matched and macOS
selected the internal Marvell USB transport. The USB device had the
new label, but both USB interfaces retained the original product name.
The Bluetooth log reached device open and configuration, then reported
HCI initialization failure (restart reason 108). Three additional service
launches in 30 seconds, last exit nonzero. USB matching alone did not
restore power. This is a different boundary from a missing device and
does not establish that the interface names are causal. Wi-Fi traffic
and camera access were independently confirmed. No pairing was removed.

The 2026-12-20 Dock test is different from a missing radio. Marvell
firmware finished and the internal 1286:204c HCI appeared on HS06,
but there were three additional Bluetooth service launches in 45
seconds. A separate short system diagnostic sample still reported
USB controller lookup failures. There was no stable powered controller
or playback confirmation. Do not infer the cause of a display failure
or a thermal stall from this.

On this boot the USB service rejected one attempt to set its product
label through IORegistry (`0xe00002c7`). The original label remained.
Do not repeat it or restart the controller: this did not test the
pre-attachment personality below.

The [One](../FUSION.md#one) manual branch tests a codeless
[USB property match](../../tools/surface_bluetooth.py). On this
internal port, exact device revision, class and original Marvell
product it adds a local marker and the Bluetooth HCI product label
only. No USB descriptor, ID, controller firmware, security setting or
pairing database changes. The product name is a hypothesis, not a
confirmed fix. See the [BlueToolFixup discussion](https://github.com/acidanthera/BrcmPatchRAM/pull/39).

After the station firmware starts, run `./orchard bluetooth --controller`
to distinguish original/selected USB properties from macOS power.
Then run `./orchard bluetooth --seconds 45` to check the same service
lifetime. Confirm audio separately. An original label can work on
plain macOS; an altered label does not imply a running stack. For
rollback, boot Work or internal macOS. Neither loads this trial.

### Auto

With Auto's original USB naming the service restarted twice in 35 seconds,
reason 114. HCI selection failed before open. After the missing
[selection values](../DAILY-USE.md#bluetooth-at-boot) were supplied, the
next instance matched both interfaces of the Surface's USB device and opened
them immediately. The controller reported USB, powered on and LMP 8.
No further launches over 65 seconds. The old nonzero last-exit field is
historical, not proof that the new instance failed. One AirPods connection
and the default Bluetooth audio route were observed, and playback confirmed.
The internal EFI was verified read-only. No firmware re-upload or USB reset.

## Background CPU load

On the same compute boot, processor limits were still reported while
the test process was suspended. An 18-second sample of `efilogin-helper`
on 2026-12-15 had 5,093 default-level events from `EFIResourceBuilder`;
that is a count of messages, **not** 5,093 errors. The process used over
28 CPU-minutes in about 18 elapsed minutes and then exited without
intervention. There was other CPU and filesystem activity at the time.
The throttling had also been observed before this helper started.

Do not kill a login resource builder, disable indexing or modify a
recovery volume on this evidence. In particular, names differing only in
case can refer to different Ubuntu volumes here. Check the filesystem
device, not just a path. Use `./orchard thermal` and
`./orchard pressure --seconds 15` to distinguish a limited CPU from
file activity. Neither probe identifies a failing driver by itself.

### All Devices, 2026-12-16

Short samples on AC showed 100 C with THERMAL even without a build,
and a separate interval of 401.9 MHz with PROCHOT at 56-62 C. Both
behaviors occurred before the GTX trial. A descriptor sample was
5,846 of 10,240. An earlier attempt to lower the scheduling priority of
the busy file provider did not resolve the 401.9 MHz sample and was
reverted. Leave the system power settings and thermal protections alone.

On the same boot after midnight, repeated four-second windows
reached 100 C while several CGPDFService processes were busy. Later
a sample measured 73-83 C with the power settings unchanged. These
are not matched cooling tests. Neither the benefit of the external
cooler nor the cause of a specific stall can be read from that change.

At this login two Ubuntu mount names resolved to the same device. The
two Spotlight services were stopped individually during ordinary unmount
attempts and restarted, with both verified running afterwards. No forced
unmount. Only the verified installed ExtFS partition was remounted
read-only under a distinct name. The USB and internal device checks,
1,042-file backup and recovery checks passed before any hardware request.
These are observations on this machine, not an automated mount repair.
Never infer disk identity from a path, case, or a prior disk number.

### Next, 2026-12-17

After the manual board test stopped, Bluetooth USB was absent and
macOS recorded recurring Bluetooth service faults. This is not evidence
of a bad pairing. Compare with a powered controller after automatic
station startup. No firmware retry or service restart was requested.

During a separate twelve-second interval, both project build process
groups were suspended. One sample reached 100 C with THERMAL while
`efilogin-helper` was busy. Two subsequent samples were 60 C without
that limit. A later sample reached 95 C. This is evidence of throttling
without a running compiler, not a cause for a specific blackout or a
controlled comparison of the external cooler. The login service, power
settings and thermal protections were left alone.

**Same stopped boot, later on December 17.** A repeat
`./orchard bluetooth --seconds 45` found no Marvell USB controller and
three additional launches, last exit nonzero. An independent
`./orchard pressure --seconds 12` found no low headroom in 121 samples
(peak 7,229 of 10,240). Neither sample rules out intermittent failures
or establishes the cause of a panel blackout. The installed Ubuntu
volume still reported indexing disabled. No device, daemon, indexing
or power setting was changed.

The compile guard recorded a 100 C peak, including its pre-build
sampling period. Subsequent readings were 48-50 C, then 86-87 C with
the compiler suspended. For comparison on ordinary macOS, first wait
for automatic Marvell firmware startup, require the USB function at
both checks, and compare the Bluetooth launch count and CPU limits
before starting a workload. A running process by itself is insufficient.
Do not clear the combined-trial stop or erase Bluetooth pairings.

**Same boot, December 18 (local time).** The next 60-second sample
went from 3,429 to 3,433 service launches, last exit nonzero. The USB
controller was still missing. All 31 retained Bluetooth user-fault
reports from this boot had `isSimulated=1`, `EXC_GUARD` and
`os_fault_with_payload`. Count these separately: neither the number of
reports nor a single "running" snapshot measures how often launchd
starts the service. The reports do not establish what caused an exit.
Repeat `./orchard bluetooth --seconds 60` with a powered controller
before attributing stalls to this behavior.
