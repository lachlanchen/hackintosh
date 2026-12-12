# Intermittent stalls on Surface Book 2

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

## Read-only check

During a stall, run from the checkout as the logged-in user:

```sh
sudo -v
python3 tools/surface_orchard.py --check-stall 5
```

The command invokes only the system powermetrics sampler with noninteractive
sudo, for 1-15 seconds. It prints frequency, available die temperature,
estimated package power and recognized flags. No report is saved. Exit 2
means a THERMAL or PROCHOT flag was seen, 1 means no reliable reading, and
0 means neither was seen in that interval. Missing sensors are not zero.

Reduce sustained work when limited. Follow [Microsoft's Surface cooling
guidance](https://support.microsoft.com/en-us/surface/performance/fan-behavior-and-fan-noise-in-a-surface-device)
and check the physical cooling system before a sustained GPU experiment.
Do not disable PROCHOT, force fan settings, alter power limits or flash
firmware on the strength of these samples.
