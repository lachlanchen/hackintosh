# Surface Book 2 full-trial record

## Pulse acceptance

**2026-12-31, macOS 24G720.** [Pulse](FUSION.md#pulse) and its Retry
fallback passed physical Kingston file readback; the new entry has not
been booted on the Surface. On plain boot the Marvell port passed bound
HTTPS and Camera 15 published both RGB formats. A 12-second observation
found no Intel graphics recovery signal. Apple's Bluetooth daemon
failed its signature check, so no live peer, infrared or GTX request was
made on that boot.

A later plain-boot run observed a successful Marvell-bound HTTPS request
and twelve follow-up checks with the live graphics observer. The
independent route was unchanged. This exercised the observer and station,
not the physical panel, the GTX, or peer transfers.

Use one attended Pulse boot with the independent network attached and
the charger and base connected. Before work, verify the Apple daemon,
on-screen desktop, working Marvell link and published RGB formats.
Test in separate steps:

1. **AirDrop:** Transfer a test file from macOS to the Apple device, then
   send it back. Verify the file content in both directions. Discovery,
   a chooser completion or an increase in network counters alone fails
   this check.
2. **GTX compute:** Require an actual GP106 queue completion, a
   numerically checked device result and verified quiescence/release.
   Confirm the Intel panel remains usable. A PCI identity, D0, VRAM
   capacity or host copy alone fails this check. Verify CUDA independently
   if an interoperable driver becomes available.
3. **Stability:** Confirm the physical panel and the independent
   connection through each stage, then recheck graphics recovery
   events, native Wi-Fi, Bluetooth audio and the camera clients.
   Use the [live graphics observation](references/STALLS.md#before-another-hardware-request)
   for the attended requests and file/compute tests. A current recovery
   signal stops follow-up work on that boot, even if the trace is cut short.
   No signal is not proof that the physical display remained visible.
   Any blackout, freeze, ambiguous release or new graphics recovery is
   a failure, not a reason to repeat that hardware operation on the
   same boot. Repeat successful checks on a later cold boot before
   promoting a candidate to normal startup.

Universal Clipboard requires separate copy and paste checks for text in
each direction. Infrared still capture is separate and has its own
attended privacy indicator and one-shot checks.

**2026-12-17, macOS 15.7.7 (24G720).** The [manual device
trial](FUSION.md#extended-timed-menu) identified GP106 A1, qualified a
private mapper, verified a training image in host memory and released all
twelve pages. Inventory required initialization. Board read or final
release was not confirmed; the trial stopped before the camera and
station steps. No GPU work was submitted. No new AirDrop transport was
established. For automatic Wi-Fi use ordinary startup or the separate
[automatic USB entry](FIELD-GUIDE.md#automatic-usb), not the manual trial.
Media readback is not a physical login test.

**2026-12-02 combined trial, macOS 15.7.7 (24G720):** The front camera passed
the cropped hardware test-frame check ([measurements](CAMERA.md#measured-on-2026-12-02-24g720-combined-trial)).
The GTX 1060 at 02:00.0 was in D0; with PCI command initially zero, the
bounded probe enabled memory decode, read PMC_BOOT0 `0x136000a1`, and
reported successful restoration. Intel acceleration remained attached.
The subsequent cubin check exited 77 with no macOS CUDA driver library:
no GPU commands were submitted and no NVIDIA training ran. Bluetooth was
visible to bluetoothd; no system `awdl0` was present. Neither AirDrop nor
Universal Clipboard was verified with an iPhone.

2026-11-26, macOS 15.7.7 (24G720). Results below refer to the opt-in full USB
trial unless specified. No sleep, cold boot, internal EFI update, firmware
charging changes or system upgrade was performed for this checkpoint.

| Area | Evidence | What still needs to pass |
| --- | --- | --- |
| GTX 1060 | PCI endpoint at 02:00.0. Identity kext attached but could not confirm D0 plus memory decode; no silicon register read on this boot. The sm_61 training cubin exists; the CUDA test exits 77 with no driver library. | On an isolated boot: record PCI command/PMCSR and PMC_BOOT0. Then GPU-owned memory, command completion, numerically checked kernel and actual training on NVIDIA. No working NVML or nvidia-smi. Intel training does not qualify. |
| Wi-Fi | Uploaded 723,540 firmware bytes with zero retries; scan reported 22 BSS and 9 named rows. User joined WPA2, DHCP and HTTPS verified through Marvell. Menu replacement preserved association and the default route. A subsequent interface-bound HTTPS check initially failed, then returned 200 on retry. | Live open hotspot, portal handling, sustained traffic, saved-credential rejoin, loss and recovery, and wake. Do not force reassociation when this is the remote link. |
| Apple Wi-Fi and AirDrop | SystemConfiguration reports Ethernet, CoreWLAN returned no usable interface list, no awdl0 observed. Apple Bluetooth works independently. | Native Wi-Fi provider, packet queues, scan/join/key events; actual peer discovery and send/receive with an Apple peer. A plist label or new icon is not a driver. |
| Bluetooth | Firmware exposed Marvell USB and bluetoothd opened it. Owner observed AirPods reconnect on opening the case. Connected AirPods and Bluetooth default audio endpoint observed. | Cold start, wake and sustained playback. No need for a second Bluetooth control or to change pairing. |
| Touch and typing | Previously confirmed physical touchscreen input; login service present. The Type Cover typing guard passes host tests but is not in this full boot. | Compare physical typing/taps with and without guard, intentional drag and lift, gestures and independent touchscreen input; repeat on wake. No axis remapping. |
| Power and panel | Display recovered in the earlier trial; see [display wake recovery](references/DISPLAY-WAKE.md). One battery visible on this boot. | Both battery packs, AC transition, base detach/reattach, sustained discharge and locally supervised sleep/wake including Wi-Fi, panel and input. |

## Wi-Fi

The installed Orchard menu uses the existing root-owned Marvell client's
`--connect-open` operation. It takes no passphrase or Keychain secret. Clicking
a secured name uses the WPA2 path, never an open fallback. Open joins refuse
a name also advertised as protected or stored as WPA2. The scan snapshot is
an observation, not an authenticated identity. Manual choice is available on
the older normal-boot driver that cannot return names. Keychain add/update/
retrieve/forget and the GUI prompt were tested; the owner's existing password
was saved locally without disconnecting. Open-AP traffic not tested.
The previous menu executable is retained for [rollback](DAILY-USE.md).

Use `python3 tools/surface_orchard.py --check-airdrop` (AppKit, SystemConfiguration
and CoreWLAN) for the read-only native-interface check. The **daily** driver
subclasses IOEthernetController. The [native trial](NATIVE-WIFI.md) is a separate
IO80211Controller build, not a change to the service name. The installed BootKC exposes an IO80211SkywalkInterface
vtable but not the legacy IO80211Interface vtable; finding symbols does not
establish a usable driver ABI. [Apple's AirDrop security guide](https://support.apple.com/guide/security/sec2261183f4/web)
describes BLE discovery and peer-to-peer Wi-Fi; an AP connection alone is not enough.

## GPU trial

**2026-11-27, normal boot:** The cubin acceptance test exited 77 because
the NVIDIA endpoint is absent in the normal profile; it sent no GPU commands.
The separate Ubuntu ext4 `/boot` now holds a 382-file, opt-in aperture profile
at `/OrchardTrials/OrchardGP106` relative to that partition. The publisher
verified 1,042 recovery files and hashed the existing Linux kernels, initrds,
GRUB config and environment around staging. After a clean unmount, a fresh
read-only mount passed the full 382-file comparison and was unmounted again.
The publisher did not write the ESP, USB,
GRUB settings or NVRAM. No unattended trial boot was requested.

The read-only verifier is `python3 tools/ext4_aperture.py --verify BOOT UBUNTU BUNDLE`.
The private staged directory is outside normal loader locations and must
not be promoted as a default. This is a storage alternative, not a second
working GTX boot: firmware must first be able to read the partition through
an ext4 EFI filesystem driver. The local rEFInd backup contains one;
[rEFInd's driver documentation](https://www.rodsbooks.com/refind/drivers.html)
describes loading it. GRUB being able to list an ext4 file is insufficient
proof that OpenCore can reopen its config from that volume. In an EFI shell
with that partition mapped, launch `FSn:\OrchardTrials\OrchardGP106\OpenCore.efi`
only after identifying the mount by its Linux kernels and GRUB directory;
never assume a fixed `FSn`. The validated USB publisher remains an alternative.
Removal consists of deleting only this optional trial directory on Linux
`/boot`; there is no firmware setting to revert.

**Independent ext4 readback:** The backup's rEFInd EFI driver identifies
itself as 0.12.0. The host comparison used that release's unchanged ext4
parser, compiled with a POSIX block reader. All 382 names opened from a
temporary image of the actual unmounted partition and matched byte for byte;
an incorrect loader reference failed. Superblock flags were `3c/2c2/46b`
(compat/incompat/read-only compatible), with 4 KiB blocks. The test removed
its private image on exit. This checks file lookup, not the EFI protocol
binding, Surface firmware policy, OpenCore picker or NVIDIA hardware.
Reproduce with the pinned [rEFInd source archive](https://deb.debian.org/debian/pool/main/r/refind/refind_0.12.0.orig.tar.gz):

```sh
python3 tools/check_refind_trial.py /dev/disk0s6 /Volumes/Ubuntu build/refind_0.12.0.orig.tar.gz
```

**Do not launch the trial from a shell or GRUB started by normal OpenCore.**
The actual trial binary looks up the OpenCore bootstrap protocol and returns
`EFI_ALREADY_STARTED` on success (the return value is `0x8000000000000014`).
This agrees with the [upstream entry point](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Application/OpenCore/OpenCore.c#L280-L291).
A separate rEFInd or EFI shell must start from firmware/independent USB
*before* OpenCore. The inherited native ext4 filesystem must be able to open the
profile. A five-second picker is not a watchdog for a frozen kernel driver.

**Wi-Fi, same boot:** Six menu checks passed (including a real AppKit menu
and password panel and an isolated Keychain test). The running menu binary
matched the tested build and retained its predecessor for rollback. Saved
WPA2 names are now clickable even with the count-only normal driver.
No live reassociation, physical keyboard/touch test, sleep, or AirDrop
transfer was performed during this update.

The [native Pascal launch checkpoint](NVIDIA-RESEARCH.md#preparing-the-native-pascal-training-launch)
now covers the fixed cubin's instruction and parameter bytes, 24 queue
descriptors, command packets, FIFO entries and per-step release targets.
Two host builds produced the same 32 KiB fixture (SHA-256
`013f772e014df984ed1ba5635aabc4b46dc582470cbaa8a04891074d904d3b86`).
The live CUDA test still exited 77 on normal macOS. No device queue was
created, no completion was observed and no weights were returned from the GTX.
The physical aperture boot remains the next on-device step.

The [macOS training-memory component](NVIDIA-RESEARCH.md#training-memory-on-macos)
now compiles as a kernel object; all slots of its five-page Pascal translation
tree passed host checks. Live normal macOS reported no I/O mapper, despite
firmware advertising two remapping units. No memory was mapped for the real
GPU. Do not promote the register-only aperture profile to a DMA trial.

`bash scripts/build_gp106.sh aperture` runs the host rejection/restore tests and
builds OrchardGP106Aperture. `python3 tools/gp106_aperture.py --stage <built-kext>`
validated 382 offline boot files. The new marker is absent from both the normal
boot and the existing full trial. An exact device in D0 with verified BAR0 may
temporarily enable memory decoding for one read; no reset, bus-master enable,
DMA, power-state write or GPU workload. A failed restoration check is a failed
trial. GPU work must not take down the Intel display or the only remote link.

`python3 tools/gp106_aperture.py --usb <kingston> <installed-ubuntu> <built-kext>`
only publishes a new optional entry after verifying media and recovery hashes.
This boot's case-colliding mount names both resolved to the internal disk. The
installer refused **before any write**. Do not select a new entry until its
readback passes on a distinct mount. No forced unmount. Normal boot unchanged.

### Installed Ubuntu handoff

**Remote normal-restart setup:** A read-only mount of the internal ESP on
24G720 matched the known normal OpenCore plist exactly: visible picker, five
seconds. The alternate rEFInd config on that ESP also says five seconds.
The new GPU aperture profile and the installed Ubuntu handoff now use five
seconds for the inner OpenCore picker, with the rest of their config unchanged.
The historical USB suite/Ubuntu recovery GRUB is a separate menu; its loader,
default and existing profiles were not overwritten. No firmware priority
change was made. The trial routes UEFI boot variables, so the macOS startup
volume reported by bless does not prove the underlying Surface firmware order.

On this machine a UUID-specific macOS fstab rule now reserves
`/private/var/SurfaceOrchard-Kingston` for the previously identified FAT
partition. All preceding fstab rules were preserved and Darwin's own parser
read back the new entry. This applies at the **next mount**, not retroactively
to the shadowed volume. The per-user `aperture_after_login.py` job is armed
for the next graphical login: it verifies recovery and the existing boot
files before publishing the opt-in profile. Check
`private/last-gpu-usb-stage.json` for the current boot session and a
`verified` result with 382 files. Never interpret job installation as a USB
readback. This does not boot the experiment. Use the Ubuntu handoff below
only if macOS cannot publish it.

Rollback: use `sudo vifs` to remove **only** the line naming the dedicated
Kingston mount point; do not restore an entire older fstab over other edits.
The backup is private. Remove the per-user
`art.lazying.surface-orchard.stage-timed-gpu.plist` login agent to cancel it
before it runs. Neither action changes the internal EFI.

The attached Kingston and the installed Linux filesystem still shadowed one
another on macOS. Normal unmounts were declined; neither filesystem was forced
offline. On this SB2, `tools/prepare_aperture_linux.py` staged a private package
under the installed Ubuntu user's home. It identified the physical Kingston USB
device above its FAT IOMedia, verified 1,042 recovery files, and read back the
three changed files. A local rehearsal using the staged package reconstructed
all 382 reviewed profile files byte-for-byte. This was **not** a USB installation
or a hardware probe.

1. At the Surface, save work, leave AC, keyboard base and Kingston attached,
   and boot **installed Ubuntu**, not the USB's live session.
2. Run `python3 ~/Orchard-GPU-Trial/publish_aperture_linux.py` as the desktop
   user. It may request authentication for a read-only checksum of an
   inaccessible backup. The writer itself does not run as root. Wait for
   **PASS: 382 USB files and /aperture.cfg verified**. On STOP do not select
   this trial. No default loader or internal EFI is written.
3. After PASS, shut down and boot the Kingston (Volume Down + Power). At its
   Ubuntu GRUB menu press `c`, enter `configfile /aperture.cfg`, then select
   the usual macOS volume in OpenCore without setting a default. This GPU-only
   profile omits the experimental Marvell radio. Keep an independent network
   available; Realtek en1 passed a source-bound HTTPS check before reboot, not
   a post-reboot connectivity test.
4. Confirm the physical Intel display. The login observer reads the matching
   GTX child, initial PCI command and D-state, BOOT0, and the driver's restoration
   flags. A refused probe or an unconfirmed restore is **not** a silicon pass.
   The fresh cubin test on the older full trial still exited 77 (no CUDA library).
   If the new boot fails, power off, remove the Kingston and use normal boot.

### Kingston readback on macOS, 2026-12-02

The external DataTraveler FAT volume and installed Ubuntu now have distinct
mounts. The macOS publishers verified 1,042 recovery files and rollback
helpers, then verified both optional USB entries: 385 files plus
`/front-id.cfg` for the [front camera](CAMERA.md) and 382 files plus
`/aperture.cfg` for GP106. The Linux publishing step above is no longer
needed on this stick. Normal boot and the USB's default loader are unchanged.

Normal macOS 24G720 reported its Intel accelerator, no GTX PCI endpoint and no
aperture driver. The cubin test returned 77 before issuing a GPU command.
Test camera and GPU on separate USB boots. The GPU profile has no Marvell
driver; use the physical panel or an independent connection. It tests
silicon identity and restoration, not CUDA or display acceleration.

## Battery

**2026-12-02, running combined trial:** one AppleSmartBattery was attached
through SurfaceBatteryNub, SurfaceBatteryDriver and SurfaceSMBusController.
It reported 1,755 remaining, 1,755 full, 3,064 design and 253 cycles. That
57.3% full/design reading is neither whole-device health nor independent
evidence of pack wear. The SMBIOS exposed to macOS had no Type 22 battery
record for comparison. The new [two-pack reader](BATTERY.md) is built and
staged privately, not running. Its control returned 77 on this boot without
sending an EC request. No charging, sleep or firmware settings changed.

`python3 tools/battery_status.py` is read-only on both macOS and Ubuntu. Here
macOS publishes one installed battery: 649 remaining, 649 full, 3,064 design,
251 cycles, on AC, full and not charging. It reports 100% of its current full
capacity; full/design is 21.2% for that published pack only. It is not a
measurement of both packs, a diagnosis, or a reason to override charging.

The SB2 DSDT declares BAT1 and BAT2. For BAT2, RQST passes instance 2 and
RQSX uses target 1. In [the inspected BigSurface source](https://github.com/Xiashangning/BigSurface/tree/82826312a429ede6e6f8441d49de2e2096b69ae4/BigSurface/BigSurface),
SurfaceBatteryDriver hard-codes one battery, and SurfaceBatteryNub passes
the index as target with instance fixed at 1. Raising BatteryCount alone is
not a fix. Its getResponse also does not propagate short-reply length: a
future native implementation must validate actual bytes before using them.
Compare per-pack presence, units, full/design and remaining capacity with
Ubuntu on the same hardware, then implement read-only two-pack publication
before changing Apple's aggregate report. Use energy weighting, not the
mean of pack percentages. The Linux tool uses [power-supply units](https://docs.kernel.org/power/power_supply_class.html)
and labels estimates derived from charge and design voltage. No serials,
charger writes, thermal-limit edits or calibration commands.
