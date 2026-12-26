# Surface Book 2 battery telemetry

The normal macOS gauge currently exposes only one pack. The goal is to make
the gauge and power decisions reflect both physical packs without changing
how the embedded controller charges them. First obtain independently
checkable readings; do not publish an estimate as a system battery.

## Check the current boot

```sh
./orchard battery
```

Reads three IORegistry classes. It does not send a controller request,
poll in the background or change how either pack charges. Apple service
numbers are not physical slot identifiers. On this Surface the current
service exposes one pack, not a combined measurement.

- **Charge** is remaining capacity divided by last full capacity.
- **Full/design** compares last full capacity with nominal capacity. It
  is a reported ratio, not a calibration or a diagnosis.
- **Combined** requires a valid EC sample from both slots no more than
  30 seconds old. Exit 0 means both slots qualified. Exit 77 means no
  combined reading; any usable individual values are still shown.

The pinned [poller](https://github.com/Xiashangning/BigSurface/blob/3e55c388ff91b007f51d4d6085a1b3acbd447e28/BigSurface/BigSurface/SurfaceBattery/SurfaceBatteryDriver.cpp#L136-L215)
can substitute a fixed SP7 sample after a failed battery query. After
[conversion](https://github.com/Xiashangning/BigSurface/blob/3e55c388ff91b007f51d4d6085a1b3acbd447e28/BigSurface/BigSurface/SurfaceBattery/BatteryManager.cpp#L14-L29)
this matches 5,706 mAh for remaining, full and design, 7,570 mV and one
cycle. Under BigSurface the reader withholds this exact combination as
ambiguous. This is a heuristic, not proof a specific EC request failed.

**December 26, plain boot.** The published remaining and full fields
both matched 5,706 mAh, with 7,570 mV, one cycle, external power,
charging and zero current. Design capacity still read 3,064 mAh. The
old reader printed 100% charge and a 186.2% full/design ratio. For
one BigSurface battery the reader now also recognizes the combination
of the fallback capacity, voltage and cycle fields with its zero-rate
AC charging state, independently of design capacity. It withholds the
ambiguous pack values. It does not change the macOS gauge, infer the
base charge or substitute old Windows readings.

The [BigSurface adapter key](https://github.com/Xiashangning/BigSurface/blob/a7f87e343e431304b741c096e677bc72aabd2bc7/BigSurface/BigSurface/SurfaceBattery/KeyImplementations.cpp#L11-L29)
also has a fixed external-power record. On the 2026-12-15 compute boot,
the single BigSurface driver, AC flag, family 0xba and 60 W field matched
that pattern. The reader flags this as a possible placeholder, without
retaining an adapter identifier. It does not measure the charger.
[Microsoft lists 95 W](https://support.microsoft.com/en-us/surface/battery/surface-charging-requirements-and-power-supplies-surface-book)
for the 15-inch Surface Book 2. A macOS report of 60 W here does not
prove the charger is undersized or explain the CPU's 402 MHz limit.

## Compare with Windows without rebooting

`python3 tools/battery_status.py` reports the live macOS view without
changing charging. **100% charged is not 100% health**: the former compares
remaining to reported full capacity. A full pack can have a small fraction
of its original capacity. Don't use one pack's ratio for the whole device.

On a machine with its own trusted Windows system volume already mounted,
the optional reader can check older **combined** full/design readings:

```sh
python3 -m venv build/pack-check
build/pack-check/bin/python -m pip install --only-binary=:all: dissect.esedb==3.18
build/pack-check/bin/python -I tools/battery_status.py --windows-volume /Volumes/Windows
```

It opens the Windows SRUM database read-only and queries the
[energy usage table](https://github.com/libyal/esedb-kb/blob/main/documentation/System%20Resource%20Usage%20Monitor%20%28SRUM%29.asciidoc#L213-L233)
using an optional [ESE parser](https://pypi.org/project/dissect.esedb/).
Only rows explicitly reporting two batteries with consistent timestamps
and positive capacities qualify. It summarizes the latest such UTC day,
rejects mixed design capacities, does not resolve app or user IDs, and
doesn't export raw rows. Keep the database private.

On the recorded Surface, 25 two-pack samples were available from July 2026,
while macOS published just one pack in December. The historical range stays
under `historical_windows`, never in the live totals. It cannot determine the
present charge, the more worn pack, or the reason for a low reading. See
[Microsoft's capacity fields](https://learn.microsoft.com/en-us/windows/win32/power/battery-information)
and [battery report instructions](https://support.microsoft.com/en-us/windows/experience/power-battery/caring-for-your-battery-in-windows)
for a fresh independent comparison next time Windows is running.

## What the reader does

The Surface's own BAT1/BAT2 firmware methods send read commands to target
1 and select the pack by instance 1 or 2. The older BigSurface polling path
only asks for pack 1. Its ordinary reply API doesn't report the actual
length, so it cannot prove that a 119-byte BIX reply was complete.
The [patch](../battery/bigsurface-3e55c38.patch) uses the CRC-checked receive
path. A manual admin request sends only battery STA, BIX and BST, with no
payload. Each response must match its request ID, command type, category,
source, destination, instance, command and exact length. Each pack's presence
is checked again before publication; absent is distinct from failed.
The [Linux battery driver](https://github.com/torvalds/linux/blob/v6.12/drivers/power/supply/surface_battery.c)
independently documents the numeric layouts and units.

Only numeric telemetry leaves the driver. No serial numbers or model
strings are published. A two-second deadline stops progression on late
replies. A missing reply sends nothing further. A new request is allowed
after five seconds; sleep invalidates the sample. Battery information,
status and adapter notifications from the [existing subscription](https://github.com/Xiashangning/BigSurface/blob/3e55c388ff91b007f51d4d6085a1b3acbd447e28/BigSurface/BigSurface/SurfaceSerialHubDevices/SurfaceBatteryNub.cpp#L53-L99)
also invalidate it, as do base events if delivered. An event cancels an
in-progress snapshot or removes the rows, timestamp and completion flag of
a published one. It still reaches the original listeners. There is no new
event subscription. The reporter rejects
snapshots older than 30 seconds. Two valid, present packs are required for
a total. It sums energy before dividing: mWh is converted to uWh, and mAh
is multiplied by design voltage in mV (an estimate). It never averages two
percentages. No user client, arbitrary EC commands, charger writes, trip
point changes, performance mode changes or login polling are added.

## Reproduce

On an Intel Mac with Xcode and GitHub SSH access:

```sh
bash scripts/build_battery_trial.sh
python3 -m unittest discover -s tests -p 'test_battery_status.py'
```

The script builds the patched core and `read-packs` in one new
`build/battery-trial.*` directory, without replacing a driver. The optional
local-only packager takes that build's `products/Release/BigSurface.kext`:

```sh
python3 tools/stage_battery_core.py <built-core-path>
```

It requires the reviewed combined baseline, keeps the bundled plug-ins
byte-identical, and signs and checks a separate bundle under
`private/battery-core-events/`. It does not write any EFI or USB volume.
The first build against tag v6.4 lacked three existing power-state exports.
The selected [BigSurface revision](https://github.com/Xiashangning/BigSurface/tree/3e55c388ff91b007f51d4d6085a1b3acbd447e28)
retained every exported symbol from this machine's baseline. This does not
prove binary compatibility or sleep safety.

### Event-aware trial (offline only)

The [hub regression](../tests/battery_hub.cpp) uses the pinned command layout,
real capture and publication code, an artificial clock and a stand-in registry
and transport. The previous version kept a completed sample after a slot-2
information change. Under ASan and UBSan the replacement passed 108 event
interruptions before, during and after reads, 32 incomplete reads and 51
injected failures. It checks late replies, throttling, allocation cleanup,
unrelated events and sleep invalidation. This does not exercise the physical
UART, notification delivery or concurrent kernel scheduling.

Private 24G720 staging verified 465 baseline exports, 437 Apple imports
including six new ones, and 21 imports from the original Lilu, VirtualSMC,
VoodooGPIO and VoodooSerial binaries. Xcode 16's `nm` on the outer collection
reported no symbols. The checker uses `kmutil libraries` on the candidate
instead. Six inherited IOHIDDevice reservations **are not named exports**:
the checker requires the same 328 SurfaceButtonDevice slots as the baseline,
a single reference to each reserved name and the expected methods at
slots 299-304 of the pinned kernel family. This is a static comparison, not
proof of successful runtime linking. All 12 plug-in files matched the
originals after local signing. No boot profile was modified.

On a future independently verified trial, `read-packs --check` only checks
eligibility. To request a single read, run that build's `read-packs --read`
locally as administrator, then `./orchard battery` as the regular user.
The driver, helper and reporter require both opt-in markers. On normal
boot the helper returns 77 before requesting anything. Compare the
two slots with `tools/battery_status.py` under Ubuntu, at comparable charge.
Validate presence with the base attached and absent, then on AC, battery and
after wake. Do not detach the base while the GPU trial is active.
The Apple menu gauge, low-battery sleep and physical charger remain unchanged
until the reference measurements and power transitions agree.
