# Surface Book 2: camera and native Wi-Fi trial

**Do not activate the original devices.cfg Wi-Fi driver. It panicked
during attach.** Keep the independent network adapter connected. Use the
internal boot for the previously tested daily radio or the separate
`video.cfg` profile for dual cameras with the older radio.

## Startup panic

On 2026-12-12, macOS 15.7.7 build 24G720 panicked while starting the
native station controller (UUID `98A29D6C-5DE2-3413-82A5-40EC6997B469`).
The driver frame symbolicated to the superclass start call, before opening
the PCI device or uploading firmware. The exact kernel collection resolved
the subsequent frames to IO80211Controller::start, IONetworkController::start,
ml_thread_policy and a mutex lock. The fault address was 0x648. The camera
and GPU drivers were not in the backtrace.

The direct PCI provider does not supply our Wi-Fi queue. In this case
[Apple's controller code](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkController.cpp#L310-L331)
uses the returned loop's thread for scheduling policy. On this build
IO80211WorkQueue::getThread returns null unconditionally. Sharing a base
class and matching a virtual slot did not imply the same thread semantics.

The [new worker code](../radio/native/NativeWorkers.inc) keeps a dedicated
IOWorkLoop for the network controller, a separate IO80211WorkQueue for
station callbacks, and the existing independent MLAN interrupt loop. It
requires a real networking thread before entering the superclass. The
controller now overrides all four create/get methods. Tests reject aliasing,
unavailable workers and thread loss. The corrected build matched nine class
sizes, 229 local and 1,229 inherited slots and 929 imports. The new check
rejects the archived binary at slot 306. A [later lab boot](#first-lab-boot-2026-12-13)
completed attachment and firmware startup.

The historical UUID is blocked by the operator tool. The new gate and
helper use a separate revision and property. Retire all older helper
binaries too: software safeguards in the repository do not modify the
already loaded driver. Only consider an independent, attended USB test
with a known recovery path, not normal startup. No system security changes.

## Station binding candidate

The binding-7 scan, [binding-8 join](#binding-8-join-trial) and
[binding-9 WPA2](#binding-9-wpa2-trial) trials are restricted to the independently marked
[lab](#combined-lab). The original `station.cfg` uses binding-5 and is
retained for historical comparison. There is no automatic activation
or firmware upload at boot. Binding-5 and all earlier revisions are
blocked by the current operator tools.

The [port binding](../radio/native/NativeBinding.inc) keeps separate
identities for the registered controller and the active Skywalk station.
Apple's [stored controller](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L383-L386)
does not change. As in the [Sequoia reference port](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/AirportItlwmEthernetInterface.cpp#L29-L107),
the runtime provider changes to the retained station only on successful
BSD preparation. Require a live controller, the station's own gated queue
and the exact returned ifnet. Partial failure or detach finalizes only the
same handle; a different interface is left alone. The 24G720 checker
requires local overrides at port slots 208, 308 and 309 and the inherited
controller accessor at 270. This is a compatibility hypothesis, **not**
evidence that macOS successfully registered a Wi-Fi service.

The [lifecycle fixture](../tests/native_binding.cpp) compiles this same
binding code and exercised 53 success, allocation, registration, teardown
and interruption scenarios under ASan/UBSan. Its synthetic objects count
allocations and references. It cannot test actual IOKit ownership or
thread scheduling. Both clean Xcode 16.2 (16C5032a) builds matched all
929 imports, nine sizes, 231 local and 1,227 inherited virtual slots.
Builds from different temporary directories compared byte for byte including
Info.plist. The native build omits absolute STABS paths, not the Mach-O
symbols used by the checker. The normal driver build flags did not change.

Registration alone no longer signals readiness. The station must accept
the availability notification on its own queue and still own the BSD
binding. Detach removes the readiness marker. The observers require
one matching station and port name, a successful readiness property and
no stopped or failed notification state. This does not guarantee a working
Control Center menu, association, Bluetooth power or AWDL.

| Binding-5 pin | Value |
| --- | --- |
| Mach-O UUID | `4837A751-737A-377D-AC5D-90686BF07382` |
| Executable SHA-256 | `eee75a034700d274305eed442e342f37fb80189d51280434f87793dea50d1244` |
| Info.plist SHA-256 | `460d7ca899e3254422852b3ff770bb1457949492a80b66eed9637f0f89d94765` |
| Manual helper SHA-256 | `6fa0fa5ad943e259e4f09309fe51813946f1e745be8c7e21bcc8cec9f84a9fc3` |

### Radio power confirmation

Binding-3 (`8E44602C-C6F6-31AF-88F2-2002BCF086A5`) treated a successful
power SET as confirmation. The pinned [NXP radio ioctl](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L4669-L4705)
can return success from its cache without sending a command. This was
reproduced offline. It is separate from the earlier startup panic.

[RadioPower](../radio/native/NativePower.inc) follows each accepted SET
with a GET using independent request and response storage. A late SET
completion cannot complete the GET. The station marks power unknown until
it receives a successful, correctly sized MLAN ioctl response for the same
request, action, BSS and target. This checks the host response, not the
raw firmware header. One four-second deadline covers both operations,
including consumption of the result. A mismatch, timeout or lost timer
does not publish a powered-on station. A disconnect event is not permission
to power down while the disconnect request is still outstanding.

The [command fixture](../tests/native_power_io.c) replaces transport but
uses the pinned ioctl, command builder and [response handler](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L7578-L7627).
Under ASan/UBSan, four combinations of cached state and requested state
passed and 16 conflicting or invalid replies failed. The patched host
separately rejected 48 malformed GETs and three unsuccessful SETs. These
are software checks, not confirmation of physical RF power or sleep/wake.

### Join lifetime

Binding-2 (`770A797A-50BD-3CF3-9695-878C52CFCCDD`) remains an offline
reference. The [MLAN event](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_join.c#L2170-L2195)
is delivered inside the [response handler](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L2761-L2829),
before [command completion](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L2345-L2367).
Replaying that sequence on the previous host cleared the outstanding bit
too soon. This was a separate offline finding, not the root cause of the
physical attach panic above.

Only the command completion now releases the join request. An early
connection, wrong peer or disconnect cannot release it. No signal query,
published link, replacement join or power change is allowed while it is
outstanding. Cancellation stops queued setup before association, clears
the saved input and leaves in-flight command storage untouched until
completion. A submitted association still drains; a late success is
disconnected without publication. The station must arm a timer before it
submits a disconnect. Retry a busy late disconnect only up to the deadline.

The [host regression](../tests/native_host.cpp) runs 16 early-event
combinations, 16 cancellation points and 14 phase errors on the actual
patched host with simulated firmware. The [station fixture](../tests/native_station.cpp)
checks late completion, a busy disconnect and timer failure. These results
do not verify real association, CoreWLAN, Bluetooth, AWDL or AirDrop.

### Command status correction

Use the [combined lab](#combined-lab) for the next attended Wi-Fi test.
The original `station.cfg` is now an archived binding-5 comparison, not
an alternative for this test. Never use the retired `devices.cfg` radio.

On 24G720, a driver-version request checks the entire 32-bit return of
`isCommandProhibited` before it calls `getDRIVER_VERSION`. The infrastructure
interface forwards the result from controller slot 394. The
[pinned reference header](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/include/Airport/macOS15/IO80211ControllerV2.h#L150)
describes a Boolean. Binding-5's compiled controller only wrote the low
byte, so a permitted command could fail. A matching method name, slot
and argument list do not check an ordinary C++ method's return type.

Binding-6 [corrects the two archived declarations](../trials/native-command-status.patch)
in a fresh build only. The [controller](../radio/native/NativeMembers.inc)
returns a full-width zero while running and ESHUTDOWN when stopping.
The [binary check](../tools/native_layout.py) verifies the pinned getter,
forwarding method, reference status convention, controller slot and
reviewed result instructions on the recorded build. It rejects the
binding-5 binary except in the exact archival readback path. Nothing in
the Apple kernel collection is modified. New and old activation helpers
use distinct request names. No driver is hot-swapped.

| Binding-6 pin | Value |
| --- | --- |
| Mach-O UUID | `9E810F10-D9C7-3BA9-AE54-2D0026A182F2` |
| Executable SHA-256 | `b22cd3328ae2c1007da9a3afa0e2d3b4663a31ea4ce97e4e6128b8cfc82f7855` |
| Info.plist | Unchanged from binding-5 |
| Manual helper SHA-256 | `c08dd2099d41cf463c5e883543b33e6a90cedaefe44533e9531336dc4731e78c` |

Two clean builds matched. The old and new controllers differed in the
return-width check as expected. Host tests and a successful build do
not establish a successful CoreWLAN bind. These notes cover the historical
binding-6 rollout. For current builds follow the [rebuild instructions](#rebuild)
and [combined lab](#combined-lab), not the old update operation.

`prepare` creates a second private tree, leaving the first available as
a rollback copy. `update` is for the original, verified binding-5 lab
only. It replaces a single executable on the Kingston and checks the
entire 385-file profile. It refuses an unknown profile or a changed
mount. A failed validation on the same medium restores the original
when the replacement still matches. Use `check`, not `update`, for
subsequent readback. No change to internal EFI, network service order,
Apple preferences or default boot. The first GRUB menu defaults to
Ubuntu; the five-second OpenCore timer starts after selecting the lab.
A successful readback is not permission for an unattended restart.

On the original Kingston the binding-6 update passed the 1,042-file
recovery check. Independent readback matched all 385 lab files (tree
`aaa62e4b37634177452d994f30b10b2b141044e92e150af27d43036d79a13dfd`).
Only the Marvell executable differed from binding-5. The normal, lab
and station shortcuts and archived station driver were unchanged.
These are on-disk results; the running driver was still binding-5.

Ensure saved work, AC, idle cameras, independent en1 and recovery access.
Start with `python3 tools/trial_devices.py status`. Require
`native-binding-trial`, gate `waiting` and no controller or port.
An operator can then separately authorize the `attach` action and, only
after confirmed attachment and inspection, `start`. Both are hardware
tests that can hang or panic. Never retry ambiguous results. The Orchard
menu skips automatic joins for this build. Check CoreWLAN, association,
traffic and Bluetooth independently; use `./orchard airdrop` for local
prerequisites, not as evidence of a transfer.

The gate sets `matching` before asynchronous registration. That flag alone
does not qualify an attachment. On either supported boot both preflight commands
and the operator check compare the tagged RP01 PCI device, gate, controller
and registered station against a second view of the registry. An incomplete
attachment, changed registry identity, unexpected firmware startup or
stopped port fails the check. No failed request should be repeated.

### Apple scan handoff

On 2026-12-13 (24G720), binding-6 attached on the attended lab boot.
One firmware upload completed: 723,540 bytes, 2,762 blocks, no retries.
Both station and data port resolved to the same en device. The live
interface type was IEEE80211 even though the saved service was Ethernet.
Wi-Fi was off but no longer forced off. After switching it on, CoreWLAN
reported a powered, active service, System Information listed 26 channels
and the Apple Wi-Fi menu opened. No change to service order or en1.
Bluetooth was powered. There was no Marvell AWDL interface.

One explicit CoreWLAN scan saw successive completed MLAN tables with
7, 6 and 0 records in roughly 6.4 seconds. These are **not** 13 unique
networks. The Apple cache stayed empty and no usable network list was
verified in the Apple menu. During testing airportd also reported that it
wasn't monitoring a scan-done event. The observations do not prove a
single cause. No Apple association or traffic claim follows from them.

The [Sequoia reference](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/AirportItlwmV2.cpp#L982-L991)
sets byte 5 bit 6 of the capability array. [Binding-7](../radio/native/NativeScan.hpp)
declares that capability alongside CCMP and WPA2. The existing result
and completion messages are 201 and 237. In addition, each WCL sweep
previously replaced the table used to validate the next join. The
[new host change](../trials/native-scan.patch) uses MLAN's bounded table
only across successful disjoint channel batches for the same SSID and
BSSID filter within 10 seconds of the first request. It never reuses a
directed association lookup. New results are filtered for each request.
The join allowlist expires after 60 seconds on the continuous clock.
The directed rescan still has to find one matching peer and confirm
security. No fallback to open, station role change or synthetic peers.

Two builds matched: SHA-256
`12390ec3f864cc41667637292e99a2d15a45575b584d5e13abe750c335391134`,
UUID `E5F60EDA-7A02-34CA-BD4A-91EC5EB23D85`. Both passed the 929 imports,
class and virtual slot checks. The helper checks the new gate revision
and requests only `AttachStationV7`. It refused a live binding-6 gate.
The [station tests](../tests/native_station.cpp) use the production
state machine and simulated callbacks; this is not hardware validation.

Run `./orchard wifi-scan --cached` to count cached results or
`./orchard wifi-scan` for one [CoreWLAN request](../tools/apple_wifi_scan.m).
`--target` prompts on a terminal for the name of an authorized network,
not its password. A directed scan can disclose the name over the air.
The tools print counts only. The 36-byte little-endian registry snapshot
is version 1 and eight counters: finished, failed, continued, table rows,
parsed, matched, posted results and posted completions. Rows can repeat.
The interval can include system background scans. A post is not proof
that Apple retained a result. Exit 77 means no usable results or missing
prerequisites. Inspect the real menu and separately test a permitted
join and [bound transfer](#verify-station-traffic).

The active check samples Apple's [cached results](https://developer.apple.com/documentation/corewlan/cwinterface/cachedscanresults%28%29?language=objc)
before and after the request. An unavailable cache, an empty cache and
records with no names visible to this client are different outcomes.
On binding-6, a later cache-only check returned **zero records**, not
just zero names. Exit 0 requires at least one named record on 2.4 or
5 GHz, matching the requested name in directed mode. Check the interval
counters in order: firmware table, parser, filter, result posts,
completion posts, then the CoreWLAN result. No increment, counter reset,
impossible delta or a changed station is not evidence of a new scan.

**Apple menu check without a second scan:** run
`./orchard wifi-scan --watch` as the desktop user. When it starts
observing, open the Apple Wi-Fi menu once. For ten seconds, the helper
counts [CoreWLAN cache notifications](https://developer.apple.com/documentation/corewlan/cweventdelegate/scancacheupdatedforwifiinterface%28withname%3A%29)
only for the identified Marvell interface. It does not open the menu,
request a scan, join a network or change Location Services. It unregisters
before checking the final cache. An interrupted observation is inconclusive.
Notifications count updates, **not networks**. The cache may contain earlier
results, and other clients can cause updates. Compare the interval driver
counts, final cache and visible menu separately. A client may lack [access
to SSIDs](https://developer.apple.com/forums/thread/732431); zero visible
names is not necessarily zero records. The exit code describes the final
cache, not the Apple menu. On binding-6 an idle interval without opening
the menu registered successfully and ended with zero events and an empty
cache. This was not a test of the replacement driver.

The [host fixture](../tests/native_host.cpp) now exercises the vendor's
scan decoder and beacon storage through a [C adapter](../tests/native_scan_io.c).
It generates distinct synthetic records with the same 7/6/0 batch counts,
not a recording of nearby devices. Eight sweeps combine legacy and
extended layouts with immediate and deferred table reads. In each sweep
the parser and join-selection checks retain 13 generated candidates
through the empty final batch, then clear them on an overlapping scan.
The normal GET is immediate in the pinned vendor code.

The [station message test](../tests/native_wcl.inc) includes the production
station control flow in the same process as those Marvell callbacks.
It independently lays out the expected 64-byte Sequoia metadata at byte
offsets and appends the original information elements. All 104 generated
results matched, followed by one correctly ordered completion per batch
(32 total, including empty batches). Twenty open and WPA2 simulations
selected an earlier entry after an empty disjoint batch and 20 seconds
of simulated user delay. They required a fresh directed check, matching
association, authorization and a fresh signal before the link events.
These are tests of the driver side of the [Sequoia handoff](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/WCL/WCL.cpp#L290-L345).
The hardware transport and message sink are substitutes, not the Apple
queue or airportd. The clean build kept the binding-7 digest above. A
live menu and connection test is still required.

The same fixture passes eight generated mixed tables through MLAN with
inline or extended signal, immediate or delayed GET and a single channel
or both bands. Of 48 rows, 24 are infrastructure records with a visible
name and interval. The rest contain a suppressed name, are IBSS, or lack
a valid interval. Twenty pass the current channel filter. All twenty
messages, including eight WPA2 records with more than 255 IE bytes, match
the expected payload through the last byte. No over-the-air capture or
Apple cache is involved.

#### Station message checks

The [layout verifier](../tools/native_layout.py) follows the event name
table in the pinned 24G720 kernel collection on disk. It checks eleven
names, including result 201 and completion 237, and the sizes used by
the WCL handlers. The scan request is 5,456 bytes. A result starts with
64 bytes of metadata followed by at most 2,048 bytes of IEs. The end
event carries a four-byte status. The [sender tests](../tests/native_wifi.cpp)
check the corresponding field offsets, flags and message numbers. Other
checked sizes are first beacon 20, association 28, connection 164, signal
336, channel list 3,206 and hardware address 12. Do not substitute the
larger beacon or signal structures from a different OS.

On this installation, WCL sends 988 bytes for command 442. The
[reference decoder](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/WCL/WCL.hpp#L531-L562)
uses a bounded 716-byte prefix: 536 bytes up to the list, then at most
ten 18-byte choices. The count is at 532. The first address is at 540
and its control channel specification at 552. The verifier checks the
command, length and the three routines constructing that input in the
on-disk collection. It never reads a live join request.

The [host test](../tests/native_host.cpp) supplies 988 synthetic bytes,
with nonzero data after the prefix. It covers open, both WPA2-Personal
key tags with and without an RSN override, two scan completion paths and
both event orderings. All 160 invalid inputs were rejected before a
new host request, including an unknown first address with a valid second
choice. This is not permission to choose a different access point.

With `ORCHARD_NATIVE_BINARY` set to the **executable inside the kext**
(keep its matching `Contents/Info.plist`), the
[negative tests](../tests/test_native_layout.py) also change in-memory
readbacks of the table, sizes, beacon consumer, scan and join producers. Each of
the eleven event substitutions and eighteen other mutations was rejected. A clean
native build matched the binding-7 hash above. No system files are
patched. On the reviewed WCL queue path a post copies its payload, but
neither its return value nor these checks imply cache admission. Observe
the scan counters and CoreWLAN independently.

#### Targeted discovery experiment

**Offline, not part of binding-7.** That build filters responses by name
but submits an unnamed user scan, even for an active WCL search for a
specific network. This is distinct from its separate directed check at
association. It does not explain an empty **general** Wi-Fi list.

Set `NATIVE_SOURCE` to the directory printed as `Build directory` by
the [native build](#rebuild), not the kext. Then run:

```sh
python3 tools/check_native_search.py "$NATIVE_SOURCE"
```

The [comparison](../tools/check_native_search.py) patches temporary
copies only. The [candidate](../trials/native-search.patch) supplies an
exact name only when disconnected, with a known country and an explicit
active request whose entire channel list is allowed and active. The
[MLAN builder](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_scan.c#L1850-L1898)
uses a terminated string. An embedded zero must not cause a shorter
name to be sent. Retain the normal result filters and leave these,
passive, fast, background and mixed requests unnamed.

The [in-memory comparison](../tests/native_search.cpp) checked 1,188
generated inputs on each build. All were unnamed on binding-7. On the
candidate, 32 exact names (one through 32 bytes) and 1,156 unnamed
requests reached the [command builder](../tests/native_search_io.c).
It verified the name TLV, band, channel, passive flags and dwell times.
A separate active, passive, then general search reused the same host
without retaining a name in the next command. The host and controller
compiled as unlinked objects. No over-the-air tests. A directed request
can disclose its name and an active request can originate from the OS;
review the actual system request sequence before any deployment.

#### Additional names in a WCL request

**Offline only, separate from both the USB and the directed search
experiment.** On 24G720 the 5,456-byte driver request has a count at
4,888, ten 56-byte slots starting at 4,892 and a short identifier at
5,452. Each name length is four bytes into its slot, followed by up to
32 name bytes. The channel list ends before this block. The pinned
[single-name decoder](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/WCL/WCL.hpp#L444-L474)
does not check this tail. The [layout verifier](../tools/native_layout.py)
checks the local producer, count validation, short identifier, reference
reader and channel configuration against the reviewed OS. Length and
identity checks do not show which requests this Mac actually uses.

```sh
python3 tools/check_native_search.py "$NATIVE_SOURCE" --targets
```

The [candidate](../trials/native-targets.patch) copies only bounded
[binary names](../trials/NativeTargets.hpp) into the scan window.
It compares the list before extending the window, filters posts and
rechecks the selected BSS before association. The original primary name,
BSSID, channel, security and fresh confirmation checks still apply. All
empty entries mean no extra name constraint. Mixed wildcard and named
requests, inconsistent primary names, short identifiers and unsupported
slot fields are refused. This profile does not discover hidden networks
or put the extra names into firmware commands.

In the [host comparison](../tests/native_targets.cpp), binding-7 admitted
all 132 generated selections, 20 outside the specified list. The candidate
passed 112 and stopped those 20 at both result and association boundaries.
All ten positions and both immediate and deferred reads were exercised.
The command builder observed no additional network names. The test
also rejected 5,457 wrong buffer sizes, 528 byte substitutions, 240 invalid
slot fields and eight malformed or unsupported station requests. This
does **not** explain a general scan with zero cached networks. Do not
promote the candidate without checking the actual request shapes.

#### Confirming a selection

**Included in the binding-8 candidate, not in binding-7.** This affects a join *after* choosing a
network, not discovery. Run a separate comparison on a temporary copy:

```sh
python3 tools/check_native_search.py "$NATIVE_SOURCE" --confirm
```

NXP's [FIND_BSS](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_ioctl.c#L5712-L5741)
returns a one-based index into the unfiltered table. [BSS_START](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_ioctl.c#L1044-L1074)
can select by that index. It is not the row number in the Apple menu
or the station's compact list. The original native host checks the
address, name and security on the confirmation scan, then only the
address on the lookup reply. It can retain the first channel even if
the access point changed channels.

The [candidate](../trials/native-confirm.patch) uses the channel of the
selected beacon, even when WCL omits the channel. It requires the same
channel on the directed scan. It records the original row of each parsed
beacon as an integer, never a pointer. Before BSS_START, require the
lookup's row, band, channel, address and exact name to match that selection.
A change requires a fresh selection, not an automatic fallback. Do not
advertise a lookup result as an associated channel.

The [comparison](../tests/native_confirm.cpp) uses the [vendor scan
decoder and lookup](../tests/native_confirm_io.c) with synthetic data.
Station settings are supplied in memory. In particular the
[NXP initialization](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_init.c#L452-L462)
sets WEP disabled explicitly. The test changes the confirmation scan or
the result of the lookup, then intercepts BSS_START. It does not run
the firmware or join any network.

With rows 1, 2 and 200, two bands, open and WPA2, immediate or delayed
GET and an explicit or omitted WCL channel, both versions passed 48
matching selections. Binding-7 submitted 528 of 624 deliberately changed
inputs to the simulated start handler. The candidate submitted none.
The mutations include impossible replies to exercise the checks, not an
estimate of how often a real access point changes or a user sees errors.
Both controller and host also compiled as unlinked x86-64 kernel objects.

The [last check](../trials/native-start.patch) repeats the selection
against the live station table before NXP can close the port or pick
another entry. The [start fixture](../tests/native_start_io.c) retains
NXP's compatibility checks but substitutes the final association call.
All 48 matching selections reached that boundary. It refused 576 stale
rows, invalid counts or changed requests with the port still open.

### Binding-8 join trial

**2026-12-14, 24G720, binding-7 running.** After the unexpected power-off
the lab and separate AC and wired connection were confirmed. One manual
attach and firmware start completed (723,540 bytes in 2,762 blocks, zero
retries). Apple Wi-Fi power was initially off. After enabling it once
and opening the Apple menu, a ten-second observation went from 0 to 21
cached BSS records (12 on 2.4 GHz and 9 on 5 GHz). Five new batches,
21 result posts, five completions, no failures. There were eight enabled
menu rows, not 21 distinct networks. The owner confirmed the list.

Selecting a permitted WPA2-Personal network and submitting credentials
in Apple's own dialog failed before an MLAN connection command. The
system reported `APPLE80211_IOC_ASSOCIATE` (20), `0xe00002c7`
(unsupported). The firmware connection phase stayed zero. There was no
station IP, bound transfer or `awdl0`. The separate route remained
available. **This is not evidence of an incorrect password.** No private
address setting was disabled. A [black panel after display idle](references/DISPLAY-WAKE.md#join-investigation-2026-12-14)
was also reported; it is not proof of a radio fault.

The [pinned call path](../tools/native_layout.py) shows why scanning is
insufficient. On this build JoinManager requires four bytes from GET
427 *before* selecting a candidate, applying an address (368) and
submitting the selection (442). Binding-7 returned unsupported for 427
and for an address change. The OS had selected a different locally
administered address. This does not show that the old join reached 368.

The [trial patch](../trials/native-join.patch) addresses both stages:

* [Preflight](../radio/join/StationApple.inc) returns no active
  low-latency session, consistent with the [Sequoia reference](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/AirportItlwm/WCL/WCL.cpp#L913-L920).
  Permanent and active addresses remain distinct. Only the factory
  address or a valid local unicast address can be requested.
* The [station command](../radio/join/StationAddress.inc) sends a real
  [MLAN SET](../trials/station-mac.patch), verifies the response, then
  issues an independent GET. The [reply check](../radio/peer/PeerAddress.h)
  compares the command envelope, station, sequence, action and address.
  The serialized call waits at most 400 ms across both commands without
  sleeping under a firmware lock. Timeout or a bad readback blocks
  further requests; ownership does not revert on a timeout. Firmware,
  the macOS address agent and the BSD interface must agree before
  submission and again before publishing. No fallback to a permanent
  address on a failed private address request.
* After authorization, [network details](../radio/join/StationBss.inc)
  for GET 460 come from the selected BSS, not a fabricated data rate.
  SET 454 checks the AP before updating link state. SET 502 records the
  AP advertisement, not packet prioritization. No new authentication
  schemes or hidden-network probes are enabled.
* `./orchard wifi` reads versioned station counters and a bounded step
  name. They contain no credentials, AP identities or station addresses.
  They are diagnostic observations, not evidence of working traffic.

The [station tests](../tests/native_station.cpp) cover the four-byte
latency output, changed and unchanged addresses, busy, late and failed
requests, a stale BSD port and 480-byte extended BSS output. The
[address fixture](../tests/native_address_io.c) links the patched vendor
IOCTL, encoder and decoder against a simulated PCIe reply. Matching SET
and GET passed, and all 42 malformed command or completion cases failed.
No hardware operation is part of the build.

For this original private checkout only, after the [pinned dependencies](#rebuild)
are available:

```sh
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
bash scripts/build_marvell.sh native-join
# WIFI is the full path to MarvellW8897Kext.kext from the build report.
./orchard verify-station --join "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation -DORCHARD_JOIN radio/attach-native.c -o build/attach-station-v8
python3 tools/stage_lab.py prepare-join "$WIFI"  # private copy only
ORCHARD_REHEARSE_JOIN=1 ORCHARD_NATIVE_BINARY="$WIFI/Contents/MacOS/MarvellW8897Kext" python3 -m unittest discover -s tests
```

Binding-8 UUID `605D4A0F-7CA4-3647-8EAC-F6E7B8B13CB9`, executable SHA-256
`3c767e8a57ede115b98f42b1b12d5eff718b0ddd4f50b3012631ef28d81459c2`.
The manual helper accepts only the same gate, never an earlier one.
Both versions use the same camera guard and 24G720-only configuration.
The import check requires 930 symbols on binding-8, 929 on binding-7.

Starting with the exact binding-7 Kingston and original rollback tree,
`python3 tools/stage_lab.py update-join` updates only the optional
`lab.cfg` profile's radio executable. Do not disconnect or boot during
replacement. `check-join` is read-only; `rollback-join` restores the
previous binding-7 radio on the same medium. Neither changes the running
kernel, startup disk, camera, firmware image or normal profile. Confirm a
visible panel and saved work before any reboot or hardware test.

On 2026-12-14 two clean builds were byte-identical and all 248 tests
passed with the layout and private rollback fixtures enabled. The scratch
test also restored the original radio after a simulated interruption.
The optional Kingston profile was then updated and read back: 385 files,
tree `e4dd43197ea54b851b944434aacd1b2accbd0da0b7bf2793eba4911bbb100160`.
Only the Marvell executable differed from binding-7. The 1,042 recovery
files and helpers passed verification before and after. The loaded driver
was still binding-7. This is staging evidence, not a hardware result.

### Binding-9 WPA2 trial

**Hardware observation, 2026-12-14, binding-8 running on 24G720.**
After the owner rebooted, the gate was waiting and the controller absent.
One attended attachment and firmware start completed (723,540 bytes,
2,762 blocks, zero retries). The Apple radio was initially off. After
power-on, CoreWLAN cached 21 BSS records: 11 on 2.4 GHz, 10 on 5 GHz,
six supporting WPA2-Personal. Apple's menu exposed seven enabled rows.
The command-line client could not read names. Do not weaken privacy
settings to turn these counts into a list.

All three requested station address updates were written and verified.
The earlier preflight failure was gone. Six candidate calls reached
the `policy` check; none reached MLAN. No usable link or IP transfer.
An aggregate check of the selected AP's advertised suites showed
RSN-AES-PSK and a second WPA-CCMP-PSK advertisement. Binding-8 rejects
every beacon containing the latter, even with valid RSN. Its single
error code cannot exclude additional mismatches. These are **not six
failed password attempts**. No credential, AP identifier, private
address or raw system log is needed in the repository.

The separate `native-personal` build retains the original beacon for
Apple. [Selection](../radio/personal/StationPolicy.inc) requires exactly
one supported RSN element on a protected BSS. It tolerates one companion
WPA v1 CCMP/PSK advertisement, not WPA alone, TKIP, a legacy override,
mandatory protected management frames or ambiguous duplicates. The
Apple mask must allow WPA2-PSK and at most also WPA-PSK. The selected
protocol is **always WPA2** in this case. No fallback to an open join.

The [NXP command builder](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_join.c#L1323-L1425)
can copy both advertised elements when only EWPA is enabled. The new
[guard](../radio/personal/StationSecurity.h) requires the exact phase-7
RSN override and CCMP state before closing the port and again at command
construction. Version 2 of the join counters distinguishes identity,
channel specification, advertisement, authentication, key format and
override failures without exporting any of their contents.

**Offline tests:** the [selector](../tests/native_personal.inc) checked
every 16-bit mask across four arrangements plus malformed records
(eight allowed, 262,516 refused). The [association fixture](../tests/native_association.inc)
uses the actual vendor IE setters, BSS lookup, start and command builder.
All 24 mixed cases emitted exactly one RSN TLV and no WPA TLV. All
24 changed security confirmations were refused. The fixture aborts on
unexpected command submission. These are not over-the-air results.

The [response and data fixture](../tests/native_release_io.c) supplies
successful association replies to MLAN. It runs the actual vendor event
handler with a simulated port release before or after the host's request
completion. The station may publish only after authorization and a
fresh signal sample. In 24 open and 48 WPA2 cases, the host sent 216
synthetic frames through the ARP bypass and normal WMM queues to a mock
PCIe boundary. Ethernet II and LLC/SNAP reception delivered 432 exact
frames to the receive callback and rejected 432 truncated records.
The tests check one buffer return each. They do **not** run the WPA
handshake, exercise PCIe, feed a live macOS interface or prove DHCP.

**Firmware key handoff (synthetic only).** The [key fixture](../tests/native_key.inc)
drives the NXP passphrase ioctl, command builder and reply handler
instead of assuming that the host's phase-5 request installed a key.
Without the embedded supplicant capability, this vendor revision reports
immediate success without preparing a command. With the bit set, each of
48 protected binding-9 cases and 80 protected binding-10 cases prepared
one SET with the synthetic 32-byte PMK and SSID. The SET reply enables
an additional name-only GET inside the actual BSS lookup. The fixture
first checks an empty GET reply on a separate request: in all cases,
no association command was allowed. A simulated populated reply then
allowed the normal lookup. Fresh open-network cases skipped both key
commands; this does not describe a reused station after a secure join.
The test does not inspect a real firmware cache, network name or key.
It does not establish which capabilities the running firmware reports.

**Reusing the station (offline).** [32 warm joins](../tests/native_confirm.cpp)
keep the vendor station, host and Apple protocol object after a simulated
disconnect. The fixture covers both bands, both completion orders,
both protected advertisement styles, and all four open/WPA2 transitions.
The vendor disconnect clears EWPA enable but retains the key-query flag.
An explicitly selected open network after WPA2 issued a name-only query
and no SET. An empty reply let the open case proceed, but could not
authorize a protected selection. The second connection also required
new authorization, signal and traffic checks. This is not an AP, PCIe
or Wi-Fi firmware test.

The pinned Apple linker could move the sanitizer type prefix from the
function it describes (observed at the 11h disconnect callback). Verify
the eight bytes preceding the symbol in both object and executable when
diagnosing such a discrepancy. The full host fixture links C++ with LTO
and the classic linker without dead stripping. ASan and UBSan remain on.
Do not use these host-test flags for the kext.

Two independent builds matched byte for byte, including the plist.
UUID `094BE1F2-FDD4-37B7-815A-F7DFF02BF9C3`, executable SHA-256
`dd9b27365fd6f4b7dbe78802db8a6dfe1ba9efd5c650c5056dea86358dedb305`.
All 930 imports and the pinned layout were checked.

On the original private checkout only, with the prior verified copies:

```sh
bash scripts/build_marvell.sh native-personal
# WIFI is the absolute path to the new kext from the build report.
./orchard verify-station --personal "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation -DORCHARD_PERSONAL radio/attach-native.c -o build/attach-station-v9
python3 tools/stage_lab.py prepare-personal "$WIFI"
ORCHARD_REHEARSE_PERSONAL=1 ORCHARD_REHEARSE_JOIN=1 ORCHARD_NATIVE_BINARY="$WIFI/Contents/MacOS/MarvellW8897Kext" python3 -m unittest discover -s tests
```

Only `update-personal` changes the optional binding-8 lab to binding-9.
`check-personal` verifies that medium; `rollback-personal` restores the
previous radio. These are explicit `python3 tools/stage_lab.py` actions.
Do not point them at a guessed mount path. Verify a different device
number for the Kingston and the internal Linux volume first. On this
boot the two case-colliding paths initially resolved to the internal disk.
After a normal unmount and distinct remount the volume identities matched.
Neither a forced unmount nor a change of boot order was necessary.

**Media readback, 2026-12-14:** all 251 tests passed with both private
rollback exercises and the local ABI check enabled. The Kingston lab
matched all 385 private files, tree
`dbb26b7990d3fdb596fde1ab5f9b0c2f205102d2c5507bb4061e88b2b30d9d07`.
Only the Marvell executable changed. The recovery check covered 1,042
files and the USB rollback helpers before and after the write. The new
Orchard menu recognizes both 8 and 9 and leaves native joins to macOS.
The loaded driver remained binding-8. Replacing a USB file never changes
the running radio or verifies a connection.

**Before restarting:** `./orchard wifi` translates the most recent station
decision on a matching build. With six selections and zero submissions
it reported a local refusal. A later selection can fail locally even if
an earlier one was submitted; the counters cover the whole station
lifetime. A pending request is not a link. A rejected completion alone
cannot distinguish a password failure from other causes.

On the same binding-8 boot the active service had DHCP and automatic
IPv6 configured, but no Marvell IPv4 address. The independent adapter
passed a socket-bound HTTPS control request with the default interface
unchanged. That is **not** a Marvell result. CoreWLAN returned 20 cached
records but no information-element data to a separate read-only client.
The new policy tests therefore use representative inputs, not recovered
beacons. No stored service was deleted or renamed.

### Binding-9 live traffic

**2026-12-14, 24G720, attended Kingston lab.** The running revision
matched `--require-personal`. A single manual attach and start sent
723,540 bytes in 2,762 blocks without retries. Apple's Wi-Fi was on and
seven network rows were enabled. Selecting the owner's saved 5 GHz
network once produced one selection, one submission and one completed
join. Both requested address changes passed firmware readback. The live
interface was IEEE80211 even though the stored service retained its
earlier Ethernet description. No service was renamed.

1. DHCP assigned a separate IPv4 lease. `./orchard wifi-link --https`
   returned HTTP 200 with the Marvell interface pinned on the socket
   and its local address verified. This is a real transfer, not proof
   of sustained connectivity or DNS on that port.
2. The following check failed within about a minute. The station
   remained associated and the lease was present. The Wi-Fi gateway
   neighbor was incomplete. Three outbound ARP requests used the
   current private address; no reply to that address was observed at
   the host. This does not establish whether they reached the radio,
   the access point or the router. No packet recording was retained.
3. The trial had become the default route. After the failed test the
   independent adapter was moved back ahead of the Marvell service
   using macOS network service order. This is persistent. Only those
   two positions were exchanged. The independent adapter passed its
   own gateway, resolver and interface-bound HTTPS checks.
4. One explicit leave and rejoin through Apple's menu led to automatic
   retries. The first rejoin decision was `missing`: the selected BSSID
   was not in the current table. Further attempts included `stale`.
   Totals reached 13 candidates, four submissions and only the one
   original completed join. No second link or lease during the
   observation. These are not 13 password attempts.

Do not enable this build at normal startup. Retain the independent
adapter and require repeated bound transfers **after** scans, idle and
rejoin before considering promotion. Do not infer a bad password, a
channel error, or a radio hang just from the latest decision. Bluetooth
was powered; there was no `awdl0`. No AirDrop transfer was demonstrated.

### Binding-10 channel trial

**Reproduced offline, not diagnosed on the owner's access point.** On
binding-9, removing the DS parameter IE from a simulated 5 GHz beacon
still let the vendor lookup select channel 36. The firmware scan record
carried the channel, but the PHY command field and post-association
channel came from a separate, empty DS field. A test that checked only
the Apple station record missed this. This cannot explain the earlier
binding-8 refusal, which occurred before command construction.

[Channel handling](../radio/personal/StationChannel.h) now covers both
ordinary and extended scan records. It uses the band-checked firmware
channel when DS is absent, without adding an IE to the raw beacon. It
rejects contradictions and checks the derived field at BSS start and
command construction. The [native parser](../trials/native-channel.patch)
checks DS and HT operation for duplicate, malformed or conflicting
primary channels. The firmware channel plan, directed confirmation,
RSN-only selection on mixed networks and manual attach gate still apply.

The [sanitizer fixture](../tests/native_channel.inc) compared all 512
band/channel combinations to the host plan (39 supported, 473 rejected).
In addition to the 72 original handoffs, 48 metadata-only cases passed
through BSS start, the PHY TLV, the vendor association reply, the host
link event and the data queues. No firmware, wireless handshake or
live IP traffic was involved. Two clean builds matched byte for byte.
All 27 MLAN objects, 930 imports and the pinned layout were checked.
UUID `68FD9E77-3DFD-39E3-BE4B-A4AEB8245DD6`, executable SHA-256
`2ffc313c0c26c0a7c11b5cf0ffae9d9ab3a0be35b39ee8668cea81e8553e6410`.

Build and verify without loading the driver:

```sh
bash scripts/build_marvell.sh native-channel
# WIFI is the absolute path to the kext printed by the build.
./orchard verify-station --channel "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation -DORCHARD_CHANNEL radio/attach-native.c -o build/attach-station-v10
```

On the original checkout only, with both recovery volumes verified
and the complete private binding-9 history, `python3 tools/stage_lab.py
prepare-channel "$WIFI"` prepares a **private** copy. Run
`ORCHARD_REHEARSE_CHANNEL=1 python3 -m unittest discover -s tests`
to rehearse interruption and rollback on scratch. Only the explicit
`update-channel` operation switches a verified binding-9 lab to 10.
`check-channel` checks the medium and `rollback-channel` restores 9.
No command changes the profile name or normal boot. Verify the **running**
build separately with `./orchard check-lab-boot --require-channel`.
Do not attempt a second attachment on a running radio.

**Private rehearsal, 2026-12-14:** the new 385-file tree differed from
the binding-9 copy only at the radio executable. All 255 repository
tests passed with the three scratch rollback exercises and native binary
check enabled. The menu passed all six checks and was staged for next
login. The running binding-8 driver was correctly refused by the
binding-10 helper in read-only mode. The new channel profile was **not**
written by this rehearsal. It left the USB, normal boot and firmware alone.

### Binding-11 session trial

**Built and tested offline on 24G720.** This combines the binding-10 channel
fix with two changes prompted by the [short-lived link](#binding-9-live-traffic).
Neither explains the loss of traffic on real hardware until retested.

* A later, partial scan can displace a row that is still visible in Apple's
  menu. Keep up to 48 [hints](../radio/personal/StationHistory.hpp) from
  rows actually posted, for less than a minute. No keys or raw beacon
  bodies. Forget a channel when swept, and reject overflow, ambiguity,
  conflicting security, power transitions and failed scans. A hint only
  permits a new directed lookup. Require the fresh matching beacon before
  joining and [recheck it](../radio/personal/StationRefresh.inc) before
  publishing the link. No fallback to WPA1 or an unencrypted network.
* In the [MLAN RX worker](../trials/native-session.patch), a reorder timer
  can request a flush when the PCIe ring has no new data. The older path
  skipped `mlan_rx_process` if the packet queue was empty. A held packet
  then stayed behind a sequence gap. The new path also services a pending
  flush. The [queue test](../tests/native_release_io.c) reproduces the
  original hold and checks one delivery despite repeated wakeups.

The [host fixture](../tests/native_confirm.cpp) exercises 32 second joins
after real MLAN state teardown, 16 partial-sweep selections and 32 changed
peer refusals. These are synthetic frames and replies. The full sanitized
host link uses the classic linker in the pinned toolchain to keep the
indirect-call type prefixes intact. The kernel build does not use that
linker change. Binding-9 still rebuilds to its original hash.

Two fresh binding-11 builds matched: 27 MLAN units, 930 imports, UUID
`F916B2E0-7DDA-3178-AF2B-E7209C9626AD`, SHA-256
`c6b4145b2d5fe7069c6e4b9df8414dc262f8a692a309f8e61cd6a25ef2b2b5f1`.

```sh
bash scripts/build_marvell.sh native-session
# WIFI is the absolute kext path from this build.
./orchard verify-station --session "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation -DORCHARD_SESSION radio/attach-native.c -o build/attach-station-v11
```

On the original private checkout, first build the [guarded IR test](CAMERA.md#ir-vertical-pattern).
The existing binding-9 lab and recovery volumes must both pass their checks.
There is **no intermediate boot** into the channel-only profile.

```sh
python3 tools/stage_lab.py check-personal
python3 tools/stage_lab.py prepare-session "$WIFI"
ORCHARD_REHEARSE_SESSION=1 python3 -m unittest discover -s tests -p test_lab_profile.py
```

Only `python3 tools/stage_lab.py update-session` switches the optional
Kingston lab from 9 to 11. It changes two executable files, not the picker,
GRUB shortcut, normal boot or any other profile. FAT does not provide an
atomic two-file swap. Use `check-session` for media readback and
`rollback-session` to restore 9, including either interrupted mixed pair.
Do not boot after an incomplete write. No mixed combination is authorized by
the device helpers. After an attended boot check `./orchard check-lab-boot
--require-session` **before** any hardware requests.

**USB readback, 2026-12-14:** the scratch rehearsal verified both
interrupted pairs, both single-file interruption points, the complete
switch and rollback. All 260 tests passed. The Kingston then changed from
binding-9 directly to 11. The 385-file lab fingerprint is
`575c03a9759da072a041f3abe6d3342292d302b47e124d41990b7e09905b65f6`.
Only the camera and station executables differ from the previous copy.
The same shortcut, five-second picker and 1,042 recovery files passed
readback. The new menu passed its six checks and was staged for the next
login. These are media and software checks, **not** a binding-11 boot.

After a successful Apple-menu join with the independent en1 default, run
`./orchard wifi-link --https --sustain`. Six new TLS transfers are bound
to Marvell at 0, 10, 30, 60, 90 and 120 seconds. Require a stable set of
registry objects, join and address-write counters, IPv4 address and
default interface around each transfer. This samples traffic, not DNS,
continuous availability, or AirDrop. Retest after a separate rejoin.
The optional `OrchardSessionTotals` property is a **snapshot** refreshed
by an explicit firmware status request. Version 1 reports cumulative TX,
RX, worker, connection and failure totals. The counters advance
independently; the last failure is historical, not a password diagnosis.

### Binding-11 hardware result

**2026-12-14, 24G720, attended lab.** The independent en1 default
passed bound HTTPS first. The [guarded IR pattern](CAMERA.md#ir-vertical-pattern)
passed before attaching Wi-Fi. The gate started in `waiting`, with no
controller. The installed normal startup service correctly ignored this
different driver. One attach and one firmware start transferred 723,540
bytes in 2,762 blocks without retries. The Apple power switch was
initially **off**, independently of the firmware registration.

With the switch on, the live interface was IEEE80211 and the saved
service type was Ethernet. Bluetooth powered up. CoreWLAN cached 18 BSS
records, and a single scan returned four per band. This command-line
client received no names. The owner network was selectable in Apple's
menu. A single selection led to automatic retries: a snapshot showed
28 selection callbacks, 14 submissions, 14 successful directed
confirmations, 14 failures at BSS start, **zero** association or port
release events, and no IPv4 lease. All three address writes passed
readback. No Marvell traffic test was possible.

The association failure logger event was observed but this build does
not retain its status. A later `stale` selection code does not explain
the earlier firmware failure. Neither is proof of an incorrect
password. Do not loop joins, restart firmware or promote this revision
to normal boot. en1 remained first. There was no AWDL interface.

An off request during a busy period left the switch reporting on, but
the next scan produced no new batch. Once idle, one confirmed off/on
cycle restored discovery (19 records across five batches). A separate
selection after that cycle again failed at BSS start. Stopping automatic
retries left 18 confirmed selections, no association and no port release.

### Binding-12 recovery trial

This is a radio-only change from 11. Keep the same guarded IR camera,
passive GTX visibility, five-second picker, independent network and
manual firmware gate. No native station build qualifies for automatic
firmware at normal startup. The [login preference](DISTRIBUTION.md#orchard-menu)
can request Apple power **after** an attended start.

* Replace the second, all-band scan with a fresh 230 ms passive scan
  on the selected primary channel, filtered by the selected BSSID.
  No SSID in this scan. Reject stale data and changed peers, channel
  or security; never reuse a confirmation table for discovery.
* [Back off](../radio/personal/StationRetry.hpp) the same failed AP
  for 5, 30, 120, then 300 seconds. No retry is scheduled. Successful
  association, a confirmed power-off or ten minutes of inactivity clear
  the relevant history. No password or AP identifier in the counters.
* If power-off arrives during a scan, wait for MLAN to finish, including
  after Apple aborts. A reversal before dispatch cancels the request.
  Expiration does not imply the radio is off. Require readback.
* [Classify](../radio/personal/StationAssociation.inc) an association
  failure only after the request returns, using the firmware status and
  matching logger event. See the [Marvell response layout](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/join.c#L556-L612).
  Incomplete or inconsistent responses remain unclassified. The status
  snapshot is historical and cannot diagnose a wrong password.

The offline tests exercise the actual MLAN scan command builder,
20 simulated failed association replies, a per-peer cooldown, power
reversal and late completion. UBSan caught a signed shift when packing
negative firmware results. Widening the high word to unsigned before
the shift fixed the reproducer. These are not live association results.
27 MLAN objects and 930 kernel imports checked. Driver UUID
`7FEA1299-5FCF-3D86-8D5E-4526459C9CB3`, executable SHA-256
`a7917c5014c0e8826e6fdea98d77ba70a67031878302c53a1aea8d913cf05bee`.

On the original checkout with the known archives and both distinct
recovery mounts:

```sh
bash scripts/build_marvell.sh native-recovery
# WIFI is the absolute MarvellW8897Kext.kext path from this build.
./orchard verify-station --recovery "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation -DORCHARD_RECOVERY radio/attach-native.c -o build/attach-station-v12
python3 tools/stage_lab.py prepare-recovery "$WIFI"
ORCHARD_REHEARSE_RECOVERY=1 ORCHARD_NATIVE_BINARY="$WIFI/Contents/MacOS/MarvellW8897Kext" python3 -m unittest discover -s tests
```

Only `python3 tools/stage_lab.py update-recovery` replaces the known
binding-11 executable in the optional lab. Use `check-recovery` for
readback and `rollback-recovery` to restore 11. Do not boot a partial
write. The private rehearsal checked the 385-file tree and rollback
after an interrupted replacement. After an attended `configfile /lab.cfg`
boot check `./orchard check-lab-boot --require-recovery` before a
[manual startup](#combined-lab). For Wi-Fi only, skip IR. Check the
Apple power state, network list and one saved selection. On success
require [interface-bound traffic](#verify-station-traffic) over time
and after a separate rejoin. Do not repeatedly start the firmware.

2026-12-14 staging record: 263 tests passed with the recovery rehearsal
enabled. The USB update verified 1,042 recovery files. Independent
readback matched the 385-file lab tree (inventory SHA-256
`755e30e32d7fd928db68242ce66ae65614fc4b4a60f06f6d24ad6c6b7548964d`),
the unchanged shortcut and five-second picker. The running driver was
still binding-11. This verifies the medium, not a binding-12 connection.
Internal EFI was not changed.

**Interrupted startup, 2026-12-14 to 2026-12-15:** The login record
and attended check confirmed binding-12 with the passive GTX at the
expected address. The one attachment completed. The session stopped
before starting firmware. Later on the **same boot**, RP05 and its
bridge were present but no NVIDIA PCI endpoint was enumerated. The
separate Marvell PCI function and matching controller remained present.
All six core status fields were zero. The registered port, network
list and association were therefore untested, not failed joins. The
independent USB adapter passed bound HTTPS. System sleep count was
zero; neither the time nor the cause of the endpoint loss is known.
Do not force a second attach, reset the GPU or treat the cached link
status as a live PCI device. The combined lab prerequisite check stopped.

### Binding-12 live traffic

**2026-12-15, same USB lab boot, 24G720.** With the owner present, the
[interrupted station check](../tools/resume_station.py) matched the
private login record and two registry snapshots. The only allowed change
on the passive GPU branch was an empty bridge. No sleep, mapper, camera
client, Bluetooth device or published station was present. The separate
RP01 function, gate and controller were idle. The normal lab check was
not relaxed. After media verification and a pristine status read, a
single firmware request transferred 723,540 bytes in 2,762 blocks with
no retries. The per-boot attempt file is consumed **before** the request.
Never delete it to retry. This is not a general boot or restart command.

Apple power came on without a manual toggle after port publication.
SystemConfiguration reported IEEE80211, CoreWLAN saw an active station
and the Apple menu listed the saved network. The existing saved service
still said Ethernet. No service was renamed, removed or reordered.
One fresh scan returned 12 BSS records across both bands. Test data:

| Action | Observed result |
| --- | --- |
| Select the owner's WPA2 network in Apple's menu | 5 GHz link, IPv4, six of six Apple HTTP 200 responses over TLS in two minutes |
| Disconnect in that menu, verify no lease, select again | Link and IPv4 returned. At least five successful HTTPS samples observed. |
| Request power Off, then On through macOS | Off dropped link and IPv4 but power still read On. After On the saved network rejoined without a click. Six of six HTTPS samples passed over two minutes. |

Three complete `./orchard wifi-link --https --sustain` runs sampled at
0, 10, 30, 60, 90 and 120 seconds. Each checked the local IPv4 address
and interface binding; the separate USB default stayed first. The last
status read before the third run reported three submissions, associations,
port releases and confirmations, two intentional disconnects, zero join
failures and zero failed TX completions (827 of 827 complete). The
automatic rejoin was still active for six more successful samples about
28 minutes later, without another association or a new password.
A further Marvell-bound HTTPS check about an hour after rejoining
returned HTTP 200. A fresh firmware status sample then showed all
1,819 submissions completed, zero failed transmissions and the same
three associations. A further six of six passed 111 to 113 minutes
after automatic rejoin. A fresh status check showed 2,967 of 2,967 TX
completions, none failed, still three associations and two intentional
disconnects. A separate HTTPS control on the USB adapter passed too.
The independent adapter remained first.
This does **not** prove a hardware power cycle, boot-time attachment,
default-route or DNS behavior, roaming, sleep recovery, or continuous
throughput. No AWDL interface appeared. Keep the independent adapter.

### Binding-13 power candidate

**2026-12-15: offline only.** An attended Off request on binding-12
produced link-down before a busy response from the Wi-Fi power control.
Disassociation completed later. A separate Marvell-bound TLS request
about 82 minutes after turning On returned HTTP 200. This is a sample,
not uninterrupted traffic. The log alone doesn't identify the branch.
The [station fixture](../tests/native_station.cpp) reproduces a specific
failure with the unmodified binding-12 sources: Leave followed by Off
returns busy, completes Leave and never submits the radio request.

[Binding-13](../trials/native-toggle.patch) gives this ordering the same
bounded [Off intent](../radio/personal/StationToggle.inc) as Off followed
by Leave. A scan keeps its own deadline. Other drains get at most six
seconds. Another Off cannot extend the original window; On can withdraw
the intent before SET. A disconnect event is not a release of the command
buffer. Check the deadline under the firmware lock, submit SET once,
then require independent matching GET within the same four-second
transaction. Rejected, reversed, expired and confirmed operations have
separate aggregate counters, no network identifiers.

```sh
bash scripts/build_marvell.sh native-toggle
./orchard verify-station --toggle "$BUILD/build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
```

Set `BUILD` to the directory printed by the build. Two fresh builds
matched byte for byte, SHA-256
`2a712312c9d7836220624977f3fc1d8c6195a26df976ce0bbaee15b7684c5dfe`.
The 24G720 object passed 930 imports and the ABI checks. Under ASan and
UBSan the corrected station submitted in 30 of 280 timing permutations,
exactly the eligible cases. Also tested a synchronous link-down callback,
lock delays, busy host after link loss, late and canceled joins, reversal
and shutdown. The firmware path rejected 48 bad GETs and three failed
SETs. No new driver was loaded, no power cycle was repeated on hardware,
and neither the USB startup helper nor the internal default accepts this
candidate.

### Compact station candidate

**Binding 14, offline only.** The normal boot and the automatic USB
station still use binding 12. This build includes the binding-13 power
transition change, but not the experimental peer controller. It has a
distinct manual attach selector (`AttachStationV14`); neither startup
path accepts it.

```sh
bash scripts/build_marvell.sh native-compact
./orchard verify-station --compact "$BUILD/build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
```

Set `BUILD` to the directory printed by the first command. Two clean
24G720 builds matched byte for byte, with the same 930 imports and
SHA-256 `576b681fe863d19945ec84df4a6ad5dc9fbdcec6dd241d4c0fb96281b34bf3b5`.

The [patch](../trials/native-stack.patch) removes two large temporaries
from kernel stacks. The [upload block](../radio/personal/StationScratch.hpp)
is a single 2,560-byte CPU allocation, separate from device DMA. Allocate
it before the first register write, keep it for all CRC retries, and
clear and free it on exit. A failed allocation produced no register
writes in the [fixture](../tests/firmware_fault_test.cpp). All 1,156 even
helper lengths passed two retries, padded tail and completion checks.
The connection worker preserves the selected BSS in place under its
existing lock for phase 9 only. The [comparison](../tests/peer_scratch.cpp)
matched every byte of the old copy/clear/restore behavior in 512 cases.

The [build check](../tools/verify_marvell_build.py) requires a static
report from each translation unit, no individual frame above 2,048 bytes
and neither changed function above 512 bytes. On this compiler 528 C++
frames peaked at 1,800 bytes and 859 MLAN C frames at 904 bytes. This
does not bound a nested call chain or demonstrate a fix for stalls.
Association and power transitions still need an attended trial.

### Packet memory candidate

**Binding 15, offline only.** Build with `bash scripts/build_marvell.sh native-buffer`.
This extends binding 14 with checked firmware and packet memory spans.
It does not replace binding 12, register a peer interface or enable AirDrop.
The new manual selector is `AttachStationV15`; no startup task invokes it.
Verify the printed build directory without loading the driver:

```sh
./orchard verify-station --buffer "$BUILD/build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
```

The [lifetime patch](../trials/station-lifetime.patch) keeps unprepared
receive and event buffers off the ring, releases pending sends at their
mapped lengths, and leaves a failed refill empty. A refused TX register
write rolls back the combined pointer and descriptor under the PCI lock.
This relies on the Orchard transport returning false only **before**
MMIO. Do not apply this rollback to an uncertain or timed-out device
write. The receive path discards lengths no larger than the PCI header.

The [host test](../tests/station_pcie.c) runs NXP ring allocation, send,
refill and teardown against the staged station callbacks with simulated
addresses. It checks 44 simultaneous mappings before TX, all 85 startup
failure points, both refill failures per slot, notification refusal at
32 queue depths, and repeated teardown. Pre-fix runs failed on an unowned
release, mismatched send length and a stuck producer. This verifies
software ownership, not device quiescence or physical radio behavior.

### Native startup trial

**2026-12-15: automatic power and first join confirmed on native.cfg.**
The owner reported no click or network selection at login. The first
join passed all six Marvell-bound HTTPS samples (HTTP 200) over two
minutes with the same IPv4 address, counters and independent en1 default.
The owner separately confirmed the front and rear previews, Bluetooth
audio and touchscreen input. Later bound requests also succeeded.
This does not establish AirDrop, sleep recovery or internal boot.

This applies only to the original 24G720 installation and its private
checkout. No EFI image, firmware, network name or password is included.
Keep the base, charger, independent USB adapter and Kingston connected.
Be at the Surface with work saved and the camera apps closed. Earlier
experiments have frozen the computer. This is not a remote restart path.

1. Verify the entry with `python3 tools/stage_native.py check` and
   `python3 tools/native_startup.py check`. Do not proceed on failure.
2. At Kingston GRUB press `c`, enter `configfile /native.cfg` and select
   macOS in the five-second OpenCore picker. The USB default is unchanged.
3. Sign in. Leave the camera closed. The existing system job waits up to
   three minutes for a desktop, AC and an active independent en1 primary
   route. Allow another minute after login for startup and the first
   Orchard refresh. **Do not run a manual attachment or firmware command.**
4. Check the physical display, then run `./orchard check-native-boot`
   for a local inspection. To include traffic, run
   `./orchard check-native-boot --sustain` **before** selecting a network
   or opening a camera. This also performs the local checks. Verify
   Bluetooth audio, touch and each color preview separately afterwards.
5. On a failure, keep the backup adapter connected. Do not restart the
   service. The existing `video.cfg` and `normal.cfg` USB entries have
   no automatic station marker. See [normal recovery](#normal-station-recovery)
   for the internal configuration; the original USB-only dispatcher
   rollback must not be used on the extended dispatch.

The optional traffic check requires a same-boot menu power observation,
the startup attempt token, a successful radio job, matching services,
AC, idle cameras, active en1 backup, usable IPv4 and exactly one submitted
and completed join. It sends six HTTPS requests to Apple over two minutes,
bound to the Marvell port. The controller, station, interface, join counters,
address and default route must agree at sample boundaries. It checks the
startup state again at the end. A failure does not imply a bad password.
If macOS already retried or you selected a network manually, use
`./orchard wifi-link --https --sustain` to test the current link instead.
Neither command proves who selected the network, changes network settings
or authorizes a normal-boot installation.

The [stager](../tools/stage_native.py) starts from the unmodified dual
profile. Only the radio binary, its Info.plist and config change. Intel
display policy, the camera executable and both picker rules stay intact.
The lab and normal profiles remain separate. USB readback matched 385
files (inventory SHA-256
`8fd43c3d045fa452bb0e4eb09afce78ce39689fac9da07ad03e5c3d3eb5e294f`),
all earlier shortcuts and 1,042 recovery files. The kernel firmware flag
remains off. No GPU trial, IR stream, AWDL or CUDA driver is included.

The [installed dispatch](../radio/start-native.sh) precedes the unchanged
legacy script in the existing one-shot job; no launchd reload or new job.
Only a marked boot dispatches to the [local helper](../radio/NativeBoot.swift).
It checks the OS, safe boot, boot flags, two loaded UUIDs, idle dual
camera, PCI device and gate, independent network, USB device IDs, input
hashes and ownership. The USB IDs are presence checks, not a fresh
recovery audit. It records one attempt before attachment, matches the
controller across registry views and requires a pristine firmware status
before upload. No retry or hardware reset. The separate login preference
requests power once on a matching published port; macOS manages joins.

For review only: `sh scripts/build_native_boot.sh` builds and runs the
simulated policy tests without installing anything. Two local builds
matched. The private stager has separate `prepare`, `publish` and `check`
modes. The [installer](../tools/native_startup.py) requires the exact
reviewed local builds, a verified rejoin, USB readback and unchanged live
connection for `rehearse` and `enable`. The live lab declined the new
helper in read-only mode as expected. The marked USB boot subsequently
completed the one-shot job and recorded exactly one successful join.

### Normal boot rehearsal

`./orchard review-normal-native` works only on temporary private copies.
It checks the original normal boot and the two differences in the USB
picker policy. It copies five files to two distinct bundle paths while
leaving every driver referenced by the old configuration intact. After
one simulated config switch it restores the original config, confirms
the old rescue helper recognizes the result, then removes the unused
aliases from the copy. The 385-file inventory, both loaders and the three
existing OpenCore validator findings matched. There were no new findings.

This is **not** a deployment tool. Do not copy the USB configuration
onto the internal disk. The old rescue helper cannot restore this pair.

### Early USB startup

**December 27, physical Work boot, 24G720.** The USB station marker
plus the active 400 ms Type Cover guard identified Work. The helper
started at 12 seconds, waited for the backup route and console, claimed
at 36 seconds, requested firmware at 97 seconds and published the port
at 103 seconds. That leaves 61 seconds between claim and request, not
61 seconds uploading firmware. There is no per-operation breakdown for
that interval. A later HTTPS request bound to the Marvell port returned
200. The owner reported automatic Wi-Fi and Bluetooth power. The Apple
Bluetooth service still failed [verification](references/STALLS.md#after-maintenance).
No firmware retry, AWDL interface or clipboard transfer.

`./orchard startup` now distinguishes Work from a generic USB marker
and reports these intervals from complete current-boot records. The
normal installer does not accept USB log records. A published port is
not a join timestamp.

**December 27, Clean, second boot.** The 400 ms typing guard was present.
`./orchard startup` distinguishes this profile from Work using both
the typing guard and the loaded Bluetooth plugin inventory. An incomplete
inventory leaves the profile ambiguous.
At 19 s startup waited for the independent route, at 35 s for the
console, and at 47 s acquired its one-shot claim. At 94 s the
post-claim readiness window had expired. This is not proof of which
query was slow. The controller was attached but the log had no firmware
request, the port was absent and no Bluetooth function had appeared.
No claim was removed, hardware request replayed or launch job reloaded.

Both one-pass helpers below reproduced the earlier hashes. On Clean,
three comparisons matched all six classes. The six direct samples took
542-599 ms; the three old samples took 1,513-1,545 ms. The attached
controller passed the read-only preflight. Both replacements and both
prior versions were verified on disk. These measurements do not establish
the next cold boot's startup time. The existing USB pending marker
retains the login fallback on binding-12. The independent Mesh/HCI
station owns its firmware startup and does not run those helpers.

On this installation, `python3 -B tools/station_update.py --registry verify`
checks both files and their signed backups. `rollback` restores the previous
pair without touching the one-shot record. The installer takes `review` or
`enable` and four paths (two independent normal builds followed by two USB
builds). It requires the recorded Clean stop, exact driver, power, route,
camera, system integrity and recovery checks. The prior exit 77 remains
a failed live startup. Only offline preparation of the independent HCI
profile can use the installed replacement receipt instead.

**Registry reader.** `sh scripts/build_native_boot.sh registry-usb`
and `sh scripts/build_native_boot.sh registry` build separate candidates.
Run the generated sibling `compare-registry` as the desktop user, not
the startup executable. [One traversal](../radio/StationRegistry.swift)
per readiness sample replaces repeated class queries. PCI marker and
ownership checks, power, independent route, camera, timing and one-shot
requirements still apply. Discard an invalidated traversal. No registry
entry or property is cached between samples.

On this running Work desktop, three [comparisons](../tests/station_registry.swift)
matched all six classes by registry ID and relevant properties before
and after each legacy sample. The six direct traversals took 317 to 548 ms
each; three rounds of six `ioreg` calls took 912 to 1,189 ms per round.
This does not measure a cold boot. Both installed helper builds still
reproduced their original digests before the Clean update above.

**2026-12-19, Work on the recorded Surface, 24G720.** The installed
[USB helper](../trials/early-usb.patch) shares the [normal startup
checks](#early-normal-startup) but requires the USB station marker,
Kingston and an active independent Realtek en1 as the primary route.
For pre-login startup it also requires Work's 400 ms typing guard.
Without that marker (including the original `native.cfg`), or after
an interrupted early attempt, it waits for login. Its separate
`.early-usb-pending` marker does not change internal startup.

On AC use `configfile /work.cfg` or `configfile /proof.cfg` and let
the five-second menu expire. **Do not press A** for daily use.
Sign in within three minutes for the fallback. Leave Camera closed
until startup finishes. The front and rear cameras are available to
apps on demand; no capture is needed to start Wi-Fi. Login power
and saved network selection are separate from driver registration.

Check `./orchard check-native-boot` and compare the latest
`Orchard USB:` entries in `/var/log/surface-orchard-radio.log` with
the current boot. Two matching signed builds, the installed helper,
login backup, seven menus, Work and Proof payloads and recovery set
were verified. Pre-login publication and a saved join on this path
still need a physical boot. No change to EFI, kernel drivers or the
manual GPU and radio profile.

For the recorded private checkout only, build twice with
`sh scripts/build_native_boot.sh early-usb`. With the same recovery
volumes as the normal review, use the two distinct output paths in
`python3 -B tools/early_station.py --usb review "$A" "$B"`.
Only `enable` instead of `review` installs. To restore only the original
USB login timing use `python3 -B tools/early_station.py --usb rollback`.
Neither action reloads the job.

### Association without traffic

**December 29, Port, binding-18.** After earlier successful requests on
channel 36, two bound HTTPS probes failed at TCP on the same recorded
join. The Apple interface still showed power, service, station mode and
an active link. IPv4 was still assigned. The station's scoped IPv4
gateway had an incomplete ARP record and a reject route. Gateway probes
on that interface received no reply. At the same time the separate
adapter reached its own gateway and returned HTTP 200 from Apple.
This does not identify where packets were lost.

With that separate adapter primary, one macOS Wi-Fi off/on cycle
completed. Both power transitions were confirmed. No automatic rejoin
was observed during the initial wait. An undirected scan returned six
results. A request for the previously saved network, without passing
credentials, was followed by another recorded association, IPv4 and a
gateway reply. No firmware reload, default route change or reboot.
Six HTTPS samples over two minutes on that second association all
returned HTTP 200 with the matching Marvell source IPv4 address.
This is a recovery observation, not proof the intermittent loss is fixed.

On a failed bound request, `./orchard wifi-link --https` now checks the
station's scoped default gateway and ARP cache. It reports an incomplete
entry only for the same link, address, interface and unchanged gateway.
It never prints the gateway, pings it, disconnects or retries. Do not
automate a power cycle from an ARP observation.

### Deferred login

**December 28, 24G720, physical internal boot after Twin.** Binding-12,
not the requested Port profile. The previous guarded attempt left its
pending directory. The next launch waited for login at uptime 18 s
and ended at 198 s, before a claim, PCI attachment or firmware transfer.
Console login occurred about 37 minutes after boot. No native Marvell
port or Bluetooth USB device was present. The independent adapter was
primary. Both enhanced color cameras were advertised, not capture-tested.
This is an earlier failure than Apple's Wi-Fi power decision. Neither
the pre-login power job nor a change of network can create a missing port.

`./orchard startup` now distinguishes this stopped job from a job still
waiting. It checks the final event sequence, boot time, log metadata,
one-shot exit and absence of a verified claim. These diagnostics never
grant a second attempt. Bluetooth service verification failed on plain
boot; [plugin isolation](references/STALLS.md#bluetooth-plugin-isolation)
is separate. No retry, pairing reset or changes to the internal EFI.

**December 29, installed on 24G720; next daily boot untested.** From
the physical [Port desktop](FUSION.md#host), both signed binding-12
helpers and their pinned v4 rollback copies passed readback. Both
pending guards were retained. No reload or second firmware request.
The earlier refusal below was on plain boot, not this Port session.

In the pending-guard case, [StationLogin](../radio/StationLogin.swift)
waits up to the first hour of uptime for two matching user console
observations before starting the 180 s hardware budget. It stops on
system wake or a changed user and rechecks before claiming and before
firmware. No marker removal, extra attachment, repeated firmware request
or change to early eligibility. Normal and USB Work still require their
own exact binding-12 platform and device checks. Port runs a different
driver; it does not run these helpers.

Build twice each with `sh scripts/build_native_boot.sh login` and
`sh scripts/build_native_boot.sh login-usb`. The two signed builds per
mode matched, including the delayed-login, owner, wake and deadline
tests. The plain binary's read-only `--check` matched the unclaimed
station. Neither result is a real launch. The installer refused the
unverified Apple service as intended.

For this workspace only, from a healthy [Port](FUSION.md#port)
desktop with both USB registry views confirmed, working link, AC,
independent route and verified recovery pair, pass the four paths in
the order above to `python3 -B tools/station_update.py --login review`.
The two pending guards and original registry pair must still match.
Only `enable` instead of `review` installs the inactive daily pair.
Check with `--login verify`, or use `--login rollback` to restore the
two pinned v4 backups. No job reload or boot selection. On the next
plain boot verify actual startup, Bluetooth power, camera availability
and a Marvell-bound HTTPS request separately.

### Station readiness

**December 27, after Start.** The plain helper waited on configuration
at 21 seconds, claimed at 27 and stopped at 29, before requesting
firmware. The installed version used the same label for an unavailable
dynamic store and an invalidated IORegistry traversal. It cannot tell
which occurred. Neither the Apple Wi-Fi port nor Bluetooth USB appeared.

The new source distinguishes these conditions (`configuration` and
`registryChanged`). Both use the existing bounded wait and require two
consecutive good samples and unchanged PCI, gate and controller identity.
An I/O error, active camera, changed owner or failed route is still a
hard stop after claim. No second attachment or firmware request.
Two independent builds per mode matched; the policy tests exercised
384 timing windows and 48 owner changes per build. **Not installed.**
The [Bluetooth integrity failure](references/STALLS.md#start-and-plain-restart)
still blocks deployment after the [USB repair](references/STALLS.md#kingston-repair).

For maintainers: build twice each with `sh scripts/build_native_boot.sh registry`
and `sh scripts/build_native_boot.sh registry-usb`. These now produce
the resampling candidates, not the original registry hashes. Pass the
four output paths in that order to `python3 -B tools/station_update.py --resample review`.
This requires the exact stopped normal job, valid Apple service,
independent link and verified recovery kit. Only `enable` replaces
the next-boot pair. `--resample rollback` restores the pinned `-v4`
backups. Neither operation clears pending guards or starts the radio.

#### Previous startup helpers

**December 27, 24G720.** On the internal binding-12 boot the previous
helper started at uptime 17 s, claimed at 23 s and stopped with
`environment`. The controller was attached but idle. No firmware bands,
native interface or USB Bluetooth device appeared. This older message
does not identify which check failed. Do not delete the claim or reload
the service. The [Bluetooth service failure](references/STALLS.md#after-maintenance)
is a separate problem.

The [new helpers](../radio/StationReadiness.swift) identify the blocking
check and distinguish waiting, attachment and the firmware boundary.
The [time budget](../radio/StationWindow.swift) requires two consecutive
ready samples before claiming, preserves the observed owner and never
extends the original three-minute deadline. After claiming, only an AC
or console transition can settle for up to 30 seconds per checkpoint.
An interrupted wait requires two good samples of the same device.
Neither attachment nor firmware is retried. A changed owner, active
camera, unexpected profile, missing required USB path or unexpected
controller state after claiming stops the attempt. A firmware request
message is not evidence of radio operation or of a successful join.

On the original installation, two independent signed builds per mode
matched. The preflight checked the stopped job, idle attachment,
independent link and recovery kit before installing the new plain and
USB Work helpers. They do not change the dispatch, kexts, independent
automatic profiles, manual trials or rescue boot. Readback and the idle
registry check passed. No live service reload. For this installation:

```sh
python3 -B tools/station_update.py verify
./orchard after-restart
```

The second command requires a private pre-maintenance marker. Check
the job result, interface, menu power, saved join and USB device
separately on the next plain AC boot. Camera can be closed throughout.
To reproduce the upgrade **only** on the identified pre-firmware failure,
build twice each with `sh scripts/build_native_boot.sh settled` and
`sh scripts/build_native_boot.sh settled-usb`. Pass the four separate
paths in that order to `python3 -B tools/station_update.py review`.
Only `enable` instead of `review` replaces files. The guarded
`python3 -B tools/station_update.py rollback` restores the immediate
`-v2` predecessors, leaving the older `-v1` and `-login` backups intact.

**First plain boot with the update.** The single claim was recorded
at 27 seconds. The helper observed a console transition at 40 seconds,
confirmed stability at 46 seconds, requested firmware at 48 seconds and
published the port at 51 seconds. The older helper's generic stop does
not establish that it saw the same transition. The post-boot check only
reports timings from a complete, ordered final attempt in the trusted log.

Apple Wi-Fi was powered and linked on channel 36. The driver showed one
selection, one submission and one connection. Six HTTPS requests bound
to that same Marvell join over two minutes returned 200 with a matching
local address. The independent adapter stayed primary. No manual join
was issued by the check. These requests were not a test of the phone.

The iPhone owner reported seeing the Surface but not sending a file.
In the first boot minute the Apple peer service ignored the station as
non-Wi-Fi 337 ms after it was added. The BSD station role was Wi-Fi,
but selected and active media were Ethernet. No AWDL pair was confirmed.
Handoff listeners were present; no clipboard was read. Do not retry
the firmware, rename the service or infer a transfer from discovery.

### Early normal startup

**December 19 follow-up, normal and USB Work.** If the radio's PCI node
was visible before the first driver gate, the original helper could stop
with a device error before claiming startup. The revised helper waits
within the same three-minute deadline for the same marked PCI device.
It records the first gate identity even if it appears between registry
queries. The complete device, gate and controller checks still apply.
Two matching complete observations are required. A different owner,
conflicting markers, an existing controller or a failed gate are not
reasons to retry. This wait never applies after the claim or to manual
GPU boots. It is a possible timing failure, not a diagnosis of every
previous boot with an inactive Wi-Fi switch.

The two helpers were each built twice with matching signatures and
hashes, tested with delayed and changing registry samples, and installed
on the recorded machine. The installer checks both the original `-login`
backup and the previous `-v1` helper on upgrade. Failed readback restores
the immediate predecessor. Explicit `rollback` still restores login timing.
The first physical boot with the new helpers has not been observed.

**2026-12-19, internal binding-12 only, 24G720.** The existing
RunAtLoad radio daemon already ran at system startup. Its old helper
waited for a desktop owner of `/dev/console` before attaching the
controller. The new [normal-only build](../trials/early-start.patch)
also accepts the system console while on AC. The [Work helper](#early-usb-startup)
is separate. Safe Mode, other OS builds,
different driver pairs and mixed boot markers are not eligible.

The [readiness check](../radio/EarlyStation.swift) waits up to three
minutes for power, the system configuration service, Intel acceleration,
idle cameras, USB hardware and the matched driver pair. It requires
two stable observations of the original PCI owner. The existing one-shot
claim precedes attachment. There is no firmware retry. When starting
with the system console, the helper creates a root-owned
`.early-station-pending` directory in the Radio folder. It removes its
own marker only after two matching observations of the native port and
station on the attached controller. An interrupted attempt that leaves
this marker makes subsequent boots wait for login again. Sign in within
three minutes on AC in that case. Never remove the marker to retry.

This moves registration earlier in **macOS**, not into OpenCore or the
disk unlock screen. It does not unlock a Keychain, select a network or
force Apple's menu UI. The user-session power preference still applies
at login. A port can be published before a saved network becomes usable.

For the first attended test, shut down, disconnect the Kingston, leave
AC connected, and power on normally. Keep the fallback network available.
After login use `./orchard check-normal-boot` and compare with the latest
normal startup in `/var/log/surface-orchard-radio.log`:

```sh
rg '^Orchard normal:' /var/log/surface-orchard-radio.log | tail -3
```

`claim` and `native port published` include seconds since boot and
`console=system` or `console=user`. The former indicates system ownership
at that observation, not a sighting of the icon or proof of association.
No network names are logged. Check the current boot independently;
historical lines persist. The new timing still needs a physical boot.

Two matching signed builds, simulated readiness and failure cases,
the original helper backup, the normal job, and all 1,042 recovery
files were checked on the recorded machine. No job reload, firmware
request, EFI modification or USB profile change during installation.
For that private checkout only, run `sh scripts/build_native_boot.sh early`
twice. With the verified recovery volumes, en1 and AC, pass the two
output paths to `python3 -B tools/early_station.py review "$A" "$B"`.
Only `enable` in place of `review` installs. To restore the pinned
login-timed helper for the following boot, use
`python3 -B tools/early_station.py rollback` as the desktop user.
This rollback does not touch the running controller or the boot disk's EFI.

### Normal station recovery

Only for the recorded Surface on 24G720. The normal profile uses the
same five driver files as `native.cfg` at two additional bundle paths
and a separate `orchard,normal-station` property. The prior files
remain intact. The five-second picker, internal launcher, Intel graphics,
Safe Mode exclusion and one-attempt limit are retained. The recovery
stick and en1 are mandatory for installation, not for ordinary startup.
**Connect AC and leave Camera closed until the radio starts.**
The original login-timed helper and fallback require sign-in within
three minutes. See [early startup](#early-normal-startup) for the current
internal helper. The helper does not reset or retry the card.
Never start another firmware upload on a marked boot.

Use `./orchard startup` for the normal jobs and `./orchard check-normal-boot`
for the station and IPv4. Neither requests an HTTPS transfer. To check
the first completed join before opening cameras or selecting a network,
choose **one** optional test for the existing IPv4 default:

| Existing default route | Six Marvell-bound requests to Apple over two minutes |
| --- | --- |
| Built-in Marvell Wi-Fi | `./orchard check-normal-boot --sustain-direct` |
| Independent en1 adapter | `./orchard check-normal-boot --sustain` |

No route changes, connection retries or second firmware requests. Both
tests require a stable station, address, first join and boot. They stop
if the default route changes at a check, including when en1 takes over.
The first form is for the **internal** profile only. The USB trial and
the installation gate still require en1. Keep remote access intact; a
VPN, a different primary interface or a later join can make this test
inconclusive without indicating a broken driver. A matching sample does
not prove that login was unattended. Confirm that separately. A passing
USB test does not pass this check.

**2026-12-18, ordinary macOS.** After an earlier power-on with the
Kingston present loaded the old count-only radio, the next ordinary
boot with the stick removed matched the internal binding-12 profile.
The owner reported working Wi-Fi. The startup claim, firmware, first
join, 5 GHz station, IPv4, powered Bluetooth, camera policy and touch
jobs passed the normal checks. With en1 still the default, all six
Marvell-bound HTTPS requests to Apple returned 200 over two minutes.
The same first join and source address remained in use at every check.
This is sampled traffic, not proof of unattended login, uninterrupted
service, DNS routing, sleep recovery, AWDL or new camera captures.
Connecting the Kingston after login did not change the loaded driver.

If the new profile fails, use the verified Kingston. `configfile /normal.cfg`
at its GRUB prompt boots the previous radio without the custom cameras;
`configfile /video.cfg` retains the dual cameras with the older radio.
If the [internal typing guard](DAILY-USE.md#plain-boot-input) was installed,
restore stock input first. The station helper refuses the guarded configuration.
For the **exact previous internal configuration** choose Try Ubuntu in
UEFI mode, leave the internal EFI unmounted and run:

```sh
sudo python3 -B /cdrom/SB2/undo_station.py
sudo python3 -B /cdrom/SB2/undo_station.py --restore
```

The first command only inspects. The second checks the recorded partition,
two loaders, old bundles, backup and current config, restores the prior
file, syncs and unmounts. It rejects unknown configs. It leaves inactive
files in place: an unmarked boot runs the original startup policy. Do not
delete the extra bundles or remove a dispatcher to recover. These commands
are for this private kit only. Neither the backup nor firmware is in Git.

[Installation logic](../tools/normal_station.py) has separate read-only
review, USB preparation, explicit install and read-only verification modes.
On 2026-12-15, preparation verified the new helper and backup on the
Kingston. After repeating the six-sample first-join check, the installer
verified all 396 existing OpenCore files, added five files, installed
the separate dispatch and selected the new configuration. Read-only
remount verified all 401 files and both loaders. It did not restart
macOS. The first ordinary login was verified December 18, before the
early-start helper was installed. The
switch and full rollback were exercised on a private copy of the actual
EFI; the new Linux command has not run against the real ESP. The original
Ubuntu recovery path remains available. An OS update or different driver
UUID requires fresh qualification before use.

### Marvell on a mapper boot

**Isolated prerequisite, not an installation.** On the 2026-12-15
physical-v2 compute boot, the 8897 was visible on PCI at 01:00.0 with
an IOMMU selection property, not an attached station. The Marvell
Bluetooth USB function was absent. See the separate [Bluetooth service
check](references/STALLS.md#bluetooth-service-restarts). Do not load
the working binding-12 driver on this mapper configuration.

The usual firmware and packet mappings request `kMapped` without an
explicit mapper. XNU can [fall back to the system mapper](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IODMACommand.cpp#L272-L275).
The [PCI open path](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1990-L2005)
can take the device-mapper request from the client before resource
selection. A selection hint does not establish that a usable mapper
will be available after opening the device.

`bash scripts/check_radio_mapper.sh` tests the
[buffer contract](../radio/mapper/RadioTrial.hpp) and compiles the
[IOKit adapter](../radio/mapper/RadioMapper.cpp) as an unlinked object.
The caller must own a separate, explicit device-mapper open, power
generation and close. The adapter requires the recorded PCI identity,
D0, bus mastering off, a stable command and a device-specific mapper.
The [Linux 32-bit constraint](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/pcie.c#L2751-L2755)
applies to the last byte as well as the first. Keep the CPU descriptor
and its device-visible address separate. Require one unchanged span,
explicit completion and detach, then recheck the same provider.

ASan and UBSan checked all 65,536 command words, 8,193 positions around
the upper address boundary, 230 binding changes and the ten padded
lengths from 256 through 2560 bytes using synthetic data. No firmware
is used. A [second fixture](../tests/radio_mapper_adapter.cpp) compiles
the same IOKit adapter against a host stand-in. It checks 26 initial
refusals, 48 generation or provider changes and 15 mapping faults.
It also requires explicit completion before detach: XNU's
[automatic prepare and detach paths](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IODMACommand.cpp#L408-L440)
can clear a failed preparation or complete implicitly. The test cannot
write a PCI command, ring a doorbell or load a
driver. Packet rings, cache lifetime, physical BAR addressing, interrupt
delivery, actual device DMA and simultaneous operation with the GTX
remain unverified. No radio or GPU boot policy was changed.

### Station buffer handoff

**Host experiment, no station installed.** The [binding-12 peer
check](#peer-interface-isolation-experiment) applies these changes to
temporary copies. The version on normal boot has not changed. The
[span check](../radio/mapper/StationSpan.hpp) requires one aligned
segment, the requested length, a matching final offset and *all* bytes
in the card's 32-bit address space. It uses [the I/O
view](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IODMACommand.cpp#L1065-L1099)
again after synchronization and when checking out a cached buffer.

Two failure paths in the direct 8897 ring matter here:

1. A failed transmit mapping could leave the station busy without a
   descriptor that could complete. Reproduced before the
   [submit change](../trials/station-submit.patch). The busy bit now
   changes under the lock at descriptor insertion. A previously pending
   transmission stays pending.
2. The [vendor PCIe path](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_pcie.c)
   can leave the same data slot on failure, while the event path can
   proceed despite a failed unmap. A [separate receipt
   callback](../trials/station-receive.patch) must succeed before
   either path consumes a slot. The [host](../trials/station-span.patch)
   retains a failed receipt for a later call or teardown. Teardown does
   not deliver data. The callback changes a private structure; rebuild
   **all** C and C++ units together. Never mix objects with the old ABI.

The [fixtures](../tests/station_span.cpp) compile the patched firmware
and packet callbacks with host stand-ins for IOKit. In the linked ring
tests, the simulated card receives or supplies bytes only through the
mapped buffer. The CPU's separate receive buffer starts poisoned.

| Test | Host result |
| --- | --- |
| [Transmit](../tests/peer_tx.c) | 8 failed submissions with zero or one frame pending, 4,096 sends |
| [Data and actions](../tests/peer_ingress.inc) | 6 failed receipts then retry, 4,193 frames including 80 actions, 32 slots drained |
| [Firmware events](../tests/station_event.inc) | 1,024 refusals (callback absent, query, sync, changed address), 256 successful completions, 8 slots drained |

This does not request a device-specific mapper. No card, firmware,
interrupt or AirDrop transfer is involved. A later hardware interrupt
after failure is **not** guaranteed. The test drives retries explicitly
and does not establish the cause of any observed system stall.

### Device-mapped station candidate

For the one-boot alternative see [binding-18 on fusion.cfg](FUSION.md).
Its first manual radio action uses the closed-device check in the
native gate, with a separate request to attach the network controller
only after release. It never loads two radio clients or uses the daily
login trigger. The following binding-16 instructions remain separate.

**Binding-16, build only.** Not the internal driver and not on
`pair.cfg`. Before considering any station test under VT-d, the
[paired marker check](#paired-kingston-trial) must pass on hardware.
Do not install this on top of the inventory client. The two clients
would compete for the same controller.

```sh
bash scripts/check_radio_mapper.sh
bash scripts/build_marvell.sh native-mapped
./orchard verify-station --mapped "$BUILD/build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
```

Use the build directory printed by the script. There is no automatic
attach operation. The candidate requires `orchard,station-mapped` as
well as the existing native marker. Only the controller requests a
device mapper. [IOPCIFamily's open path](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1990-L2005)
observes the client property before assigning resources. Merely changing
the boot arguments is insufficient: [XNU can choose the system mapper](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IODMACommand.cpp#L272-L275)
when no explicit mapper is supplied.

The [domain owner](../radio/mapper/StationDomain.hpp) holds the PCI
endpoint's own mapper through firmware and packet teardown. The
[station patch](../trials/native-mapped.patch) keeps page-aligned
buffers and requires a single checked 32-bit device range. It refuses
an inherited open, changed owner or already-running firmware session.
Power notifications invalidate the attachment; there is no automatic
resume. An unconfirmed bus-master stop quarantines outstanding buffers
instead of returning them to the allocator. That deliberate retention
is a failed test, not successful cleanup.

Two fresh builds matched UUID `35581FE5-1CDA-3691-A980-78CC9D08FEB6`,
936 imports, 234 local and 1,224 inherited method slots. The 554 C++
and 859 MLAN stack records peaked at 1,800 and 904 bytes respectively.
Offline tests exercised changes during allocation and synchronization,
completion failures, all four permitted initial PCI command words,
4,096 concurrent receive-buffer reuses and the binding-15 queue tests.
The recorded 12, 15 and 16 builds passed their own binary checks and
each refused both other revisions. No on-card DMA, association, wake,
Bluetooth or peer transfer is claimed for binding-16.

**Mapper lifetime check, 2026-12-17.** The matching total of 1,458
method slots does not establish who handles power changes. The regular
station inherits controller slots 128, 257 and 258 from IOService.
The mapped station must handle termination and both power notifications
itself. The [verifier](../tools/native_layout.py) now checks each exact
binding against the mapper policy from the matching plist. The recorded
binding-12 and binding-18 audit binaries passed (231 and 234 local
methods respectively). Each rejected the other policy. This verifies
dispatch, not attachment, a suspend/resume cycle or a transfer.

### Isolated radio mapper bundle

**Private build only.** This experiment checks whether the PCI framework
can supply a dedicated mapper to a separate client for the 8897. It
cannot start a station, publish a peer interface or turn on Bluetooth.
Neither the ordinary EFI nor the Kingston includes this bundle.

```sh
bash scripts/check_radio_mapper.sh --bundle
# Use the output directory containing request-radio-map and the kext.
python3 tools/review_radio_mapper.py "$RADIO_BUILD"
```

The [private reviewer](../tools/review_radio_mapper.py) requires the
[capacity copy](NVIDIA-RESEARCH.md#three-stage-capacity-experiment), the
recorded boot collection, a pinned helper and exactly 313 driver imports.
It adds only the explicit one-byte WLAN marker and a single driver entry
to the configuration, and two files to its Kexts directory. On 24G720,
385 files matched on two reviews, including the unchanged GTX executable.
OpenCore reported the same three existing findings, with clean stock
projections. The five-second picker is unchanged. There is no media
writer for this profile. It is **not** a replacement for the 383-file
executable-only transition. Do not copy it into normal startup.

The [service](../radio/mapper/OrchardRadioQualification.cpp) checks
the OS build and registry identity at attachment. No PCI open occurs
until an explicit administrator request. The
[separate helper](../radio/mapper/request_radio.m) is read-only by
default. Its one optional request requires a local root terminal,
the separately completed capacity check, AC, Intel panel, independent
en1, no conflicting camera or station, and repeated matching services.
An active display in software is not evidence that a person can see
the panel. Any later device test still requires on-site supervision.

The test rejects an existing domain, changed power generation, enabled
bus mastering or competing owner. The [PCI close implementation](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L2041-L2077)
can remove the selection hint. Do not restore it by hand or infer
mapper identity from it. Require the same PCI state and a closed
provider; do not retry, even on failure. No card-facing address, BAR
access, firmware command or bus-master enable is part of this test.

The host fixture admitted one of 16 callers, exercised all four permitted
command values, 12 open or close failures and 50 generation changes or
client replacements. No replacement owner was closed. The helper
rejected 14 incomplete or conflicting reports, and the no-argument
check returned 77 on physical-v2. Both existing GPU helpers were rebuilt
byte-identically after the environment checks were shared. No physical
8897 mapping has been attempted.

#### Inventory alternative

To review the newer [GPU engine inventory](NVIDIA-RESEARCH.md#firmware-and-engine-inventory)
and the radio host check together, first prepare the separate 383-file
inventory copy. Use a new build directory for the matching helper:

```sh
bash scripts/check_radio_mapper.sh --bundle --inventory
python3 tools/review_radio_mapper.py --inventory "$RADIO_BUILD"
```

This creates or verifies only `private/compute-host-inventory`. It
adds the same radio bundle and one-byte property as the capacity
variant. Both builds keep the same five-second picker and radio driver.
The combined copies differ only in the GPU executable. Their manual
helpers are **not** interchangeable. Neither the default 383-file
transition nor ordinary startup accepts these two 385-file profiles.
There is no USB installation step here.

The [helper](../radio/mapper/RadioAction.inc) permits its single
mapping request only after the inventory reports validated masks,
capacity and release. A result of initialization needed or unknown
engines is a stop, even when the GPU was released. Check AC, panel,
the separate network and the same devices before and after the
request. Do not repeat an unconfirmed request. These are checks in
the local helper; the kernel service does not orchestrate the GPU.

The [host test](../tests/radio_action.m) runs the same sequence
without IOKit service calls, including 33 interruptions per variant,
incomplete reports, policy changes, missing local terminal and a
failed submission. Both ASan/UBSan builds passed. On 24G720 both
private reviews matched all 385 files and 313 radio dependencies.
Each helper and source profile was refused in the opposite mode.
No physical test of either combination has occurred.

#### Paired Kingston trial

`pair.cfg` is the additive, manual inventory variant only. The private
review above must already have succeeded. On the recorded desktop,
`python3 -B tools/stage_pair.py review "$GPU_BUILD" "$RADIO_BUILD"`
checks the two matching inventory helpers, not the capacity helpers.
The explicit `publish` mode additionally requires the original verified
Kingston and separate installed recovery filesystem. It refuses to replace
an existing profile. Use `check` to verify it without writing. The original
physical-v2 `compute.cfg`, native station and boot defaults stay intact.

On an attended boot use `./orchard check-compute-boot --inventory`
before the [manual engine checks](NVIDIA-RESEARCH.md#firmware-and-engine-inventory).
The command requires **both** waiting clients. It compares each with
the same-boot login report, then checks them again at the end. A mapper
missing since login, a replacement service on the same PCI device, an
additional station or a previous request blocks this initial check. A
standalone GPU-only inventory build is not sufficient. No request is
issued by the check. A successful result is not authorization to run
the next stage unattended.
The radio helper without arguments must report waiting after a complete,
released GPU result. Only then is a single local `--check-radio-host`
applicable, after rechecking the physical panel, AC and en1. Stop on
any other result. There is no firmware start, station, camera capture,
AWDL or CUDA dispatch in either helper. For everyday use boot internal
macOS, or `native.cfg` on the original USB. Do not use retired trials.

### AirDrop menu bar

On 24G720, open System Settings > Control Center > AirDrop and choose
Show in Menu Bar. On the 2026-12-15 compute boot this changed the
visibility preference to true and added Apple's own
`com.apple.menuextra.airdrop` status item. No discovery or contact
setting changed. To undo, choose Don't Show in Menu Bar.

The menu is independent of transport. This boot has no Marvell trial.
The working native station also had no `awdl0` peer interface.
Use `./orchard airdrop` on a radio boot; an offered Share action is not
an endpoint or a transfer. Require a real transfer in each direction
with an iPhone and test Universal Clipboard separately.

### Combined lab

For the original Surface **only**, `configfile /lab.cfg` is the optional
combined trial. It is not an upgrade to normal startup. Use
`video.cfg` for the color cameras
with the previous radio. Do not activate the retired `devices.cfg` radio.

| Component | What is present | What is not established |
| --- | --- | --- |
| Marvell | [Apple menu, WPA2 rejoin, DHCP and repeated bound HTTPS transfers](#binding-12-live-traffic) | Power-off readback, sleep/wake and boot-time association |
| Apple sharing | Read-only `./orchard airdrop` check | No AWDL peer path or verified AirDrop or Universal Clipboard exchange |
| Cameras | Dual RGB driver and verified [white indicator + CAM3 standby interlock](CAMERA.md#white-indicator-and-passive-standby-trial) | No IR stream, illumination or face authentication |
| GTX 1060 | [Passive PCI visibility](NVIDIA-RESEARCH.md#passive-trial-boot-pci-confirmed-compute-unavailable); Intel drives the display | No PCI probe driver, GPU DMA, CUDA runtime or training |

**Before booting:** run `./orchard check-lab-boot` as the desktop user in
the original private checkout. It requires the qualified Kingston and
internal Ubuntu volumes, 24G720, AC, the Intel accelerator and independent
USB network on en1. Save work, connect the base and stay at the Surface.
A previous passive GPU boot had a [black panel after display sleep](references/DISPLAY-WAKE.md).
A prior Marvell build panicked at attach. Combining devices can introduce
additional failures. Do not attempt an unattended or remote-only restart.

1. Boot from the Kingston (Volume Down + Power). At Ubuntu GRUB press
   `c`, enter `configfile /lab.cfg`, then choose macOS without setting
   a default. The five seconds apply to OpenCore, not the GRUB menu.
2. After login run `./orchard check-lab-boot --require-recovery`, `python3 tools/trial_devices.py status`,
   `./orchard gpu`, `./orchard wifi` and `./orchard airdrop`. No hardware
   requests are necessary for these checks. Unavailable (77) on GPU memory,
   Wi-Fi service and AirDrop is expected on an idle lab. The lab check itself
   must pass. With `--require-recovery` it checks for the loaded binding-12
   driver and matching camera guard, never the USB contents. For the channel
   trial substitute `--require-channel` (binding-10 only). The earlier
   `--require-join` checks only binding-8; `--require-scan` accepts 7 through 12.
   `--require-personal` checks binding-9.
   Use `--require-session` for the binding-11 and guarded pattern pair. A verified
   replacement on disk does not change the currently loaded driver.
   Without that option the general check also recognizes a good binding-6
   boot. Use `python3 tools/stage_lab.py check-recovery` separately for the
   replacement media. If a check contradicts the expected state, stop.
3. Before considering any hardware request verify a visible display, en1
   connectivity, cameras idle, station gate waiting, no controller and no
   port. The optional CAM3 guard can be skipped. Only before radio attachment:
   `python3 tools/trial_devices.py ir-pulse` checks the white indicator
   alone. Only the person who saw the white light appear alone and go out
   may continue with `python3 tools/trial_devices.py ir-standby`. This
   reads the sensor in standby and is not a video test. Stop on uncertainty.
   On the pattern pair only, follow the [separate test](CAMERA.md#ir-vertical-pattern)
   before any radio request. To test Wi-Fi alone, skip **all** IR steps.
   The [manual station steps](#station-binding-candidate) remain separate,
   attended operations. Wait for each result and never retry an uncertain
   request. These checks do not themselves confirm a working radio.
4. To return to normal, shut down, remove the USB and start normally.
   Keep recovery media available. Never set the trial as a default.

[Staging](../tools/stage_lab.py) uses the recorded station inventory and
independently verified passive configuration. It disables the GPU removal
SSDT and removes the iGPU external-GPU disable property only in the lab.
It tags CIO2 with `orchard,lab-trial`. The first lab used only the pinned
signed camera executable from the older devices tree. Binding-6 replaced only
the radio executable relative to the first lab. The other 382 files
match station byte for byte. Binding-7 pairs the new station with the
separately verified guarded camera executable. The existing
`dart=0` and `DisableIoMapper` are preserved. Changing [OpenCore's mapper
setting](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Docs/Configuration.tex#L2498-L2510)
could disrupt both Ethernet and Wi-Fi. The [GPU mapper test](NVIDIA-RESEARCH.md#two-step-gpu-qualification)
uses a separate USB profile, not this combined boot.

On the original private tree with the verified binding-6 lab and
guarded camera build, use the following separate operations. The current
pair changes two executables, not the picker, shortcuts or config:

```sh
python3 tools/stage_lab.py prepare-scan "$WIFI"  # private only
python3 tools/stage_lab.py update-scan           # explicit Kingston update
python3 tools/stage_lab.py check-scan            # readback only
# To restore the exact previous pair, including an interrupted swap:
# python3 tools/stage_lab.py rollback-scan
```

Each replacement is a verified same-volume rename. The pair is not
atomic on FAT; never boot while writing. Mismatched pairs block trial
requests. On media removal recheck identity before rollback. The old
`prepare` and `publish` operations are for binding-6 only.
`check` is read-only. The private EFI and firmware are not
distributed. Passing file checks is not a combined hardware result.
The binding-7 Kingston update matched 385 files (tree
`b7a1d06501d429778e8a792edb231083a2a6643b1c2349036f36524b07f8c25c`)
and verified the 1,042 recovery files before and after replacement.
The running station was still binding-6; no hot replacement was attempted.
On 2026-12-13 the 385-file profile and shortcut passed Kingston readback.
The other profiles, existing shortcuts, recovery files and Ubuntu default
were preserved. No radio, camera or GPU operation ran during staging.

#### Binding-7 boot, 2026-12-13

After the restart into `lab.cfg`, the running build passed
`./orchard check-lab-boot --require-scan` on 24G720. The second registry
view showed a waiting gate, no controller or port, both color streams
idle and the white-indicator guard idle. AC and the independent en1
route were available. No sensor request was needed. The accessible
Kingston matched the 385-file lab fingerprint and the expected shortcut.
The installed Ubuntu mount was shadowed, so this is **not** another
verification of both recovery volumes. No disk needed to be remounted.

**Live scan:** With the owner present, work saved and the screen
visible, one manual attach left a controller with no firmware or port.
One start transferred 723,540 bytes in 2,762 blocks, no retries. The
firmware and hardware-spec status were successful. The port appeared
as IEEE80211 in the live configuration, still Ethernet in the saved
service. The radio started off. After switching it on once, CoreWLAN
confirmed power and an active service. No network service edits.

The initial cache was empty. After opening the Apple Wi-Fi menu, the
station's first 13 completed batches showed 40 result posts and no
failed batches. A ten-second passive observation started with 21 cached
BSS records, counted five cache notifications on the same interface,
and ended with 21 records (11 on 2.4 GHz, 10 on 5 GHz). During that
interval the driver reported five batches, 18 result posts and five
completion posts. The menu showed seven network rows, **not** 21
distinct networks. The command-line client saw zero names and returned
77 despite the populated cache. No privacy setting was changed.
Bluetooth powered up. The independent en1 route remained in use, and
there was no system `awdl0`. A scan is not a join or a transfer.

#### First lab boot, 2026-12-13

On 24G720 the distinct lab marker, active Intel accelerator, AC, en1
route and binding-5 gate were confirmed. No controller or station port
before the request. Kingston readback and 1,042 recovery files passed.
Both color streams were stopped, full front field selected. The single
attended CAM3 standby request returned OV7251 ID 0x7750 without imaging
or illumination. GP106 A1 enumerated at 02:00.0, 8 GT/s x4, BAR0/1/3
16/256/32 MiB. No mapper, GP106 driver or GPU commands. These results
do not establish an IR stream, Wi-Fi, Apple peer sharing or CUDA.

The one-time binding-5 attach passed on this lab boot. Registry views
agreed on the native controller, both BARs reported indexed resources,
automatic startup was off and the host reported zero events before
firmware start. Intel and the independent en1 route remained active.
This is the first observed successful native attach after the older panic.

The firmware accepted 723,540 bytes in 2,762 blocks with zero retries.
MLAN registration and initialization completed. Bluetooth powered up and
an AirPods output became the default (not a listening test). The station
and port agreed on en5, the OS hardware port was Wi-Fi, and
SystemConfiguration reported IEEE80211. The existing saved service was
still Ethernet. CoreWLAN returned no interface list and Wi-Fi power was
reported off (forced). The Wi-Fi daemon opened the Wi-Fi user client,
found one interface and failed at the driver version request. No network
service was renamed or removed. No association, scan, traffic or AWDL
link was verified. An offered AirDrop action is not a successful transfer.

### Native service check

Run `./orchard wifi` on the desktop without administrator privileges.
It does not start or scan the radio. It distinguishes a waiting controller,
firmware bands, port publication and completed BSD binding. Only a matching,
ready binding is checked against SystemConfiguration and CoreWLAN. A single
Wi-Fi interface, power on and an active service must agree on the same
Marvell port. Driver, port and station registry identities must remain
stable while building and running the local probe. A recycled en number
does not count. No SSIDs, addresses or keychain data are needed.

Compare the live `SystemConfiguration type` with **both** saved fields. The
latter reads only the current set's saved interface records, since
`SCNetworkServiceGetInterface` can return the live type instead. On
binding-5 the Marvell port reported IEEE80211 live and Ethernet saved
(enabled); the independent wired port reported Ethernet for both, and
loopback had no saved service. This difference is diagnostic only.
It does not establish why the Wi-Fi daemon failed the earlier version
query. The probe never edits the service or changes the default route.

On the current binding-12 station, `./orchard wifi --review-service`
used [SCNetworkServiceCreate](https://developer.apple.com/documentation/systemconfiguration/scnetworkservicecreate(_:_:))
in a separate empty preferences session. Apple's generated Wi-Fi record
was `Type=Ethernet, Hardware=AirPort`; the earlier saved service was
`Type=Ethernet, Hardware=Ethernet`. Ethernet as a schema type is normal,
not evidence of failed IEEE80211 registration. Apple's
[interface mapping](https://github.com/apple-oss-distributions/configd/blob/main/SystemConfiguration.fproj/SCNetworkInterface.c#L4296-L4305)
uses the hardware field when resolving an absent interface. A temporary
hardware-only projection and reversal preserved all copied interface
dictionaries and service order, independent USB first. No protocols,
credentials or names are printed. The check refuses the wired port.
No preferences are committed or applied. Recovery profiles retain the
older driver; changing the field alone would not implement AWDL.

During an attended test, `python3 tools/check_wifi_binding.py --seconds 10`
counts specific diagnostics in a bounded live airportd stream. The
observer makes no driver requests and prints only fixed categories and
counts, including the missing scan-done monitor warning. This includes
events from other Wi-Fi hardware, if present.
No events is inconclusive; the observation does not replace the station
identity check, CoreWLAN, or a real interface-bound transfer.

Exit 77 is expected before activation, on the retired build and on
Ethernet-style profiles. Exit 0 confirms local recognition, not
the menu, a scan, association, traffic, AirDrop or a clipboard exchange.
Binding-6 passed on the attended lab boot after power-on. The recorded
old driver was rejected before activation; loopback and the separate
Ethernet interface failed the direct control check.

### Worker shutdown experiment

This is separate from the attach panic. Binding-4 uses ordinary thread calls.
In this [XNU build family](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.c#L1319-L1369),
canceling a pending ordinary call does not also wait for an active invocation.
A worker that was already in MLAN can also enqueue work after a different
worker was canceled. The pinned
[vendor teardown](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_init.c#L1881-L2012)
releases DMA and command storage before freeing its timers.

The [worker patch](../trials/native-drain.patch) uses ONCE thread calls for
the eight workers and MLAN timers. It closes timer admission, drains
running callbacks and then drains workers twice before releasing the
adapter. The first pass waits for work already inside MLAN; the second
clears any work left by those callbacks. It also checks a timer's deadline
and generation so a stale run cannot replace a newer arm. Stop does not
wait for the timer while MLAN may hold locks the timer needs.

```sh
python3 tools/check_native_drain.py /path/to/unchanged/binding-4-build
```

The fixture calls the real scan, timer and unregister host routines with
a simulated scheduler and no hardware. The old host missed all eight
active-plus-pending cases and 36 of 64 callback-enqueue orderings. The
patched host passed all cases and 136 mixed-ownership timers under
ASan/UBSan. Both kernel objects compile; the four additional imported
symbols are present in the pinned 24G720 boot collection. An object is
not a linked or load-tested kext. The regular binding-5 build now runs
the before/after checks and applies this patch before linking. The existing
normal and scan-list builds do not include it.

For a separate link check, run `bash scripts/build_marvell.sh native-drain`.
It runs the comparison before patching a fresh source tree. This variant
disables the operator activation request and identifies as `drain-offline`.
The linked driver matched all 926 imports, nine class sizes and 1,458
virtual slots; all 27 MLAN objects and the executable passed the SIMD check.
It is not a substitute for the manually gated station candidate.
System sleep/wake, device DMA quiescence and Apple controller attach
still require separate validation.

## Historical trial

**Intel macOS 15.7.7 build 24G720 only.** Separate USB test,
not a daily replacement. The control path is built and simulated; the Apple
Wi-Fi menu, actual association and IP traffic on this build are not proven.
Do not take a working network down to try this. This entry replaces the
USB profile's Marvell kext, not the normal connection on the internal disk.

### Historical steps (do not run the original radio)

Save work. Stay with the physical Surface, on AC, with the independent
network adapter connected. The tested recovery medium is a particular
Kingston stick. Do not infer a boot order from its presence.

1. Start the Surface from that stick (Volume Down + Power). At the Kingston
   GRUB menu press **c**, enter `configfile /devices.cfg`, then select macOS.
   GRUB normally defaults to Ubuntu after 30 seconds. The separate OpenCore
   picker is set to five seconds; no new defaults or auto-login.
2. After login, run `python3 tools/surface_orchard.py` and
   `python3 tools/trial_devices.py`. Both are observations only. Expect
   viewer and extension 5, front full, rear idle, IR ID idle and the native
   gate waiting. If a class mismatch is reported, stop before Wi-Fi attach.
   Run `python3 tools/surface_orchard.py --check-cameras` to confirm that
   AVFoundation actually publishes both Surface devices. Require front
   640 x 480 and rear 800 x 600, each BGRA at a fixed advertised 24 fps.
   This does not open a camera. A missing or duplicate device, incorrect
   name, incompatible format or mismatched extension returns 77.
   Older single-camera boots require only front and no rear publication.
3. In Orchard Camera, select **Surface Rear Camera** and Preview. Check the
   physical indicator, motion, orientation, color, frame rate and Stop. Only
   one camera can run at a time. Confirm the light is off before changing
   devices. If an indicator fails or stays lit, stop testing. Do not record
   personal scenes in the repository. See [camera evidence](CAMERA.md#devices-trial).
4. The one-shot infrared request returned the expected ID in standby.
   Do not repeat it for inventory. The first native Wi-Fi attach panicked.
   Do not try the firmware step on the affected boot.

| Explicit action | Expected observation |
| --- | --- |
| `python3 tools/trial_devices.py infrared` | OV7251 ID 0x7750 in standby, both outputs idle. Not an IR image. |
| Native station attach / start | Both blocked on the original profile. |
| `python3 tools/surface_orchard.py --check-airdrop` | Exact Marvell BSD name, SystemConfiguration type, CoreWLAN registration and power, Bluetooth power, system and Marvell AWDL, AppKit eligibility. Exit 77 for missing local prerequisites. |

Use macOS Wi-Fi controls to scan, join a permitted open or WPA2-Personal
CCMP network, and forget it. Do not enter credentials in a shell or diagnostic
log. Check for an address and bind a test download to that specific interface;
do not change the default route to manufacture a pass. Confirm off/on, reconnect,
then sleep and wake separately while attended. A populated menu alone is
insufficient. Unknown builds, a failed request or a black screen are stop
conditions. Do not repeat a firmware request or enable a startup job.

**Rollback:** start the normal internal macOS entry without the USB, or
choose `configfile /normal.cfg` on the same stick. The existing
`configfile /video.cfg` keeps the old radio and dual-camera build. Nothing
in this trial changes internal EFI, Intel display settings, power methods,
firmware defaults, Apple trust settings, the existing radio startup job or
the original recovery entries. The GTX remains off as on normal boot;
[GPU memory qualification](NVIDIA-RESEARCH.md) is separate.

## Hotspot compatibility

**December 26, 2026, plain 24G720.** CoreWLAN reported the Marvell
radio powered and its service active. The port had no active link.
Completed scan batches increased from 19 to 34, with the same one
failure. Selections, submissions and completed associations remained
at 2 each. Two one-minute watches saw no new selection. There is
no identified phone advertisement, rejection code or password failure
from these observations. Separately, [Bluetooth had crashed repeatedly](references/STALLS.md#bluetooth-system-file).
Use the [manual hotspot comparison](DAILY-USE.md#iphone-hotspot) before
assuming that the station received an Instant Hotspot request.

One later menu attempt on the same boot **did** leave an activation
record. After the WiFiAgent tether request, the Bluetooth LE client
failed to connect. About 12.65 seconds after the request, airportd
reported both a failed hotspot activation and a tether failure with
`RPErrorDomain -71143`. The two records were on the same thread about
50 microseconds apart. No new station selection, submission or association
appeared. This particular failure precedes Wi-Fi authentication; it does
not establish the cause of the Bluetooth timeout. The
[observer](../tools/check_continuity.py) matched this interval and
rejects missing, stale or overlapping evidence. Do not diagnose a bad
password from an unrelated CoreWLAN scan timeout.

The [manual client](../hotspot/Station.swift) is independent of the
tether shortcut. Its signed local build found the native station without
changing power or joining. Hidden-window AppKit tests exercised typing
in both fields, refresh, clearing, ambiguous names and error reporting.
These are not a phone association, a DHCP lease or over-the-air tests.

**December 29, Wake, 24G720.** [Orchard Hotspot 9](DAILY-USE.md#iphone-hotspot)
was built twice with matching binaries and installed on the test Mac.
Its read-only `--compatibility` query found 17 cached records. Two
reported both WPA2 Personal and WPA3 transition support. Neither
exposed the advertisement elements. No phone was identified and no
scan or link change was requested. This tests visibility, **not** a
successful phone join or Apple's Bluetooth activation path.

Build 8 excluded transition networks even with a compatible driver.
Build 9 checks both the OS build and loaded radio UUID (Wake or Join).
When elements are present, the [client](../hotspot/Personal.cpp) uses
the same [transition parser](../radio/personal/StationHotspot.inc) as
the station. Truncated or conflicting elements are refusals. When CoreWLAN
returns **nil** instead, both security flags and a usable, non-redacted
access point are required. The app marks that case pending and leaves
the final advertisement check to the driver. A switch requires a fresh
match of name, access point and mode even when the user approved the
previous scan. No new credential storage, automatic retry or WPA3-only
association. See the [selection and switch tests](../tests/hotspot.swift).

The binding-12 advertisement parser expects exactly one RSN key
management suite, PSK. A CCMP network advertising both PSK and SAE
does not match that layout, even when macOS asks to use WPA2. This is
a reproducible limitation, not a determination of the phone's mode.

With the [pinned build inputs](#rebuild), run:

```sh
bash scripts/build_marvell.sh native-hotspot-test
```

This host-only [overlay](../trials/native-hotspot.patch) follows the
recovery patches in a fresh source tree. It accepts the two advertised
suite orders with CCMP, optional (not mandatory) management frame
protection, no PMKID list and no companion WPA element. It preserves
the full advertisement for Apple's extended BSS query. The distinct
Apple request must already allow WPA2-PSK. No SAE request, mixed client
override, WPA1-only selection, automatic retry or open fallback is added.
The actual association command must still contain exactly one WPA2 IE.
There is no change to the shipped driver, station revision or USB pins.

The sanitizer run exercised all 16-bit authentication masks in both
orders, truncated records and altered capabilities. The vendor MLAN
fixture made 16 simulated links and rejected 32 changed confirmations
on channels 6 and 36, including menu history after a partial scan.
It stops before building a kext. This is not firmware interoperability,
an iPhone connection, traffic, or WPA3 support. A future attended trial
needs its own build identity and independent recovery verification.

The [combined guarded station](FUSION.md#guarded-station-with-hotspot-support)
now builds with that same advertisement policy. Its final policy, BSS
and parser headers are verified before and after controller compilation.
The builder checks where each dependency came from and verifies the
linked parser separately from the shared driver marker. The hotspot
option is rejected without guarded peer startup. This does not add
WPA3 to the radio or change a saved Wi-Fi network.

### Reference comparisons

**December 27.** Compared the updated
[Pectin power worker](https://github.com/Cosmo/pectin/blob/76cb1c7f65d5d5f02f570a12bb55920c7e8cdcc1/drivers/wifi/wifi_native_boot.cpp#L400-L423)
and [OnePlus peer handoff](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/8ba1bacd308cd8c9f370867ffa0f331450a854c4/drivers/soc/wifi/Sm8750AirLink/Sm8750AirLinkController.cpp#L430-L457).
Both separate a request from work that may call back into the controller.
These are different chipsets. Do not import their firmware, reset sequence
or radio commands. Two SB2-specific changes are isolated in the
[private rehearsal](FUSION.md#combined-rehearsal):

* The [late listener patch](../trials/peer-late-notice.patch) handles
  the first already-on power request after publication. It can issue
  one optional DriverAvailable notification after 50 ms, before 500 ms,
  on an idle unassociated station. No reset or firmware retry. Close
  the slot before calling out. A scan, join, power-off or shutdown
  cancels it; rejecting this notice does not poison initial startup.
  Both builds passed 12 timing/callback and 11 cancellation cases.
* A [peer output](../radio/peer/PeerEgress.h) could consume its only
  IPv6 copy just before the worker processed a pending TX completion.
  When exactly one coherent descriptor blocks that pass, return the
  existing copy to the queue once. On the next natural turn require
  the expected consumer including rollover, an idle ring and the same
  unexpired binding, policy and time slot. No new wake, extension or
  retransmission. The host fixture resumed 64 copies over two wraps
  and rejected seven stale or blocked cases. Separate sanitizer runs
  covered 512 requeue, retake and shutdown races. This cannot create
  a missing Apple interface or prove that a phone received data.

* [Pectin's join worker](https://github.com/Cosmo/pectin/blob/8faf196ddf4d60434f0ef2403995947db90f4729/drivers/wifi/wifi_native_join_worker.cpp)
  keeps request authentication and the selected beacon distinct. Its
  CYW43455 backend can request SAE. That is not a capability of this
  Marvell path. Keep the client's strict override separate from the AP's
  advertisement and recheck the selected row before releasing the port.
* [OnePlus station](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/99d7077fe9ae0889d7c428395dc91a27b5b6fb83/drivers/soc/wifi/Sm8750Wifi/Sm8750Wifi80211.h)
  tracks the outcome of a join separately from submission. Orchard's
  watch compares fresh selections, submissions, completions, active link
  and IPv4. Do not add a blocking wait inside the Marvell work queue.
* [OnePlus peer activation](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/99d7077fe9ae0889d7c428395dc91a27b5b6fb83/drivers/soc/wifi/Sm8750AirLink/Sm8750AirLinkController.cpp)
  schedules interface creation outside the control request. Its
  [action and data queues](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/99d7077fe9ae0889d7c428395dc91a27b5b6fb83/drivers/soc/wifi/Sm8750Wifi/WifiAwdlBridge.h)
  are separate from service publication. Verify Relay binding and filter
  cleanup independently of Finder visibility. Do not infer an AirDrop
  transfer from either. These are design references, not imported drivers.

## Verify station traffic

After joining an authorized network in Apple's menu:

```sh
./orchard wifi-link
./orchard wifi-link --https  # optional outbound request
```

The first command is local only. It requires a valid, active driver link
on the native Marvell port, a powered IEEE80211 service in station mode,
a current 2.4 or 5 GHz [CoreWLAN channel](https://developer.apple.com/documentation/corewlan/cwinterface/wlanchannel%28%29)
and a usable IPv4 address. The controller, station and port registry IDs
must remain stable. It does not request the network name, credentials,
location, a scan or a join. A missing channel or address is inconclusive
about the cause; for example, a working IPv6-only link cannot pass.
On the powered but disconnected binding-6 boot the controller reported
valid but inactive (1), and the check stopped without a transfer.

The optional HTTPS variant additionally checks the same default IPv4
interface before the local probe, before sending and after the transfer.
These are snapshots, not continuous route monitoring. The HTTPS socket
is bound to Marvell even when Ethernet is the default. For the older
Ethernet-style Marvell driver, the IP-only command remains available:

```sh
python3 tools/surface_orchard.py --test-wifi-https
```

Neither HTTPS test is part of a local-only probe. Each resolves the unique Marvell
controller and port, requires a non-link-local IPv4 address, and requests
[Apple's success page](https://www.apple.com/library/test/success.html).
The [libcurl socket callback](https://curl.se/libcurl/c/CURLOPT_SOCKOPTFUNCTION.html)
sets and reads back Darwin's `IP_BOUND_IF` before each TCP connection. The
request uses TLS verification with no proxy, credentials or redirects.
A pass needs HTTP 200, 1-4096 response bytes, the same local IPv4 address
on exactly one active port, and unchanged registry identities through the
test. No addresses or body are logged. DNS uses the system resolver; this
does not verify DNS over Marvell. A VPN, blocked endpoint, IPv6-only network
or captive portal may prevent a pass. Leave the independent route connected.

On a failed transfer the helper now reports a fixed category, not an
address, certificate, error string or response body. In particular,
distinguish system name resolution, interface binding, TCP, TLS and the
HTTP status check. A positive [connect time](https://curl.se/libcurl/c/CURLINFO_CONNECT_TIME.html)
or [TLS time](https://curl.se/libcurl/c/CURLINFO_APPCONNECT_TIME.html)
is evidence of progress on this fresh request; absence of a timing is
not a diagnosis. No extra network request is made. On 2026-12-14 the
offline socket and ten error cases passed under ASan/UBSan, and the
revised helper returned 200 on the independent USB adapter only.

On the calibration boot the CLI stopped at the unaddressed Marvell port
(77, no request); an explicit **control** run of the C probe on the separate
adapter returned 200. That control is not a Marvell result. Driver changes,
reused interface names and address changes are covered by host tests.
An unconnected loopback socket can test the binding without sending traffic:

```sh
xcrun clang -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined tests/station_https.c -lcurl -o build/test-station
build/test-station
```

## What changed

[Apple's configd](https://github.com/apple-oss-distributions/configd/blob/main/SystemConfiguration.fproj/SCNetworkInterface.c#L1671-L1679)
checks the controller class for an Ethernet-format data port. A service name
or icon cannot supply those methods. This build uses IO80211Controller, an
IO80211InfraProtocol station, a single BSD data port and Skywalk registration.
It retains the hardware-tested MLAN packet path. The dedicated trial service
checks the PCI path, device, subsystem, OS build and nine runtime class sizes.
Only a root request adds the transient ready property for driver matching.
There is no automatic firmware upload, diagnostic MMIO access or second
Orchard scan/join owner in this variant.

The compiler extracts 190 pure method signatures from the pinned open-source
[Sequoia headers](https://github.com/laobamac/itlwm/tree/83c423ec5e9791d4f0a5a42cc97e98133642230a).
Fifteen station methods have explicit handlers; other required slots return
unsupported. Additional controller methods handle identity, country, power
and capabilities. These are private interfaces. Matching imports, class sizes
and method slots cannot establish structure contents, lifetime or ownership.
The normal driver already uses one private thread-call shutdown fence. Do not
widen the kernel bounds on a newer macOS build.

- The scan uses the MLAN regional channel table and the caller's channel
  filter. No six-GHz projection, unsupported country overrides or conversion
  of passive to active scans. Preserve beacon metadata and information
  elements only within the verified firmware buffer and Apple record size.
- Recheck SSID bytes, BSSID, security and band. A local candidate must match
  the newly scanned AP. An open request never falls back from a secure one.
  WEP, mixed WPA, enterprise, mandatory management-frame protection, WPA3,
  hidden names and changing the hardware address are not supported. Never
  silently claim a private address was applied.
- A matching association, protected-port release for WPA2, and a fresh firmware
  beacon RSSI response precede link publication. Cancelled joins drain before
  reuse. Power-off waits for disconnect; an unconfirmed change fails closed.
  No key or list of peer/network identifiers is published in the registry.

## Rebuild

Use the pinned upstream submodules and Xcode as described in the repository.
The header dependency is GPL-2.0. The clean build archives the recorded
headers and license locally; it never runs external driver scripts, copies
an Intel binary into the kext or loads the output.

```sh
git clone --filter=blob:none --sparse https://github.com/laobamac/itlwm.git build/wcl-83c423ec
git -C build/wcl-83c423ec sparse-checkout set include/Airport AirportItlwm/WCL
git -C build/wcl-83c423ec checkout --detach 83c423ec5e9791d4f0a5a42cc97e98133642230a
bash scripts/build_marvell.sh native
# Set WIFI to the kext path printed by this build:
./orchard verify-station "$WIFI"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wl,-reproducible -framework IOKit -framework CoreFoundation radio/attach-native.c -o build/attach-station-v7
python3 -m unittest discover -s tests
```

The following is **historical readback only**. It requires the original
archived `device-video` camera and retired wireless build, not the current
`WIFI` candidate. It cannot recreate or publish `devices.cfg`.

```sh
python3 tools/stage_devices.py "$ARCHIVED_CAM" "$ARCHIVED_WIFI" --check "$KINGSTON" "$INSTALLED_UBUNTU"
```

`--check` verifies the archived profile using the original exact inputs.
Publication with `--usb` is now blocked. Do not substitute the new binary
in the old profile or relax its recorded digest.
The four changed files are the camera executable, Wi-Fi executable and plist,
and the trial's config. Refuse to overwrite any existing entry. Do not
redistribute firmware, EFI directories, provisioning material or camera data.

## Recorded results

The guarded build resolved all 930 imports against this machine's kernel
collections. The [layout check](../tools/native_layout.py) also matched the
nine sizes in the compiled gate to the installed kernel collection's
[OSMetaClass registrations](https://github.com/apple-oss-distributions/xnu/blob/main/libkern/libkern/c%2B%2B/OSMetaClass.h).
The three linked virtual tables (controller 463, station 655, port 340)
matched 1,230 inherited slots by external symbol and 228 local slots by
encoded method signature. Abstract methods use named concrete Wi-Fi
implementations at the corresponding slot for comparison. These checks
read the installed files, not running kernel memory. No Apple code is
loaded, changed or bundled by the checker. A different kernel collection
requires review, even if the OS version is similar. On the recorded Mac:

```sh
python3 tools/verify_native_imports.py "$WIFI"
ORCHARD_NATIVE_BINARY="$WIFI/Contents/MacOS/MarvellW8897Kext" python3 -m unittest discover -s tests -p test_native_layout.py
```

In-memory test doubles for a swapped handler, a wrong size and an inherited
method substitution were rejected. The original driver still passed. This
does not verify in-kernel dispatch, argument contents, return types, or the
data structures shared with Skywalk. Keep the manual runtime gate.

The firmware protocol tests and 27 MLAN object checks passed.
Address and undefined-behavior sanitizers exercised synthetic beacons,
open/WPA2 selection, invalid input, cancellation, power and timeout paths.
The USB readback preserved 4,999 prior SB2 files and 12 root shortcuts;
1,042 recovery files and rollback helpers verified. These are build,
simulation and media checks, **not** a native hardware association.

The native build also runs a [host callback fixture](../tests/native_host.cpp)
under ASan and UBSan. It includes the actual patched Marvell host translation
unit and uses the same kernel and MLAN headers as the driver. The test supplies
its own locks, clock, task queue, beacon storage and synthetic firmware replies.
Unused hardware paths are excluded by the linker. It does not open the card.

The test follows the channel request through scan readback, changes from
WPA2-Personal to an open network on the same simulated adapter, checks
key-buffer clearing, and rejects a changed security type or access point.
It covers both orders of the association event and command completion, a
protected-port delay, a stale signal response across reconnect, disconnection
before command completion, a failed power change, an association timeout
and 14 injected command failures. This checks the host's ordering, not
firmware behavior, parallel execution, or macOS menu integration.

A new build with this fixture and the staged native executable had the
same Mach-O UUID. Comparing the two original binaries showed differences
only in 13 occurrences of their temporary build paths in source and object
names. Their SHA-256 hashes **do differ**. This is a comparison of two
local builds, not a rule for accepting a different file. Keep the original
exact digest for deployment and recovery; do not normalize either file on disk.

## iPhone sharing

### 8897 data write readback

**December 30, 24G720. Private build only, not Near.** Add
`--tx-drain` after `--try-entry`. The installed radio firmware reports
`15.68.19.p21`. On that revision the [Linux driver](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/pcie.c#L1385-L1394)
uses an additional read after advancing the TX pointer because of a
reported interaction with PCIe power saving. Its [read helper](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/pcie.c#L229-L238)
addresses [BAR2](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/pcie.c#L2772),
not PCI configuration space. Support for ASPM is not proof it was
enabled during a stall. This does not establish a cause or a live fix.

The [optional MLAN overlay](../trials/peer-tx-drain.patch) reads
BAR2 offset zero under the existing PCIe lock after a successful data
pointer write on the exact 8897 profile. This includes station and peer
data, not receive replenishment or command processing. A failed read or
all-ones result invalidates only the second-frame receipt. There is no
second write, retry, synthetic completion or early unmap. A rejected
write never reaches this read. No power settings are changed.

Two builds (thread and address/undefined sanitizers) matched, including
1,085 kernel imports and 2,361 virtual methods. The host rings passed
4,096 station/peer transfers, 128 wraps, 64 duplex echo replies and
1,152 peer posts. All 64 bad reads kept the first mapping until normal
completion and blocked the second frame. With usable reads all four
completion timings retained 64/64 second frames each. No physical
readback, negotiated peer clock, AirDrop file or clipboard transfer.

### Translated data with radio metadata

The private `--rx-info` build requires `--rx-quality`. The old
[peer receiver](../radio/peer/PeerIPv6.h) dropped every translated
frame bearing the two extra header flags. NXP handles the additional
[header before the frame](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L694-L717)
and identifies the [FCS success bit](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2008-L2019).
The 8897 path now checks the complete PCIe span and exact extra header
offset for the selected descriptor width before inspecting the flags.
It accepts only FCS success alone, no PLCP error, and local unicast
with the unicast bit or IPv6 multicast without it. Untagged data must
start at one of the two known boundaries. No guessed FCS trailer is
removed from Ethernet. The receiver still checks both length fields
where present, association, authorization, channel and IPv6 addresses.
No station change, new filter, timestamp authority or raw frame path.

On generated [MLAN inputs](../tests/peer_radio_info.inc) with the
extra header, 0/46,752 passed before and 46,752/46,752 after. This
covers 40 through 1,500 bytes of IPv6, two descriptor widths, four
channels, both address classes and plain and RFC1042 envelopes.
Another 132,146 cases failed before address relocation. These are
packet tests, not evidence that the firmware supplies this header,
a peer clock was obtained or either device received a file.

### Peer session gate

The private `--try-session` build extends `--try-publish`. A parked
interface still checked for a live controller every 250 ms, and could
wait on the Wi-Fi gate after publication. The
[worker](../radio/peer/PeerPump.inc) now also tries that gate without
waiting for idle checks, promotion from standby, capability refresh,
management delivery and shutdown. A successful pin check alone cannot
reset the retry budget for a second, busy callback. Keep one pending
management signal; never replay an operation which has entered.

The initial five-second deadline does not become a renewable grant.
Once parked, check the original queue, controller and binding; promotion
still requires a fresh registration. Seven delayed retries can take
127 ms, longer than the 100 ms registration. That case exposed a
second wait during teardown in the [host test](../tests/peer_admission.inc).
Do not give expired work more time. Keep the references for cleanup
and retry only shutdown, with delays capped at 250 ms. A permanently
unavailable gate can still prevent detachment; this is not a timeout on
macOS code executing inside the gate.

On 24G720 the host fixture resumed five delayed turns, interrupted
twenty and tested two busy cleanup turns per case. No duplicate claim,
delivery or termination was observed. The Thread and Address/Undefined
sanitizer builds produced identical private bundles. This does not
diagnose the earlier freeze or demonstrate a peer transfer.

**December 30: cancellation during promotion.** An outstanding
capability getter can own the short state guard after the pump has
taken a pending connection but before the task has recorded its
token. With cancellation latched the [service](../radio/peer/PeerService.inc)
still reported active contention. The [fixture](../tests/peer_admission.inc)
held that exact getter over eight cleanup turns, interrupting after
each of one through eight promotion attempts. All 64 old turns asked
to run again in 1 ms. They now report draining with the original
4, 8, 16, 32, 64, 128, 250, 250 ms cleanup schedule. All eight cases
kept the references until the getter returned, skipped activation
and completed one deferred termination. This does not impose a bound
on the getter itself or prove that this race occurred on Join.

### Peer publication without waiting for a busy gate

The private `--try-publish` build extends `--tx-drain`. **Not in Near
or normal startup.** The [first admission](#first-peer-entry) does not
cover the later calls that validate a staged port, inspect the registered
interface and publish the binding. Those turns could still wait for
the same Wi-Fi queue, including a second acquisition inside binding.

The [owner](../radio/peer/PeerLifecycle.inc) uses the original
[nonblocking gate](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOCommandGate.cpp#L253-L294)
for these turns. The [port](../radio/peer/PeerPort.inc) hands back
a synchronous operation, not a borrowed BSD pointer or a held port lock.
Recheck the controller, three work loops and original deadline inside
the gate. Only a busy gate **before** the requested operation entered
is retryable. Do not replay an attachment, renew an expired grant, or
resume after a different bind step. An initial miss drops the temporary
references. After attachment, retain all five until the worker resumes
or drains. Seven delayed retries are available per stalled step; the
eighth collision closes it. The original overall deadline still applies.

These checks do not bound the work performed by macOS after entry,
an idle parked turn or teardown. They do not establish the cause of
the reported freeze. [Admission](../tests/peer_admission.inc) exercises
eight delayed publications and forty interruptions; [binding](../tests/peer_port.cpp)
checks fourteen busy inner acquisitions, with preparation and finalization
each performed just once per bind.

On 24G720, append `--tx-drain --try-publish` to the private
`--try-entry` build. The Address/Undefined and Thread sanitizer host
suites passed and produced identical kernel bundles (1,085 imports,
2,361 checked methods). No Apple peer, file or paste tested.

### First peer entry

On this Surface, the last durable record before a reported freeze was
the one-time prompt. The operator confirmed clicking Start Once. That
does not identify which kernel operation ran, or prove a lock conflict.

The optional `--try-entry` build extends `--rx-envelope`. It adds an
[IOCommandGate](../radio/peer/PeerEntry.hpp) on the **Wi-Fi** queue,
not on the MLAN or network loop. Only the first admitted turn uses
[`attemptAction`](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IOCommandGate.cpp#L253-L294).
It can refuse an occupied gate without sleeping. Installation and removal
of this passive event source are part of the peer service lifetime, not
part of the button handler. Failed installation leaves the controller
free to register its normal station without a peer worker.

An occupied turn drops the temporary station, controller and three
work-loop references. The pump can try again after 1, 2, 4, 8, 16, 32
and 64 ms. It closes on the eighth collision. The original five-second
deadline is checked before and inside the gate. A token arriving while
standby is pending does not create a second grant. Only a refused
lock **before** callback entry is retryable. Once an attachment may
have started, normal withdrawal is still mandatory. This does not
bound the duration of a callback, subsequent work or device teardown.

The [fixture](../tests/peer_admission.inc) covers the collision limit,
three installation failures and twenty interruptions, including expiry,
termination and cancellation at entry. The [build](../tools/peer_controller.py)
checks the command gate and work-loop implementations against 24G720.
This is not evidence of an Apple peer connection or a file transfer.

### Wrapped peer frames

The optional `--rx-envelope` build extends `--tx-receipt`. It is not
in Send or the normal station. The
[comparison parser](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/include/AWDLCoex/AWDLDataPayload.hpp#L31-L48)
handles an additional eight-byte prefix before the Apple payload.
The [NXP STA receiver](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L512-L550)
already removes that RFC1042 prefix by moving the addresses. But the
peer descriptor check runs **before** that move. With the original
1,530-byte wire limit, wrapped IPv6 lengths 1,493 through 1,500 were
discarded. The move also overwrites the original length field.

The [receiver](../radio/peer/PeerIPv6.h) checks the PCIe allocation,
outer length, exact SNAP prefix and inner length before the move.
Only a single matching envelope gets the extra space. The unwrapped
limit, IPv6 input checks, station path and 1,484-byte peer transmit
limit are unchanged.

With generated descriptors through MLAN, the
[receive test](../tests/peer_ipv6.c) accepted 1,453/1,461 valid wrapped
lengths without the option and 1,461/1,461 with it. Both rejected
1,501. The new path rejected 332 corrupt envelopes or bounds before
relocation, rejected an inconsistent IPv6 length afterwards, and
delivered multicast. This demonstrates a specific host-side loss,
not that an iPad sent these frames, that the radio synchronized, or
that an AirDrop or Universal Clipboard transfer completed.

On 24G720, address/undefined and thread sanitizer host runs produced
identical private station bundles. The link matched 1,084 system imports.
Rebuilding with the option disabled reproduced the Send bundle byte for
byte. No live port or radio was started by these tests.

### Sync demand and early UP

The isolated `--peer-intent` build requires `--tx-overlap`. It changes
two ordering decisions, not the station driver, boot policy or RF grants.

* macOS can reserve a BSD name long before it wants to use the link.
  On an **already joined** station, do not spend the one-shot address
  readbacks or start their 100 ms budget on CREATE. Keep the original
  token parked until a valid typed SET 117 asks to enable sync. The
  [ABI check](../tools/peer_setup.py) verifies the two manager methods and
  all four dispatch sites on 24G720. The sync-state path temporarily
  **disables** 117, sets state 134 and then enables 117. Only the enable
  can schedule work. It still returns not ready; neither a name nor
  demand establishes timing. A rejected call before binding can no
  longer cancel the future output queues. Pre-join CREATE is unchanged.
* [XNU sets UP before calling the driver](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/if.c#L3733-L3754).
  BSD need not retry after a refused flags call. Keep only the request
  serial on a published but not yet admitted port. After a successful
  claim, outside the Wi-Fi gate, recheck the owner, ifnet, address, role,
  flags and serial before completing RUNNING and reconciling memberships.
  A down request supersedes it. Never enable the shared station via the
  [Ethernet superclass](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IOEthernetInterface.cpp#L665-L682).

The host [handoff](../tests/peer_handoff.inc) holds a named port across
64 more worker turns (2.048 simulated seconds), then exercises the Apple
sequence, churn, closure and duplicate requests. The [BSD test](../tests/peer_port.cpp)
completes one early UP and leaves 14 invalid or superseded requests down.
Both sanitizer builds produced executable SHA-256
`32b1ddca0a46171b8f096aeceb53d67ac269cd26c8de727a91866b1a1938308b`.
This is not evidence of a fix for a specific freeze, live peer sync,
AirDrop file delivery or Universal Clipboard.

### Two firmware clocks

The isolated `--peer-latch` build requires [sync demand](#sync-demand-and-early-up).
It connects a previously missing source of timing observations to the
desktop listener. No new user command accepts a timestamp, address,
radio frame or channel. The station's existing GET handler is unchanged.

The [OnePlus bridge](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/drivers/soc/wifi/Sm8750Wifi/WifiAwdlBridge.h#L491-L504) can anchor a clock with a WMI
receive timestamp. That chipset and its host-time fallback are not
evidence for this Marvell. In particular, NXP's [TSFT field](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2005-L2006)
uses a host tick count, separate from the [device timestamp](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2257-L2273).
NXP's [GET_TSF request](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L7072-L7097) chooses the
interface by BSS index. The host code cannot guarantee that firmware
will answer on BSS 1 or that its clock matches the RX descriptor.

For each of two observations the [worker](../radio/peer/PeerLatchWorker.h)
orders four independent firmware reads:

1. Read the joined station's clock, then the unused secondary BSS clock.
2. Admit a qualifying action on the existing home channel. Require an
   independently decoded 64-bit device timestamp with bounded uncertainty.
3. Read the secondary BSS clock again, then the station's clock. Require
   the entire receive interval between the two secondary readings, with
   at most 1 ms between its earliest point and the last secondary edge.
4. Compare each secondary value, including the whole microsecond of
   quantization, with its possible interval from the station pair.
   Recheck the original requests before consuming either measurement.

Each [secondary request](../radio/peer/PeerLatchReply.h) has a distinct
address through teardown. The completion can run under the command lock;
it cannot query the clock, schedule I/O or release storage. Only the
serialized worker advances after the queue drains. A declined request
cannot fall back to the station, a sender time or host arrival time.
The original 100 ms observation limit still applies. No change to
normal Wi-Fi startup, Bluetooth, camera access or the bootloader.

On 24G720 both sanitizer suites produced executable SHA-256
`bdfc85daeb794c560bfb1931faeb8fb8d273584b94abab6dfe222cacd5f8f0c7`.
The [PCIe fixture](../tests/peer_prediction.inc) rejected 25 faulty
transactions and left the simulated station connected with the filter
removed. Two of four synthetic projections passed. This is not evidence
of a shared clock on physical firmware, an active local Apple schedule,
transmission, file delivery or cross-device paste.

### Following an elected peer

Optional [Signal](FUSION.md#signal) build: add `--peer-intent --peer-latch --peer-follow`
to the Carry switches. The first two options cover Apple sync demand
and the paired firmware clocks above. The last connects them to one
local schedule and the existing data path. It does not start a peer
interface at login or change station association.

The [OnePlus implementation](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/drivers/soc/wifi/Sm8750Wifi/WifiAwdlBridge.h#L1517)
keeps a local phase, a useful distinction from accepting a caller's
claim that a window is open. Here the [first qualified action](../radio/peer/PeerFollowClock.h)
from a direct election-v2 root fixes the **next** 16 TU edge in continuous
time. The second must agree to within one TU. It may veto the first
prediction but cannot move it. This build requires adjacent observations
in one extended window, on the joined channel, with independent station
and secondary readings. No retune or substitution of host arrival times.

An [Apple selection](../radio/peer/PeerSetupMethods.inc) can arrive
during the second input callback or just after it. The gate copies
the typed settings, not a pointer to the request. The
[worker](../radio/peer/PeerFollowWorker.h) checks six controls, verifies
two additional firmware reads and wakes for the intersection of the
local and peer windows. Selecting the master (134) does not acknowledge
sync (117). A positive reply needs the current port, probe, registration,
generation and a live published window. Disable cancels the selection.

`OrchardPeerFollow` is diagnostic history only. Its low six bits record,
from least significant to most significant: direct pair, local phase,
Apple selection, control commits, local reads and published window.
The [observer](../tools/check_airdrop.py) checks the tag and reserved
bits. Neither this history nor finding a device in Finder proves data
flow. No peer address, clock reading or packet data in this property.

The [host visit](../tests/peer_prediction.inc) started without a known
peer. Two of four synthetic projections reached an opening, one for
each ordering of the selection. Each successful case checked six control
replies and [64 IPv6 echo exchanges](../tests/peer_dispatch.inc) across
the RX and TX rings, then expired. No hardware transmission. This tests
one short interval, not sustained advertising, AirDrop delivery or
Universal Clipboard. The real Marvell BSS clock, Apple election and
both directions of a transfer still need separate observations.

#### Repeated master selection

The optional private build switch `--peer-repeat` (requires
`--peer-follow`) fixes a case between selecting a master and the MLAN
worker taking that selection. Previously, a second valid SET 134 stopped
the pending worker even when it named the same peer with identical settings.
The [gate](../radio/peer/PeerSetupMethods.inc) now asks the
[radio](../radio/peer/PeerRenew.inc) whether the exact source, mode, channel,
period and slot sequence are still pending in the same registration and time
window. A duplicate does not re-arm the radio, extend the deadline or report
sync enabled. If the worker acquired it or the window expired, the repeat
gets "not ready" without cancelling or reviving it. A changed selection
still retires the old one. This is not a
change to the Signal USB entry or normal startup. It is included in the
optional [Retry profile](FUSION.md#retry).

The [driver fixture](../tests/peer_management.inc) repeats the selection
three times, changes source and timing fields, injects an expired clock
and an intervening worker acquisition. It exercises selection both inside
and after the Apple input callback. It also checks that a different mode on
the same master retires the old plan. The full radio test then uses the
ordinary receive and transmit rings; it does not call an iPad or require one.
The thread and address/undefined-behavior sanitizer runs both passed.
The two 24G720 kext executables matched byte-for-byte
(SHA-256 `5cdda48a8700e361e6e37c6a56a377f26342e3f44c270b6ce8b261da633a75ad`).

For a physical transfer, `./orchard share-test airdrop --round-trip`
distinguishes a service-reported cancellation, connection error, transport
timeout and missing callback. No peer names or error payloads are logged.
A cancellation does not identify which side cancelled. A completed panel
alone never passes the receipt test. No physical file receipt or clipboard
paste has been established by these changes.

The paired test samples the exact bound Marvell peer's BSD byte counters
before and after the chooser and again after the return wait. A changed
station join, replaced peer, missing BSD binding or regressed counter gives
no comparable result. Zero does not rule out radio activity; positive bytes
can be other traffic. Neither changes the file-receipt decision. No peer
addresses, payloads or other interfaces are inspected by the counter reader.

The round-trip command takes the attended device lock before inspection.
It checks the active station, Apple claim and binding, paired registry
objects and Bluetooth controller again after building the temporary
helpers, before opening the chooser. If the driver publishes join totals,
the address-write, submission and successful join counts must also match.
A changed association can reuse the same interface name. A stale check
stops before sharing; it does not retry the peer request. Matching these
local identities is not evidence that another device received a file.

On the December 30 plain boot, `./orchard wifi-link --https --sustain`
returned HTTP 200 through Marvell on all six samples over two minutes
on channel 36, with the same join and the independent default route
unchanged. No verified Marvell AWDL interface. The HCI transport was
connected but Apple's x86_64 `bluetoothd` failed strict signature
verification; no current-boot bus error appeared in the checked reports.
No peer or GPU trial was started. This was not a hotspot test.

#### Direct embedded schedules

The private `--peer-embedded` option requires `--peer-repeat`. It adds
two direct receive formats with the channel list inside the synchronization
record, plus the compact same-channel form. The compact format follows
the timing fields in the
[OnePlus reference](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/8ba1bac/drivers/soc/wifi/Sm8750Wifi/WifiAwdlBridge.h#L1467-L1496):
both wire timestamps, both countdowns and the next counter must agree.
The sender's timestamps describe its schedule; only Marvell receive
timestamps and independent local clock readings can determine arrival.
A repeated counter, relayed election or timestamp narrower than the
local receipt proof cannot consume the follower's second sample.

For the same direct master with a byte-matching schedule that stays on
the station channel, advance the frozen local clock by whole 16-TU
periods. Confirm up to four elapsed slots, including rollover, with that
local clock and the second measured edge. A partial schedule keeps the
original adjacent-slot rule. No change to the 100 ms listening deadline,
the single bounded transmit window, country policy or channel retuning.

The tests cover all 65,536 compact counter values, all 16,384 sub-slot
phases, malformed frames and the existing PCIe receive and Apple
controller handoff. Ten of 12 synthetic controller cases reached the
bounded window. These fixtures do not establish actual Apple election,
AirDrop files in either direction or Universal Clipboard.

#### Repeated timing controls

The separate private option `--peer-control-repeat` requires
`--peer-embedded`. While a direct master selection is pending, a
duplicate SET for synchronization parameters (116), channel list (129),
master channel (132) or presence mode (136) used to retire the follower.
The [gate](../radio/peer/PeerSetupMethods.inc) now uses the same retained
plan comparison as the duplicate master selection. This includes the
existing keep-values representation for timing parameters and the
existing normalization of the active channel-list prefix.

An unchanged request can return success only while the same observation
and worker offer are current. Expiry or acquisition returns NotReady
without clearing the plan. A real period or channel-plan change still
cancels the old offer; an invalid input cannot alter it. No extra ACK,
firmware command, controller gate wait, transmit slot or retention time
is added. The currently published Pulse entry is unchanged.

The controller fixture exercises five repeated inputs at initial
nomination, expiry, simulated acquisition and subsequent valid calls.
It checks the original plan and worker state, then
continues through the receive and transmit queues. This is not a physical
AirDrop receipt or Universal Clipboard result.

On 24G720, both sanitizer runs exercised 12 controller paths with these
repeats and produced the same Marvell executable:
`09057f4ba3d059fb11c0f0e5936e2d1e5490184bd7f32344faeec192ba95a50a`.
The private candidate is not mounted, loaded or selected at boot.

#### Delayed PCIe transmit completion

The private `--tx-receipt-turns` option requires the existing PCIe
TX receipt and yield paths. Previously a second main-loop turn before
a TX interrupt dropped the already copied second frame. The worker
can now keep that same frame through at most three early turns. The
publisher still requires consecutive serials, the exact descriptor
receipt and the same station, policy, revision and deadline. A fourth
pending turn, expired window or changed receipt drops the copy. No
extra wake, firmware request, transmit retry or new availability window.

The [host fixture](../tests/peer_burst.inc) uses the real MLAN main loop
and PCIe interrupt callback. It holds completion across two or three
turns, checks that no second descriptor is posted early, and checks
expiry of the turn budget and corrupted receipts. This fixes a local
queue loss, not the radio's single-window limit, and does not establish
an AirDrop file receipt. Neither Pulse nor the plain boot driver uses
this option.

For the initial revision (6345ff3) on 24G720, ASan/UBSan and TSan each retained 64 delayed frames and
rejected 64 interrupted handoffs. The two linked executables matched
byte-for-byte (SHA-256
`5d7ef098c49d797af1d99892e9188076069a24e30384faf8dd3496da2dd4df0a`).
No new kernel imports. The candidate was not installed, loaded or
published to the recovery drive.

The follow-up revision releases an obsolete software copy before the
publisher opens its reply gate. Previously an ineligible copy could
occupy the only slot until the next egress call, rejecting the next
network-stack output in the meantime. Only the owner of a ready copy
can clear it; a writer, appender or concurrent close still wins. No
hardware descriptor is reclaimed here. The regression fixture submits
new IPv6 output immediately after republication, without an intervening
egress pass, for both unchanged and changed deadlines.

The same experimental option handles an output timestamp taken before
the worker published its current agreement. If the timestamp belongs
to this registration but predates the publication, an unbound output
is rejected without withdrawing the newer agreement. No packet is
retimed or carried forward. Receive, commit and worker checks still
withdraw on backwards time. See [the outbox fixture](../tests/peer_outbox.cpp).

#### Private receipt clients

For the isolated 24G720 build with repeated timing controls and delayed
receipts, run `python3 -B tools/build_receipt_clients.py "$RADIO_BUILD"`
with the radio build directory (not the kext). This checks the linked
image digest and UUID and builds both peer request clients twice.
The shared source catalog includes the new identity for the pre-login
Wi-Fi and Bluetooth helpers, menu and Hotspot 23 app. This private
build does not change the installed copies. The menu
test requires every prior identity plus exactly the new one.

This is not an installer or a boot profile. Do not replace the Pulse
binary by hand: its installed clients do not recognize the new driver.
The host tests do not verify actual startup, association or file delivery.

On the original desktop, retain Pulse as the baseline and compare two
independent builds of the receipt radio with the client directory above:

```sh
python3 -B tools/rehearse_receipt.py "$ASAN_BUILD" "$TSAN_BUILD" "$CLIENT_BUILD"
```

The rehearsal checks the six client pins and both copies of each startup
helper, requires matching radio bundles on distinct files, and validates
the original Pulse personality. Only the radio executable can differ from
Pulse. The 390 shared device files and the GTX status reader stay pinned.
The private output is checked against the installed kernel and OpenCore
diagnostics. There is no publish operation, GRUB shortcut or client
installation here. This is not a CUDA driver or a live AirDrop result.

### Overlapping peer output

Optional private build: add `--tx-overlap` to the Wave build switches.
This is the radio for the optional [Carry USB trial](FUSION.md#carry);
it is not in Wave or normal startup. The prior driver allowed the worker
to send the first frame while the network stack copied the second, but
then discarded that second frame even if the first had a valid TX receipt.
The worker can now reserve that one unfinished copy. It never reads the
producer's scratch bytes, waits for the producer, or requeues the first
frame. The producer must find the original grant still valid and the first
post acknowledged by the driver. This is not a receipt from the iPad.

The [regression test](../tests/peer_overlap.inc) runs the actual output
callback, MLAN worker and PCIe ring logic with a host-backed device.
The earlier build retained 0/64 second frames with completion pending
and 0/64 with completion during the copy. The workaround retained 64/64
in each case. A further 64 fault injections produced no duplicate first
frame. Address/undefined-behavior and thread sanitizer runs gave the
same results and byte-identical private kext bundles (driver executable
SHA-256: `fe9cd0bbf9c57d1f3af1f67857fd4db917a889c1cc275d7473977eec7619189c`).
No peer clock has been established by this test, and no file or
clipboard item has been transferred over the air.

### Matched TX completion

The [Send build](FUSION.md#send) adds `--tx-receipt` to `--burst`.
The station's MLAN main worker and PCIe TX completion run separately.
The previous dispatch test covered completion **between** publication
and the next main call. Other orders can drop the second frame even
when the remote, home slot, policy and all six published answers match.
These are reproducible host driver losses, not a trace of the owner's
failed iPad transfer or an explanation for the Join freeze.

| Injected order on the host | Burst | Send |
| --- | ---: | ---: |
| Main worker sees the first frame still pending | 0/64 | 64/64 |
| First completion precedes publication | 0/64 | 64/64 |
| Worker runs between consumer advance and pending-count update | 0/64 | 64/64 |
| Completion during one allowed deferral | Not applicable | 64/64 |
| First packet visible to worker during second mbuf copy | 0/64 | 64/64 |

The first four rows count second packets submitted in order. The
[last row](../tests/peer_gate.cpp) counts **first** packets only. A
producer now keeps the second copy outside the ready slot until
`mbuf_copydata` returns. If a worker already took the first, the
append fails. The producer cannot attach a delayed copy to a new first
packet. No kernel-stack frame buffer, third queue slot or new wake.

The [PCIe patch](../trials/peer-tx-receipt.patch) records a nonzero
generation after the doorbell write succeeds. Only TX completion
reads that generation from the first packet, after DMA unmap and
before freeing the allocation. The [publisher](../radio/peer/PeerPublish.h)
and [worker](../radio/peer/PeerEgress.h) check [scalar state](../radio/peer/PeerTxReceipt.h)
under the existing PCIe lock. A consumer advance alone never proves
completion. The second packet needs a matching receipt, exactly one
slot retired and an empty ring. One early main turn may defer once
under the original deadline. No timer, spin or second deferral.

The [fixture](../tests/peer_burst.inc) drives the MLAN interrupt
callback, checks returned buffer ownership, and refuses 64 interrupted
second packets. The dispatch run covers 1,088 submissions and 34
wraps. The PCIe device and DMA backend are synthetic. No radio
delivery, TCP session, AirDrop transfer or cross-device paste was
measured. On a plain station, `./orchard wifi-link --https` still
checks traffic but no longer suggests channels for a missing peer
driver. The attended USB path retains its own stable-channel check.

### Bounded second-frame handoff

The [dispatch fixture](../tests/peer_dispatch.inc) shows a second loss
even after Reply. Submit two distinct IPv6 frames before the first
MLAN turn. Reply rejected 128 of 128 second frames at the port. This
is separate from the problem of responding during input delivery.

The opt-in `--burst` build requires `--reply`. The
[outbox](../radio/peer/PeerOutbox.h) stores at most one additional
Ethernet frame in the same agreement, never an mbuf. A failed second
copy preserves the first. Duplicates, a third packet and a new append
after a deferral are refused. No new timer, station wake, priority,
channel or extension of the deadline. Applications still need to
handle backpressure and packet loss.

The [MLAN worker](../radio/peer/PeerEgress.h) retains at most one
following frame. It requires the original sequence, slot, in-flight
software buffer identity and a successful post-DMA check. The next
[publication](../radio/peer/PeerPublish.h) must show that same buffer
in the one pending 8897 slot, an exact one-step producer advance and
the same six answers and grant. Actual transmission still needs the
expected consumer advance, an empty ring and an idle station. The
integer buffer cookie is never dereferenced or printed.

On the host, [128/128 pairs](../tests/peer_burst.inc) reached mock
hardware in order, with complete byte comparison, including four
first-frame ring wraps. The dispatch suite exercised 42 refusals with
a second frame queued. The [outbox test](../tests/peer_outbox.cpp)
also exercised 12 rejected appends and 384 concurrent closes. These
are not measurements of a live radio, a TCP session or a file transfer.
Retain the build script's LTO for the sanitizer fixtures: a non-LTO
diagnostic link placed a mismatched sanitizer prefix before
`wlan_pcie_host_to_card`, despite matching type tags in the LLVM
input. No function-type or other sanitizer needs to be disabled.

### Reply: peer traffic in both directions

This USB candidate adds two fixes on top of Flow. Discovery alone is
not a transfer. Neither fix has been confirmed on an iPad or iPhone.

* [Receive](../radio/peer/PeerInput.inc): Apple can process input and
  request output before the input call returns
  ([IONetworkInterface](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L848-L931),
  [XNU](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/dlil.c#L1916-L2047)).
  Holding the port turn across that call lost every immediate reply
  in the host test. A separate delivery guard pins the port while
  releasing the turn before handoff. A concurrent quiesce refuses;
  final detach closes admission and waits for the active delivery.
* [Transmit](../radio/peer/PeerPublish.h): calling egress twice in
  isolation hid a drop. A complete MLAN main loop withdraws and
  republishes the window between calls, invalidating the queued frame.
  One pending completion can now follow one consecutive publication
  only when the epoch, revision, peer, addresses, channel, timing,
  deadline and all six normalized answers still agree. No extra
  window, retry budget or authorization is granted.

The [port fixture](../tests/peer_port.cpp) went from 0/64 to 64/64
immediate replies (32 synchronous, 32 concurrent). All 64 detach races
waited for delivery. The [full-pass fixture](../tests/peer_dispatch.inc)
went from 64/64 lost to 64/64 resumed, with 22 invalid continuations
refused. Both instrumented runs (ThreadSanitizer and Address/Undefined
Behavior sanitizers) produced the same linked driver. These are host
fixtures, not radio throughput, Apple service or screen stability tests.

The [duplex test](../tests/peer_duplex.inc) combines those paths. A simulated
Apple input handler answers 64 synthetic IPv6 echo requests before returning.
The actual MLAN receive, transmit and completion code shares the 8897 ring
registers. The test checks every reply byte, DMA ownership and both index
wraps. It does not send a ping over the air or test an Apple peer.

### Flow peer registration

**USB only, 24G720.** After the [Join stall](references/STALLS.md#join-desktop),
the launcher will not repeat that start on Join. The last durable
event was a prompt, not a kernel trace. The owner saw the stall after
confirming. Neither the last executed instruction nor a link between
the peer attempt and a later display blackout is known.

The [Flow port](../radio/peer/PeerPort.inc) addresses two problems:

1. [IONetworkStack](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkStack.cpp#L713-L768)
   calls the interface attachment before marking it registered.
   [XNU link-address changes](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/kpi_interface.c#L2273-L2324)
   can invoke other networking code. The previous path changed the
   address on a registered interface while holding the port turn.
   Flow captures the station identity first, then changes only the
   new down child during attachment, outside both the port mutex and
   Wi-Fi gate. The original five-second budget is not restarted.
   Registration validates the result; it never rewrites the address.
   A new or stale station, foreign address, disabled port, changed
   index or timeout cannot pass publication simply because attach
   returned success.
2. [Receive and transmit limits](../radio/peer/PeerSizes.h) are
   distinct. Peers can send 1,500 IPv6 bytes plus Ethernet (14) and
   encapsulation (16). Applying the 1,484-byte **outbound** restriction
   to inbound data dropped valid large packets. Flow allows up to
   1,530 bytes on that receive path, checking inner and outer lengths.
   No larger transmit, DMA allocation or advertised MTU. A similar
   [observation on different hardware](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwmAWDLInterface.cpp#L49-L59)
   is not evidence of Marvell firmware behavior.

The callback harness went from 2/2 blocked port turns and 2/2 late
address writes to zero of each. It rejected 17 interrupted or
ineligible cases and six stale or rewritten addresses. Host receive
tests accept the 1,484 through 1,500 range and reject 1,501 or
inconsistent lengths. Two independent driver builds matched. These
are regression tests, not a real Apple peer session.

The Flow requester checks full synchronization of the confirmation,
submission and acceptance records on disk. A failed flush before
submission blocks the request. A missing acceptance record never
authorizes replay. These events concern the request, **not a file**.
Only count AirDrop after checking a returned file and a transfer
initiated from the other device. Universal Clipboard needs a separate
paste check; an icon, activity indication or BLE offer is insufficient.
See [Flow](FUSION.md#flow) for boot and rollback boundaries.

### Association evidence

**December 29, Wake, 24G720.** CoreWLAN showed an active 5 GHz station
on channel 44. Bound HTTPS still worked after the attended Apple peer
request. Handoff advertised locally and had listeners. Apple peer setup
reported a missing capability; the driver recorded handoff **10** without
an AWDL interface. This was a station publication refusal before a peer
link, not a failed internet test or evidence of a bad hotspot password.

[Join](FUSION.md#join) changes that prerequisite, not Apple's sharing
services. The previous code inferred the first connection by counting
association changes from startup. A radio notification can also advance
that count. The [MLAN record](../radio/peer/PeerJoin.h) now tracks the
association response and primary channel. The corresponding
[host event](../trials/peer-join-host.patch) records the generation only
after a successful BSSID match under the connection lock. Recheck the
association, both port epochs, supported primary, generation and one-use
slot at publication and before reserving it. A channel change, a missing
event or another successful response without an intervening disconnect
cannot stand in for the first connection. No network name or BSSID is
retained in the record.

The [handoff report](../tools/check_airdrop.py) separates probe or
startup state (11-14), association response (15), link generation (16),
channel (17), missing matching event (18) and a concurrent change (19).
After a refusal read the result only, never grant again on the same boot.
The [event tests](../tests/peer_first_home.inc) accepted six exact pairs
and rejected 72 conflicting sequences before the first GET. Two builds
matched and retained all 1,084 kernel imports. These checks cannot confirm
Apple peer registration, packet delivery, file transfer or a remote paste.

### Apple peer service

The previous daily radio reported Ethernet. CoreWLAN on the native station
now recognizes the Marvell Wi-Fi interface but `awdl0` is still absent.
AppKit offered AirDrop for a stock file anyway:
a Share action is not evidence of transport. [Apple's design](https://support.apple.com/en-ie/guide/security-pdf/sec2261183f4/web)
uses Bluetooth discovery and peer-to-peer Wi-Fi. This station-only build
does not advertise AWDL. Do not fabricate a peer interface, disable signing
checks or treat working AirPods as evidence of AirDrop. See the
[two-direction transfer test](HARDWARE-TRIAL.md#airdrop-acceptance).

`./orchard airdrop` requires link-local IPv6 on the peer interface
**and** one recognized peer service under the native Marvell controller.
Compare the registry identities of the station, port and peer, not just
the interface names. Repeat the built-in Bluetooth HCI transport and USB
power checks around a successful local check. Reusing a name after a
restart is not sufficient. No paired-device names or addresses are
printed. Exit 0 means local prerequisites only, not BLE advertising or a
successful transfer. On a recognized isolated GTX boot the command stops
at exit 77 with a profile-specific explanation, without starting a radio.

### Marvell peer timing

[NXP lists concurrent station and Wi-Fi Direct operation](https://www.nxp.com/docs/en/fact-sheet/88W8897-FACT-SHEET.pdf)
for 88W8897. That is not [Apple peer Wi-Fi](https://developer.apple.com/documentation/technotes/tn3111-ios-wifi-api-overview).
An [Intel AX210 implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/main/docs/porting-to-other-wifi-chips.md)
identifies the additional timing and hardware-address requirements. Its
chip-specific control path and reported transfer rates do not apply here.
Our MLAN host registers one STA at index 0 with Ethernet II framing. No peer
MAC address has been verified on this firmware while associated to an AP.

NXP's [remain period is in whole milliseconds](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_ioctl.h#L1569-L1581).
The [command reply](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L7682-L7709)
reports status and channel parameters, not a measured start time. An
[expiry event](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_event.c#L1348-L1371)
does not confirm that the AP is reachable again.

[PeerWindow.hpp](../radio/native/PeerWindow.hpp) is an **offline**,
single-radio timing component, not an AWDL transport. It budgets a 16 TU
window against an earlier AP deadline, reserves both transition bounds,
rounds the remaining dwell down and rejects passive or disabled channels.
An acknowledged request is never enough to enter active state. A fresh
arrival at the requested channel and a confirmed return to the AP are
required. The [sanitizer fixture](../tests/native_wifi.cpp) covered 32,768
time offsets/deadlines plus stale tokens, missed arrivals, cancellation,
regulatory restrictions and time overflow. Bounds in the test are synthetic,
not hardware measurements. The USB binary has no peer callbacks, channel
switching, peer traffic or BLE changes. Keep them off until the actual
firmware can satisfy the address, timing and station-isolation requirements.

### Peer interface isolation experiment

This is **not part of devices.cfg**. The [offline checker](../tools/check_peer_build.py)
compares the Sequoia peer declarations in a pinned
[GPL-2.0 source tree](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/tree/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/include/Airport/macOS15)
with this machine's 24G720 collection. Clang matched all 63 added method
names and encoded argument types, and the concrete family has a separate
address slot. This does not establish the layouts of the pointed-to records,
the return types, or the lifetime of a peer interface. No peer class is
instantiated, no borrowed Intel binary is loaded, and no capabilities are
advertised.

The stock [MLAN receive dispatcher](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_txrx.c#L67-L99)
can fall back to any interface if the firmware label is unmatched.
The [experimental PCIe patch](../trials/peer-rx.patch) instead completes a
rejected buffer exactly once. The host rejects non-station traffic on the
Ethernet path. Five link events require a matching firmware interface, and
the host will not authorize, connect or disconnect the station from a
second interface's notification. Common adapter work still runs.

The [MAC reply check](../radio/peer/PeerAddress.h) binds the normalized
response to the exact in-flight interface, PCIe buffers, IOCTL and original
16-bit command tag, including the BSS type and number. A later global
sequence counter is not a substitute. An internal GET without an IOCTL is
permitted only for the [secondary interface's initialization](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_cmd.c#L4371-L4380).
SET is built from the pending request without modifying the active address.
The [original caller](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_ioctl.c#L672-L683)
writes the cache before sending. The patch instead requires the sent,
pending and acknowledged unicast addresses to agree before a cache update.
This cannot resolve a delayed identical reply across a full counter wrap
or prove that two distinct addresses are active. No command reaches the
card, no interface is created and the installed radio is unchanged.
Concurrent addressing, channel timing and a real peer data path remain
unqualified. See the [dual startup check](#dual-interface-startup)
for the limited coverage of initialization commands.

On this Intel Mac start with the native build's printed source directory
as `NATIVE_SOURCE`. Use binding-12 for the full host link; the historical
binding-7 and binding-11 checks omit that step. Each has a separate
source digest. The checker pins the host and critical inputs
and checks a combined digest of all 27 MLAN sources and headers. It patches only copies
in a temporary folder and does not sign or produce a kext.

```sh
git clone --sparse --filter=blob:none --no-checkout https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh.git build/peer-35299f91
git -C build/peer-35299f91 sparse-checkout set --no-cone /LICENSE /driver/AirportItlwm/LICENSE /driver/AirportItlwm/include/Airport/macOS15/IO80211AWDLProtocol.h /driver/AirportItlwm/include/Airport/macOS15/IO80211VirtualInterface.h
git -C build/peer-35299f91 checkout --detach 35299f918fd70b8e95880bdcf2995dc48642a38e
DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer python3 tools/check_peer_build.py "$NATIVE_SOURCE" build/peer-35299f91
```

The 27 C units and C++ host passed a syntax comparison (606 diagnostic
instances in the station tree, 605 in the experiment, no new warnings).
The [ASan/UBSan fixture](../tests/peer_rx.c) linked the actual C receive
and event handlers, MAC IOCTL entry, builder and reply handler with
simulated callbacks. The test build uses LLVM link-time optimization
instead of Mach-O dead stripping to preserve the UBSan type prefixes.
It passed 131,072 packet
identities, four invalid bindings, 20,480 link-event combinations and a
shared wake event. All 131,072 address reply tags across two interfaces
were checked, plus startup, failed submission, SET echo, cancellation, stale ownership,
truncated buffers and invalid addresses. No traffic was sent or received
over the air.

**Binding-11 offline rerun (2026-12-14):** Reuse the existing station
address checks instead of applying them twice. Require identical shared
headers. The two-interface copy uses the [original TX owner](../radio/peer/PeerCompletion.hpp)
to account for a completion, even when its mutable label changes.
All 1,536 ownership cases passed, including 768 peer callbacks outside
the station counters. Both patch sets applied to their pinned sources.
The complete binding-11 run passed with 608 baseline vs 607 experimental
diagnostics and no new warnings. The simulated receive ring passed 3,072
peer and 1,024 station frames and rejected 17 changed conditions. This
code is not in the USB driver. No AWDL interface or AirDrop transfer was
observed by these tests.

**Binding-12 offline rerun (2026-12-14):** The host, association unit
and full tree have separate pins for this revision. A binding-11/12
mixture is not accepted. Both peer interface classes had size 0x120 in
the 24G720 collection. Five [typed setters](../radio/peer/PeerSetters.hpp)
compiled against the reviewed peer declaration. The [runtime fixture](../tests/peer_protocol.cpp)
used synthetic envelopes only. The owner must independently verify the
request kind, pointer and length before copying; a typed pointer alone
is insufficient. The Marvell test accepted all five records after
overwriting the input, rejected 140 mismatched envelopes and 15 stale
port/association updates, and retained no old airtime grant on rejection.
All 27 units, 3,072 simulated peer receives and 1,024 station receives
passed the full run (608 baseline diagnostics, 607 experimental; none new).
The test class is abstract against IOKit: no live caller, verified
envelope owner, dual firmware configuration, peer registration or
over-the-air delivery is provided by this check. No change to the USB.

### Dual interface startup

**Host experiment, not in any boot profile.** The normal and lab radio
register one station. In the temporary source copy the [profile](../radio/peer/PeerProfile.h)
changes only the table returned at [hardware-spec completion](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_init.c#L2179-L2220).
As in [NXP's role table](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.c#L2239-L2288),
the two physical BSS slots are station and Wi-Fi Direct, both numbered
zero **within their own type**. Both use Ethernet II framing in MLAN.
The WLAN band bits are a prerequisite, not evidence for two active
addresses. The Wi-Fi Direct firmware label is not an Apple interface.

The [setup patch](../trials/peer-profile.patch) checks the return from
secondary lock initialization and the list locks before either port goes
live. During [initialization](../trials/peer-startup.patch), an unexpected
reply to the first port's MAC control must not end initialization for
the second. Validate the transport lengths, command, role, generation and
original tag [before dispatch](../radio/peer/PeerStartup.h). On a rejected
reply, cancel queued commands, release initialized ports in reverse order
and report failure. This requires the serialized worker to own the returned
response. It is **not** a timeout or in-flight DMA recovery procedure.

The [fixture](../tests/peer_profile.c) starts with the station allocated
and a simulated hardware-spec reply. It runs the vendor allocator, port
setup, command builders and response dispatch. Its transport, locks,
timers and firmware responses are host substitutes. The test configuration
queued 17 commands, including two rate queries. The secondary MAC read
completes initialization, not the subsequent rate query. A duplicate
address kept the peer data gate closed. A distinct synthetic address
passed the address check without changing the station address. Neither
case sent a data frame. Checks covered 3,072 single-bit input table
changes, 34 capability words, 24 lock and three allocation failures, and
450 rejected command responses or ownership changes. No power-up, BLE,
Apple Wi-Fi registration, AWDL frames, AirDrop or clipboard exchange.

#### Secondary address setup

**2026-12-15, binding-12 host fixture only.** This is not an AirDrop
implementation or an upgrade to the running station. The [host
patch](../trials/peer-secondary.patch) delays network publication until
the [address worker](../radio/peer/PeerSecondary.h) observes the
station and the second port, before either is associated. The 17
commands above are not the whole initialization: the [vendor completion
callback](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_init.c#L2121-L2149)
adds a station WMM update. The worker waits for both the final rate
query and that update to drain, including the PCIe response buffer.

The first two commands read the station and secondary addresses. If
distinct, read the station again. If identical, submit **one** write to
the secondary port, read it back, then recheck the station. The local
bit and byte-four discriminator follow the [physical and virtual Wi-Fi
Direct conventions](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.c#L9476-L9529).
Using the virtual discriminator on an already-local duplicate is a
test hypothesis, not observed firmware behavior. No caller supplies an
address. An uncertain response, changed controller, port, address or
association, or expiration of the 100 ms budget from arming vetoes
publication. No retry, fallback write or change to the station address.

The [initialization fixture](../tests/peer_profile.c) ran both address
paths using the ports allocated by MLAN. The [PCIe fixture](../tests/peer_secondary.inc)
ran 962 simulated commands with 160 secondary-only writes, six accepted
sequences and 338 refusals. The serialized worker stopped eight changed
starts before transmission, then processed another 281 commands, with
two ready notifications and 104 refusals. The card and callbacks are
simulated. Neither test publishes an Apple peer port, contacts a phone
or proves simultaneous reception on two hardware addresses.

#### Independent address readback

The [readback owner](../radio/peer/PeerIdentity.h) requests a station,
peer and second station MAC read after the simulated link is up. It
uses three separate, nonmoving request buffers. The command callback
only records completion: the next request waits for the worker to drain
the PCIe response. A normal GET cannot replace a previously valid
cached address. The separate internal initialization GET can still
discover the Wi-Fi Direct address. This matters because the [NXP
handler](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L10688-L10714)
normally writes the address back into the interface.

The [host test](../tests/peer_identity.inc) exercised 174 GETs through
the MLAN command and PCIe paths with a simulated card, in direct and
main-loop dispatch. Six matching triples passed. All 78 altered,
late, cancelled or invalidated attempts failed without changing either
cached address. The 100 ms budget is a test limit, not a measurement.
The owner must discard the observation on sleep or teardown and keep
the storage until the queued request returns. A successful readback is
not authorization to transmit and does not show that the firmware
receives or acknowledges unicast on both addresses. No MAC address
was changed and no peer was published on the Surface.

#### Command ownership on the host

The [experimental host patch](../trials/peer-mailbox.patch) embeds the
fixed [reply slots](../radio/peer/PeerMailbox.h) in the controller context
before registering MLAN. It recognizes the three request addresses, not
an address supplied in a reply or a caller-supplied token. Other commands
still go to their original owner. A reply claims the current slot once.
Cancellation prevents use of a result but does not make the buffer free.
Only the serialized worker may advance, after both the callback and the
transport have finished. All callbacks must drain before freeing the context.

In a separate run through the linked MLAN fixture, 210 additional MAC
GETs produced six accepted triples and 96 rejected attempts. Cases include
an incorrect adapter, a different slot, cancellation on either side of the
callback and a response buffer still held by PCIe. The C++ host compiled;
the simulated card exercised the C completion and worker code, not an
interrupt on this Mac. The experiment is compile-time gated and has no
connection to the installed driver. No AWDL port, identity or channel
schedule was supplied to macOS.

#### Main worker address sequence

**2026-12-15: linked host experiment, no change to the installed station.**
The [worker patch](../trials/peer-worker.patch) starts a single,
nonmoving observation only when the host publishes an authorized
station. A change of association, host shutdown or disconnection
invalidates the attempt. The [queue owner](../radio/peer/PeerWorker.h)
checks both port generations, the connection and a 100 ms test bound.
It runs at the end of MLAN's main processing loop before releasing the
processing token, outside the command and main spin locks. Only a new
pending submission restarts the loop. An outstanding callback or held
PCIe response buffer must leave the worker free to exit. No background
polling, channel change, address assignment or peer data permission in
this post-association sequence. The earlier [startup step](#secondary-address-setup)
is separate.

The [fixture](../tests/peer_identity.inc) exercises that MLAN loop with
one initial kick, then simulated PCIe response interrupts. Five blocked
attempts failed before any submission. Another 93 simulated GETs yielded
three complete triples and 42 rejected attempts across all three
positions. All buffers drained. The C++ host compiled, and the C loop,
interrupt dispatch and command callbacks ran on synthetic hardware.
No physical concurrent-address readback or Apple peer transfer yet.
The existing single-station driver does not contain these test hooks.

#### Controller link check

For binding-12 the [checker](../tools/check_peer_build.py) also pins
the controller, its headers and all the included station files. The
binding-13 power experiment shares the same main host source and MLAN
tree but must not pass this check. A real candidate directory for that
revision was rejected before patching.

In a temporary directory, compile eight C++ and 27 C translation units
with the station kernel flags. Omit the firmware and module entry point.
Link only a relocatable object (`ld -r`). Check that the host references
the three observation and two startup callbacks, MLAN resolves all five
and the result has the
exact 930 imports of the pinned station binary plus just the deliberately
absent firmware image. No driver bundle is built, signed or loaded.
This checks the C/C++ boundary and symbol dependencies. It cannot test
card concurrency, interrupt timing or macOS peer-interface registration.

#### Address observation handoff

The [worker](../radio/peer/PeerWorker.h) now rechecks both port
generations, the association, all three completions, the original owner,
command drain and cancellation after the final response. The final clock
sample must be at least as new as the worker's observation and strictly
less than 100 ms from the **original arm**, not from the first GET.
Release/acquire publication makes the terminal result visible to the host.
The reader compares the pinned identity and generation token without
dereferencing the adapter or exposing an address. A cancellation or a
changed token vetoes a previously successful result.

The [temporary status patch](../trials/peer-history.patch) records
`OrchardPeerAddressHistory` only on status refresh: 0 not observed,
1 matched, 2 rejected. It also checks host association, publication and
shutdown. This is a historical observation, not a lease, a new interface,
an assurance that both addresses receive traffic or an AirDrop result.
It is **not present** in the installed binding-12 station.

On 2026-12-15 the sanitized worker test ran 93 synthetic address reads,
three matched triples and 42 failed attempts. It checked all 45 histories,
early queries, changed adapters, stale sessions and all three withdrawal
and final-time boundaries. The eight C++ and 27 C units linked with the
same 930 station imports and the single unlinked firmware image. Nothing
was loaded. The next physical evidence required is independent address
readback on a separately qualified dual-port build, not a phone transfer
against the current single station.

#### First-association continuity

The earlier startup and post-join tests could agree with two different
pairs of addresses. The [startup worker](../radio/peer/PeerSecondary.h)
now publishes its immutable successful result only after the last
response drains. The [post-join worker](../radio/peer/PeerWorker.h)
requires the same adapter and host, both port lifetimes, exactly the
first association after startup and the original verified station and
secondary addresses. It checks again before each GET and after the
third return. A cancellation invalidates the history. The join itself
does not have to fit within either 100 ms command window. No MAC address
is included in the public status.

The [simulated join](../tests/peer_secondary.inc) keeps the same live
startup allocation, waits 500 ms on the fixture clock and advances the
connection generation. Both shared and distinct initial addresses reach
the real command queues. The [post-join test](../tests/peer_identity.inc)
refused 13 starts before sending a read. The remaining 93 simulated GETs
gave three complete triples and 42 rejected attempts. Neither receiving
peer data nor transferring an AirDrop file is established by this check.

The experimental host also reports `OrchardPeerFirmwareBit15`: 0 unknown,
1 clear, 2 set. This uses the already returned capability word, not an
extra firmware command. Missing, masked or cancelled evidence is unknown.
Linux [defines this firmware bit](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/fw.h#L225)
but also [requires driver enablement](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/cfg80211.c#L4478-L4482)
before offering [two-channel operation](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/cfg80211.c#L47-L54).
Do not infer support from the station bands, enable a second channel
from a bit, or equate Wi-Fi Direct with Apple's peer transport.

#### Dual-channel policy

**Physical Auto, 2026-12-20.** Two reads on the associated 5 GHz
station reported 2 (capability set), distinct addresses after startup
readback and no peer capability offer. CoreWLAN reported channel 36,
outside this driver's same-channel experiment (6, 44 or 149). The
Bluetooth controller was powered. Finder discovery in one direction
does not establish a second channel, a peer interface or an AirDrop
transfer. `./orchard airdrop` now reports the firmware flag separately.
The active policy is still **unknown** on Auto.

[Sync](FUSION.md#sync) is a separate build with a single manual observation.
Linux has an independently selected
[policy SET](https://github.com/torvalds/linux/blob/v6.12/drivers/net/wireless/marvell/mwifiex/sta_cmd.c#L2199-L2206).
This experiment does **not** use it. It runs NXP's
[policy GET](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L5977-L6014)
on the existing station, not a user-provided channel or firmware buffer.
The privileged [pump](../radio/peer/PeerPolicyPump.inc) accepts a single
boolean and passes a timestamp to a normal worker turn. No wake, poll
timer, boot request or dependency on a completed GPU experiment.

The [worker](../radio/peer/PeerPolicyWorker.h) skips home discovery
channels and active or renewed peer probes. It requires the verified
startup pair, an awake authorized station, drained commands, the same
radio and no scan or active visit. The request expires in three seconds;
the response and drain must fit within 250 ms of dispatch. A matching
tag, station, access point, channel, port epochs, association, byte
count and a [validated firmware value](../radio/peer/PeerPolicy.h) are
required. The registry keeps no addresses or times. History 4 means no
confirmed result; 5 and 6 mean policy off and on **when sampled**. No
result enables an action filter, changes a channel or makes an Apple
peer interface available.

The pinned queue tests include both startup address paths, 20 preflight
stops, four valid GETs and 32 refused or interrupted replies. A separate
test covers all 65,536 encoded policy values. The owner test includes
64 simultaneous requests and drains. ASan/UBSan and TSan runs produced
the same private driver with 1,082 resolved imports. The physical
preflight on Auto saw one controller and one pump and returned 77
without an IORegistry write. No live command or radio timing measurement
has yet been made on Sync.

#### Channel assignment and receive time

**Private build only.** Adding `--observe-map` to the independent
`--observe-policy` build enables three observations. This is not in Auto,
Plus or Sync. There is no radio command at boot. The Sync helper does
not admit this binary. `./orchard airdrop` requires the exact observer,
one matched station and two consistent reads. No observation is an
input to the peer scheduler.

1. The [channel map reader](../radio/peer/PeerChannelMap.h) observes
   [NXP's multi-channel event](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L6348-L6450)
   on the ordinary PCIe event path before dispatch strips the BSS fields.
   It requires the declared extent, a matching association and both port
   generations, two different groups and a unique station and peer.
   `OrchardPeerMapHistory` accumulates observations, not the current
   assignment: stopped (1), split (2), split with the peer on 6, 44 or
   149 at 20 MHz (4), unrecognized (8), or stale (16). No event does not
   mean single-channel operation. Group times do not establish a visit.
2. After a confirmed policy GET, the [receipt reader](../radio/peer/PeerMapReceipts.h)
   counts at most 128 original station data descriptors for two seconds.
   A worker turn also closes an empty sample. The seven low bytes of
   `OrchardPeerReceiptHistory`, least significant first, count plain,
   nonempty base pair, partial metadata, invalid extension, plausible
   32-bit and 64-bit radiotap timestamp layouts, and other descriptors.
   The high byte must be 3 (armed and complete); 7 denotes an interrupted
   sample. Zero observations are inconclusive. No timestamps, frame
   contents or addresses are published. A nonzero pair does not identify
   a local RX clock. Even a full extension still needs independent clock
   and station correlation before it can inform a discovery window.
3. An explicit [paired sample](../radio/peer/PeerStationSample.h) uses
   the existing GET policy admission on an associated non-peer channel.
   After a valid policy reply (on **or** off), the drained MLAN worker can
   enqueue two station GET_TSF requests, never a channel or policy SET.
   The first can start on the policy response turn; the second can start
   on the first clock response. Neither requires unrelated data traffic.
   Separate request cells survive late callbacks. A response needs the
   same station, association, country, two live ports and command bytes.
   A concurrent clock owner, stale port or changed result cancels the
   measurement, without rewriting the policy result.

`OrchardPeerStationTiming` has a status in bits 56-63: 2 failed,
3 too slow, 4 inconsistent, or 5 matched. Only a match contains payload:
two 20-bit round trips in ns, first in bits 0-19, then second in 20-39,
and the 16-bit TSF difference in microseconds in 40-55. The common
[station bounds](../radio/clock/StationClock.h) are 1 ms per read,
65 ms total, 1 us quantization and 1000 ppm. No absolute TSF is
published. This is history, not a current clock, calibration of RX
timestamps, channel permission or a peer link.

Two private links (ASan/UBSan and TSan host fixtures) matched, including
1,082 resolved imports. The queue tests covered 65,536 outer lengths,
40 dispatched and released PCIe event fixtures, all 1,024 station
packets delivered with 512 counted descriptors, and five one-way closes.
The [paired station fixture](../tests/peer_station_sample.inc) adds
eight accepted pairs, four idle-station sequences and 168 rejections.
No physical event, clock, second channel or AirDrop transfer was tested
by those fixtures.

### Peer transmit ownership

The [second test-only patch](../trials/peer-tx.patch) keeps the
[original allocation and port](../radio/peer/PeerPacket.h) outside the
mutable packet. [Route checks](../radio/peer/PeerTransmit.h) validate
the original and current binding before and after queuing, then compare
the serialized TxPD type, number, offset and length with the Ethernet
frame **before** passing it to the bus. The priority queue must use its
own interface. A completion can release its original allocation without
looking up a new interface after detach. The C++ host still submits only
station frames. Only the fixture creates the second binding.

The [transmit fixture](../tests/peer_tx.c) links the real MLAN send,
priority queue, descriptor builder, PCIe enqueue and completion routines
with a test queue in place of WMM scheduling and callbacks in place of
hardware. The peer input now gets an Apple data envelope as described
below. ASan and UBSan passed 3,002 descriptors across two ports, reverse-order
host completions, 131,070 wrong type/number combinations, 25 stale or
changed packets, six station priority outcomes, and 4,096 simulated
PCIe transfers across 128 ring wraps. There is no DMA or real traffic.
The test does not qualify firmware concurrency, aggregation, AP continuity,
AWDL or AirDrop.

### Peer lifetime across reset

The [third patch](../trials/peer-lifetime.patch) is **only** for the offline
peer checker. It changes internal MLAN structures; do not mix these objects
with a station driver. [Interface lifetimes](../radio/peer/PeerLifetime.h)
belong to two slots on a single adapter, outside private memory reused by
MLAN. Initialize only after priority allocation succeeds and retire before
queue cleanup. Retiring the station closes both slots. Retiring the peer
leaves the original station active.

Host TX, queued PCIe RX and MAC command replies must still match their
original lifetime. Address queries during setup are permitted; peer data
needs distinct nonzero unicast addresses on both ports. This check does
not prove that firmware is listening on both. A lifetime is not a lock:
MLAN must serialize init/free, retain the adapter and drain hardware work
before reuse. There is no tag for packets still on the card or for a
different adapter instance.

Two independent binding-4 source builds gave identical results under
ASan/UBSan. The [lifecycle fixture](../tests/peer_lifetime.c) called the
actual MLAN private initialization, priority list and free routines for
1,024 rounds with failed allocations, 3,072 frees and a separate counter
exhaustion check. Test callbacks replace transport and regulatory setup.
TX and RX each repeated 2,048 resets with identical pointers and addresses.
RX checked 65,536 address pairs and the address test rejected late replies
after reinitialization. No new compiler diagnostics. The second port still
exists only in tests; the station candidate has no peer transport.

### Peer channel commands and return deadlines

The [fourth experiment](../trials/peer-dwell.patch) is only applied by
`tools/check_peer_build.py`. The original [MLAN response routine](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L7682-L7709)
changes a shared adapter flag for non-removal responses. Calling just
that routine in the [test](../tests/peer_dwell.c) reproduced a set flag
on both a nonzero status and a mismatched GET. This does not mean the
Surface issued either request, or that the radio actually changed channel.

The experimental [dwell checks](../radio/peer/PeerDwell.h) require a
separate live peer port and an associated, authorized station. The
test subset covers 20 MHz on channels 6, 44 and 149, for 1-16 ms. It
is not regulatory authorization. The external scheduler still needs the
firmware channel plan, real transition bounds and an idle station. The
[PCIe command check](../radio/peer/PeerCommand.h) compares the pending
operation, sent and received buffers, command tags and interface lifetimes.
The requested duration, channel and band must also agree. A zeroed removal
can still be acknowledged after the station loses its link. Real hardware
may not echo all fields; no looser response has been qualified.

Two independent builds matched under ASan/UBSan. The tests covered
4,608 channel/duration pairs, 48 visits and removals, and 131,705 rejected
replies with unchanged adapter flag and request data. All 27 MLAN units
and the C++ host compiled without new diagnostics. No DMA or frame
transmission was involved.

Of 32,768 scheduler cases, 15,786 could fit a full millisecond plus
both transition budgets. A late timer or repeated cancellation cannot
extend the return deadline. It is anchored to the interrupted phase
or the earlier cancellation, not to the eventual callback. A missed
return prevents new visits for that scheduler instance. Expiry is not
evidence of a return. The caller must service the clock even in silence,
drain pending work before reuse and independently requalify the radio.
This is not a working AWDL interface or a tested AirDrop transfer.

### Channel ownership across callbacks

The [C++ owner](../radio/peer/PeerVisit.hpp) now creates real MLAN
radio request structures. Keep it alive and serialized for the whole
adapter lifetime. Do not reuse its memory until transport callbacks drain.
The transport must retain the token and operation by value: reading an
identifier back from a recycled request pointer would identify the next
request. Cancellation does not release a pending SET. A subsequent removal
starts with the whole union cleared. The first mixed C/C++ test caught
a reused channel and duration after C++ aggregate assignment only cleared
the first union member. A dirty removal is now explicitly tested.

Both a validated SET completion and an independently timed radio arrival
are required in either order. A frame must fit, including worst-case
queueing, retries and clock uncertainty. Time begins with the actual
arrival, not the later of those two events. The home channel must be
observed again after outstanding commands drain. It is up to the station
owner to invalidate a changed association, even on the same channel.
No independent arrival measurement source is implemented for this firmware yet.

**2026-12-20, host only.** The [visit owner](../radio/peer/PeerVisit.hpp)
now distinguishes a measured transition from evidence that a frame was
heard on the requested channel. In the latter case the earliest possible
dwell expiry is calculated from **SET submission**, not the observation
or the callback. The entire receive interval must follow the request
and precede delivery. A packet cannot pay for additional airtime.
The [window](../radio/native/PeerWindow.hpp) still requires an independent
time source, an allowed channel, a station deadline and enough time to
get back. Do not use an interrupt time, sender timestamp or raw station
clock as a local receipt.

An AP frame alone cannot clear MLAN's adapter-wide remain-on-channel
state. A complete validated REMOVE must precede the home observation.
Failure or a late or inconsistent reply blocks reuse for that owner.
An unconfirmed SET with no REMOVE also cannot be recycled. The paired
[host test](../tests/peer_visit.cpp) exercises 576 receive/return
cases and the failed removal path against the pinned MLAN request
builder. ASan/UBSan and TSan builds passed and rebuilt the identical
Auto station image. This is deliberately **not** active channel hopping.
On the real Auto boot the station used channel 36; no home-channel
offer, paired peer, reverse discovery or transfer was confirmed.

A fit query is not airtime ownership. The experimental transmitter must
call `reserve` and retain the returned visit and frame serial until actual
transport completion. Only one reservation is allowed. A duplicate
completion cannot release the next frame, and canceling the visit does not
free the transport's buffer. Continue servicing `tick` even when no callback
arrives. A missed frame deadline starts the return budget at that deadline,
not at the late callback. Missing the return bound blocks further visits.
The ticket test covers completion, cancellation, timeout, late callbacks,
transport failure and missed return. No over-the-air timing was measured.

The [integrated test](../tests/peer_visit.cpp) links the owner to the real
MLAN builder and reply routine on the host. Two independent source builds
gave identical ASan/UBSan results: 288 SET/remove pairs with cancellation
and both orders, 13 failed or modified completions, and a silent arrival
timeout. The same header also passed the native kernel syntax check.
No new entry points were added to the running or staged station driver.

#### Sending a visit through the worker

The second interface's [slot check](../radio/peer/PeerSlot.h) admits
address operations, **not** arbitrary radio requests. The private
`--observe-policy --observe-map` build now separately exercises
[one receive-only visit](../radio/peer/PeerVisitQueue.hpp) at the
MLAN drain point. `ORCHARD_VISIT_REHEARSAL` requires the host fixture and
[excludes device builds](../radio/peer/PeerVisitWire.h). The existing
driver, Sync and the separate channel observer cannot change channels
through this path.

The [transport](../radio/peer/PeerVisitTransport.c) uses two single-use
request cells per adapter so a delayed SET callback cannot complete
REMOVE. Before leaving home it requires the same station, ports and
address pair, a confirmed policy-on GET within 250 ms and a schedule
on the worker clock. PCIe TX/RX, the adapter transmit flag, bypass and
both WMM queues must be idle. A new busy observation cancels the visit.
The queue rechecks the owner and shape on admission, serialization and
reply. Completion under the command lock only latches a result. The
worker must see all commands drained before releasing the request.
A lost association permits cleanup of the original live ports, never a
claim of successful return without a fresh home receipt.

The mixed [C](../tests/peer_visit_queue.inc) and
[C++](../tests/peer_visit_queue.cpp) fixtures use the full IOCTL,
command queue, PCIe send path, response interrupt and worker callbacks.
The register sink, firmware, allowed plan and time observations are
synthetic. Both startup address paths and all 48 channel/period pairs
were covered in both arrival orders (192 returns), plus 24 preflight
stops, 50 damaged responses, 14 deadline/cleanup cases and 18 traffic
priority cases. A real visit still needs measured local RX timing,
retune bounds and an AP deadline. There is no live retune or peer TX.

**Worker deadlines, 2026-12-21.** The host fixture patches only its
[private command and event paths](../trials/peer-visit-dispatch.patch). Recheck
the queued request, serialized command, sequence, ports and original
deadline immediately before handing the buffer to PCIe. An expired
request completes locally as canceled, without a DMA map, bus failure
or station reset. A SET must also yield to new station traffic; REMOVE
still needs to drain. If a reply arrives late, charge elapsed processing
time. A receipt interval must start after actual dispatch and cannot
claim delivery in the future. Count a return only after REMOVE drains.

Address/undefined and thread sanitizer runs each covered 36 advancing
clock returns, eight local cancellations at and after the deadline, four
late replies, four invalid time intervals and four station conflicts.
Both final links excluded the visit functions and reproduced the
[Clock](FUSION.md#clock) binary. The clock and station traffic in the
queue tests are generated. The physical Auto station was on channel 36;
neither the test nor Clock makes that channel an Apple peer interface.

**Unsolicited expiry.** NXP's
[station handler](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_event.c#L1351-L1375)
clears the adapter's remain-on-channel flag. The event has no visit
token. Latch it before dispatch to either BSS and disqualify this
one-shot owner. Still drain outstanding requests. A late SET success
cannot revive the visit, and expiry cannot replace a REMOVE response
or a timed observation on the home channel. Both startup paths, two BSS
values and six positions in the transaction exercised 24 injected PCIe
events and 72 upper-layer notifications. The 40 unrelated channel-map
events did not set the latch. This is a host-only test, not a change to
the installed radio.

**Receive evidence, 2026-12-21 (host only).** A command reply does not
tell us when a radio arrived. The [worker](../radio/peer/PeerVisitQueue.hpp)
can now check a separate [receive record](../radio/peer/PeerVisitEvidence.h)
on each leg. After SET, require a direct sync action from the already
selected peer. After REMOVE, require an ordinary unicast addressed to
the station on its original channel. Neither record can be reused for
the other leg. Bound each descriptor timestamp between two independent
device clock observations in the same generation, using the worker's
continuous clock. A station TSF reading is not such an observation.

The [queue test](../tests/peer_visit_queue.cpp) includes the 16-slot
sequence in a [published capture on another radio](https://github.com/jedbillyb/airdrop-mt7921/blob/main/docs/FINDINGS.md#5-sync-result).
With explicit 20 MHz operating classes, slots 6, 7, 14 and 15 mention
primary 36. That produces a passive hint of `0xc0c0` only after the
return is confirmed. A wide channel, adjacent primary or unverified
reply cannot establish those slots. This is not a measurement of the
nearby iPad. The 24 synthetic round trips, 192 refused action records
and 216 refused returns grant no transmit permission. The shipping
Clock radio still has no channel switch or peer transmission.

### Apple peer IPv6 frames

The [peer codec](../radio/peer/PeerIPv6.h) handles one unaggregated
802.3 MSDU with the [Apple SNAP and data header](https://tuprints.ulb.tu-darmstadt.de/server/api/core/bitstreams/ff8e8047-5d3c-4ae2-9f67-1781b467e723/content#page=7).
The outer length and EtherType are big-endian. The
[data sequence](https://lists.openwall.net/linux-kernel/2026/11/04/2239)
is little-endian. Keeping the existing packet limit leaves 1,484 bytes for
IPv6, not a measured MTU. Only link-local unicast or link-local multicast
with the matching Ethernet mapping is eligible. This is framing, not a
protocol stack, replay filter or source authentication. A synchronized
neighbor, verified radio window and network stack must come from elsewhere.

The [test-only patch](../trials/peer-ipv6.patch) limits the second port to
the PCIe ring layout. In the [receive fixture](../tests/peer_ipv6.c),
the actual MLAN receive routine preserved Apple's OUI, but converted the
9-bit RxPD channel 262 into the 8-bit value 6. The patched routine checks
the full channel and band before conversion. It rejects extra headers,
monitor and aggregate traffic. The caller must copy the borrowed IPv6
bytes before returning the receive buffer. No discovery, channel change,
user traffic, AWDL interface or AirDrop transfer is enabled by the checker.

The ASan/UBSan run covered 76,067 buffer completions including 1,853
rejections, all 65,536 sequences and 8,670 unicast/multicast length cases
across channels 6, 44 and 149. On TX the fixture built its own expected
wire image separately. All 3,557 handoffs, including 1,779 multicast,
matched byte-for-byte after descriptor construction or at the simulated
PCIe mapping. Neither direction proves that the 8897 firmware accepts
these frames or preserves their headers over the air.

### Wireless medium

On the real Auto boot, `airportd` reported a Marvell Wi-Fi interface
about 21.2 seconds after startup. About 0.6 seconds later `wifip2pd`
ignored that same port as non-Wi-Fi. This was before the first join.
Much later, on an active CoreWLAN station on 36, both the compatible
and extended BSD media queries returned selected and active type
`0x20`, link status 3 and just one medium. That type means Ethernet.
The menu icon, the SystemConfiguration hardware label and a working
station are not tests of this particular interface.

There is a second, independent BSD observation. On the same Auto
boot the Marvell port returned **Wi-Fi station** (3) for
[`SIOCGIFFUNCTIONALTYPE`](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/if.c#L3991-L3993)
even with Ethernet selected and active. The separate USB network
adapter returned wired (2). XNU
[distinguishes a station from AWDL](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/if.c#L832-L868)
using Wi-Fi classification and the AWDL flag. The role does not prove
which condition led to the early service rejection.

The [patch](../trials/peer-ieee80211.patch) changes the medium the
controller selects before publishing the port, and the lookup it uses
on every link update. It does **not** change Ethernet framing, the
BSD interface type, an existing service, the preferred network list
or any Apple program. See Apple's
[automatic wireless medium](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkMedium.h#L120),
[selected and active media](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L1202-L1231)
and [type definitions](https://github.com/apple-oss-distributions/xnu/blob/main/bsd/net/if_media.h).

On [the Wi-Fi trial](FUSION.md#wireless-medium), use `./orchard airdrop`
before a join if possible and again after joining. No need to delay
or disconnect an automatic connection. Look for **selected IEEE 802.11**
even without an active link. Once joined, `./orchard wifi-link` should
report both selected and active IEEE 802.11, and the real primary
channel. The read-only query uses the Marvell BSD port, not the default
route. The preflight checks its ABI against the installed SDK. No
scan, peer creation, join, media change or file send is requested.

For the sharing check only, require stable station (3) and AWDL (4)
roles on the identified pair as well as matching media, controller and
port identities. A peer name alone is insufficient. A link-only check
can still succeed without AWDL.

The new driver is a test of **one early rejection**. The peer service
may have additional requirements. Check a separate, stable Apple claim
and both peer services. A claim is still not synchronized radio traffic.
Verify reverse visibility from an iPad and an actual file on the device.
Test Universal Clipboard separately. Do not change the saved service
or turn off the independent adapter to force a result.

#### Wi-Fi subfamily on the peer

The private `--peer-subtype` option for `tools/build_peer_device.py`
requires `--wireless-medium`. This is a separate candidate, not a
change to the USB Wi-Fi trial. The [station](../radio/native/NativeBinding.inc)
requests the Wi-Fi subtype before attaching to BSD. The
[peer](../radio/peer/PeerPort.inc) previously did not. The
[networking family](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L1579-L1587)
cannot change the subtype after attachment. It
[copies the subtype](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L1976)
into the interface's subfamily. This is different from the selected
link medium and from the virtual interface's role.

Request that same subtype separately on the peer. The 24G720
IO80211 virtual interface's preparation dispatches to its role-specific
configuration, including the system call to set the AWDL flag. Never
set that flag from Orchard. Require the
[full AWDL mask](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/if_private.h#L160-L166)
after Apple preparation and when using the pair. A name, MAC address
and role number cannot substitute for it. A failure stops the peer,
not the station.

The [build check](../tools/peer_layout.py) covers the Apple methods,
the inherited slots and both subtype calls in the linked driver. The
first build changed only the standalone object, because the integrated
controller recompiles the port. The final check rejected that binary.
The [host fixture](../tests/peer_port.cpp) stopped before allocation on
refusal and cancellation, refused 16 invalid masks and blocked output
on loss of each required flag. No live AWDL verification or transfer.

#### The controller's peer reference

`--controller-peer` is an opt-in build on top of `--peer-subtype` and
`--claim-turns`. It does not modify the running station, the Wi-Fi USB
entry or daily boot. BSD attachment and a returned interface name do
not establish which interface the controller itself will look up.
An [Intel implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L2717-L2724)
has a separate optional step for that on another macOS build. It does
not establish that this is needed or sufficient on the Marvell.

The [peer owner](../radio/peer/PeerControllerReference.inc) works on
the Wi-Fi gate. Only a typed Apple CREATE for the checked AWDL role,
address and live pair can publish a reference. Read the controller
first. Observe an existing match without taking ownership; refuse a
different peer. For an empty slot, install the pinned peer and verify
it before returning a name. Recheck it on use. Stop if it disappears
or changes. Clear only an assignment made here, at most once. Even for
an unclaimed port, do not release the last pin while the controller
still points to it. No direct writes to Apple fields or synthetic CREATE.

The [ABI check](../tools/peer_controller.py) pins both 24G720 methods
and the assisted-discovery consumer. The final link must include both
the install and the clear in their reviewed callers. The [owner
fixture](../tests/peer_owner.cpp) exercises nine lifetimes including
lost, refused, deferred and replaced references. These checks neither
cause Apple to ask for a peer nor verify timing, reverse discovery,
AirDrop delivery or a Universal Clipboard paste on a second device.

#### A peer request before joining Wi-Fi

**2026-12-21. [Share trial](FUSION.md#share) only; not in `wifi.cfg` or the internal EFI.**
The Auto boot accepted the station and the peer service ignored it
587 ms later. The station joined much later. The log demonstrates a
timing gap, not its cause or a successful Apple CREATE. Compare the
[early capability in the Intel implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmV2.cpp#L1228-L1238).
This build keeps the wireless medium experiment separate. Add
`--standby` to the isolated `--controller-peer` build, not a boot argument.

1. After publishing the station with confirmed radio power, or after
   a later successful power readback, [queue one worker](../trials/peer-standby.patch).
   It cannot block station startup. Do not start another address
   change or probe. The [startup reader](../radio/peer/PeerStandbyRead.inc)
   checks both original firmware slots, their owner and their lifetimes.
2. Attach a **down** port. Verify both BSD identities and addresses.
   Only a permitted 2.4 GHz social channel allows the early capability.
   There is no assigned channel, 5 GHz bit, synchronization, traffic
   or invented registration while waiting. The name is returned only
   for an actual typed role-6 request with the firmware address. Keep
   the controller reference pinned; do not create or replay a request.
3. To [activate the same port](../radio/peer/PeerStandby.inc), require
   the original adapter, both slot generations, verified station and peer addresses,
   interface indices, registry identities, name, allowed real home channel
   and two fresh address proofs. Recheck the full capability cache and
   the controller's own reference. A join can wake the worker immediately;
   waiting 88 seconds before joining cannot extend the 100 ms renewal.
   A 5 GHz offer is possible only after the station has actually joined.
4. The ordinary joined-first path remains available. The existing claim
   history counts an early name only **after** verified activation. A
   request or a cached capability alone is not a working AWDL interface.

The active station on Auto used a locally administered address. Comparing
only with the boot address would retire the port during a private-address
join. Read the [station's own verified address](../radio/peer/PeerStationMatch.inc)
on its gate. Accept a change only after a completed station write and
readback, no outstanding write or fault, the same factory address, a
distinct local unicast address and a matching BSD observation. Verify
the same address in the first and renewed firmware probes. Never change
the startup record or the secondary address. The original code failed
the private-address test before the first join. No change to macOS
Private Wi-Fi Address, the saved network, or the station's MAC policy.

[Host tests](../tests/peer_standby.inc) cover 32 port lifetimes and,
across channels 6, 36, 44 and 149, eight promotions, 48 interruptions and
3,584 changed requests. A queued family request reproduced a missed turn
before moving the idle health check behind the gate. A foreign 5 GHz
change during standby stops acceptance without erasing the foreign bit.
The [radio integration](../tests/peer_handoff.inc) uses the actual
startup owner with generated firmware responses, including two private
station joins after an early claim and before the first probe. No live CREATE,
airtime, iPad visibility or file receipt follows from these tests.

#### When the request follows association

**2026-12-21. Separate candidate; `share.cfg` still runs the preceding
standby experiment.** With a registered DOWN port but no name, joining
first could consume the entire proof window before macOS asked to
create a peer. Worse, a typed request on that parked port could fail
even before the timer expired. Both orderings must work. The earlier
boot's delayed join is a reason to test both, not evidence that the
live OS made this request.

Add `--on-demand --idle-query` to the `--standby` build:

- The [station](../radio/peer/PeerRenew.inc) publishes an offer only
  after checking the capability image. A join with an outstanding
  offer pins the station generation, peer slots and addresses. Waiting
  does not read firmware, scan queues on every packet or delay Wi-Fi.
- Only the first validated role-6 CREATE may consume the offer. Check
  the joined home channel **before** assigning the controller reference.
  An unsupported channel must not strand the reference. Once both events
  have occurred, the [worker](../radio/peer/PeerWorker.h) has the original
  100 ms, including any queue delay, to qualify the port. Repeating the
  request, retiring the station or changing addresses cannot renew that
  budget. Neither a renewal nor the no-offer path gets a new wait.
- [GET 117](../radio/peer/PeerIdle.hpp) may report synchronization
  **disabled** on the validated named idle port. After association this
  also requires the original station pair, exact capability image, owner,
  controller reference, token and empty timing mailboxes. The pinned 24G720
  reader takes the enabled word at byte 8 of a 12-byte record. A failed
  check leaves the caller's output untouched. The query alone does not
  permit a SET or activate any radio or data path.

The [standby test](../tests/peer_standby.inc) failed first on the late
request and separately on the unsupported channel. The radio fixture
holds both address variants for 88 simulated seconds, then issues a
typed request in the host harness. It also rejects 13 stale transitions before
the first GET. The parked history exposes a checked offer (bit 0) and
entry (bit 1) separately from qualified creation (bit 8). None of
these bits proves peer synchronization, discovery or a file transfer.

#### Peer startup

**Physical Ready, 24G720, December 21.** The Wi-Fi manager recognized
the Marvell station as Wi-Fi. The Apple peer service reported a missing
capability 6,034 ms later. The station was joined on primary 36; neither
the virtual peer nor a paired `awdl0` was present. Finder discovery
worked both ways but neither native send completed. See
[`./orchard continuity --events`](DAILY-USE.md#continuity).

The [Peer profile](FUSION.md#peer) changes two startup conditions:

- Do not spend the single worker during the initial power-off event.
  The [station patch](../trials/peer-start.patch) primes after confirmed
  power-on or an eligible scan. The worker remains single-use.
- The owner pointer checked by the virtual interface comes from
  Skywalk **start**, not **init**, on this build. Verify the controller
  and role after start and before BSD publication. Do not omit the
  pre-start role, address or ownership checks. The [build check](../tools/peer_layout.py)
  pins the two getters and seven related method bodies; no system
  framework or installed kernel is modified.

`--peer-start` requires `--peer-setup`. A failed owner or role check
must not publish a port. `./orchard airdrop` reads the bounded
`OrchardPeerStartHistory` step twice. This says how far startup reached,
not whether Apple accepted a claim or a file arrived. The physical peer,
synchronization, bidirectional data and end-to-end transfers still need
separate evidence. A joined infrastructure network is not that evidence.

#### Desktop peer startup

**[Relay](FUSION.md#relay), 24G720.** The attended helper can inspect
Run, Visit or Steady but refuses to issue another live peer request on
any of them. The [Steady record](references/STALLS.md#steady-desktop)
ended at `published`, without a verified peer. This narrows the range;
it does not establish a deadlock or show which thread stalled.

The [network stack](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkStack.cpp#L713-L768)
can assign a name before data-link attachment is complete.
[Interface attachment](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L2074-L2158)
can inherit the controller address. The old callback tried to inspect
the child on the Wi-Fi queue and synchronously detach on failure.
Under `ORCHARD_PEER_RELAY` the [callback](../radio/peer/PeerPort.inc)
returns after the base attach. No new gate wait, child address change or
synchronous rollback in the network registration callback.

The [worker](../radio/peer/PeerLifecycle.inc) then waits for registered
and not disabled, with the original publication deadline. One turn
pins the index and unit of the DOWN multicast child. Another checks
the current main address against the station and only replaces a known
inherited address on the child. It reads the result back. The next turn
checks the station again before asking Skywalk to prepare the interface.
The station address itself is never changed. Failures do not authorize
a second request. The normal AC startup is independent of this worker.

**December 26, bind guard, build only.** The worker can wait for the
Wi-Fi queue while the system disables the interface or its original
publication deadline expires. The [registration bit](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkStack.cpp#L723-L750)
is a separate observation from the BSD callback. On the earlier Relay
code, six of nine injected state changes failed the expected stop or
cleanup checks. Three left `published()` true after a disable.

The [guarded variant](../radio/peer/PeerPort.inc) passes a synchronous
[owner check](../radio/peer/PeerBindCheck.hpp) into the gate. Recheck
shutdown and the original deadline across the handoff. On return match
the registered DOWN child, index, unit, address and service state before
publishing. An interface prepared during cancellation still needs exactly
one withdrawal. Expiry does not block cleanup. The guard does not move
the Wi-Fi station, start an AWDL session or reserve airtime.

Both sanitizer runs rejected all 15 [interruption cases](../tests/peer_port.cpp),
including expiry while queued or preparing, with no false publication.
These are controlled callback interleavings, not proof of the cause of
the Steady stall or of a working AirDrop transfer. See the
[build-only procedure](FUSION.md#bind-guard).

**Follow-up: split the bind lock across the Wi-Fi queue wait.**
[IOWorkLoop::runAction](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IOWorkLoop.h#L272-L284)
can sleep or re-enter the client. Previously the worker retained the
port mutex across both inspection and preparation. A second thread
could not take the detach turn at any of four checkpoints (before
and after each wait). The old worker advanced at all four checkpoints.
The test uses a nonblocking probe to avoid deadlocking the test process.

In the guarded variant the owner keeps its object pin, but the turn
drops the borrowed child pointer and the mutex before the wait. The gate
takes a new nonblocking turn. On return, the worker reacquires the turn
and rechecks the phase, deadline, owner, DOWN child and both services.
Registration, interface name and role are distinct from the prepared
station index and address. No input or output is accepted on a closed
port. The final synchronous detach and withdrawal rules are unchanged.

In both sanitizer configurations the four detaches finished, none of
the interrupted binds advanced, and the five additional identity changes
were refused. These tests cover the two bind waits, **not** every
possible kernel lock order. They do not establish what froze the Surface.

**December 27, guarded withdrawal, build only.** When both providers
started returning the same replacement interface, the old guard accepted
two of four replacement cases, including one after cancellation. Record
the exact BSD handle as soon as preparation takes effect, even if the
next check cancels publication. Only finalize that handle. Recheck the
port after the finalizer returns; a replacement cannot complete the old
withdrawal just by reusing its name, index and address.

Both sanitizer configurations rejected all four substitutions. A fifth
[test](../tests/peer_port.cpp) changes the port inside the finalizer.
Restoring the original handle allows cleanup without a second finalizer
call. This is a host test of cleanup, not a physical AirDrop session.

**December 27, registration identity.** A different BSD child could
reuse the registered address, index, name and unit before inspection
or publication. With `ORCHARD_PEER_REPLACEMENT_TEST` on the TX-yield
fixture, five of six substitutions advanced, three wrote a replacement
address and two prepared the wrong child. Add `--child-id` to the
[combined radio build](FUSION.md#combined-rehearsal) for the isolated
fix. The port records identity at registration, before either queue
wait, and only operates on a freshly borrowed matching handle. This
does not protect against reuse of the same pointer value. ASan/UBSan
and TSan both reported zero advances, writes or preparations on the
six replacements. This is not evidence of the cause of a particular
stall or a successful Apple transfer. Do not stage this variant as Relay.

The private x86-64 kernel build linked 1,084 imports, identical to the
TX-yield candidate. Both executables rejected the other's child identity
policy. Neither the installed menu nor the previous desktop clients
authorize this new radio. The full build used ASan/UBSan host tests;
the isolated port fixture also passed TSan. No driver load or live
peer request was made.

Under `ORCHARD_PEER_STEADY`, the standby path in
[PeerLifecycle](../radio/peer/PeerLifecycle.inc) prepares the port under
the Wi-Fi gate. On the next turn it rechecks the association, ownership,
original deadline and port state. Off the gate it asks
[IONetworkController](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkController.cpp#L458-L505)
to attach without registering. A third turn revalidates the same objects
before off-gate registration. Later turns still need a matching BSD and
Skywalk witness. No second factory call or second application request.
The [worker](../radio/peer/PeerPump.inc) reports intermediate progress
without pretending a family CREATE was observed.

Before taking IOKit handles, the [native helper](../radio/peer/request_policy.m)
checks the foreground operator and confirmation. The unprivileged parent
opens a fresh 0600 progress file under a private directory and passes its
write-only descriptor. Only fixed event names are flushed. In particular:

* `submitting` comes **before** the property call. It cannot confirm entry.
* `accepted` is an acknowledgement, not proof the station worker ran.
* `prepared`, `attached` and `published` describe local stages 8, 9 and 10.
  A poll can miss a short stage. Missing lines are never filled in.
* Relay adds `registered`, `addressed` and `bound` from a separate
  `OrchardPeerBindHistory` counter. This does not renumber the old stages.
* `paired` is stage 11. A live Relay request needs `bound` immediately
  before `paired`, even if earlier steps passed between polls. A lone
  `paired` line from an older profile is not a Relay result.

The [attended check](../tools/peer_start.py) rechecks the binding, claim
and filter after inspecting the camera, before opening Finder. The
[standalone check](../tools/check_airdrop.py) also requires a stable
binding. Verify the station role and actual file receipt separately.
No sequence grants another request.

The terminal can show the last observed step without sharing logs. Any
partial write, inconsistent ordering or unconfirmed release is inconclusive.
No address, scan result or payload is written to the progress file.
Use the full media preflight before reboot. During the attended check,
keep the boot chain, every menu, Work, the running trial, verified recovery
pair and live identities in scope; do not rehash unrelated old test payloads
between station observations.

After the Peer progress-bar stall, [Run](FUSION.md#run) removes the
early peer action, not station startup. The independent AC path still
boots firmware, supplies the Bluetooth side and publishes normal Wi-Fi.
Power and scan cannot prime a peer. A join records the current generation,
monotonic time and verified station address under the connection lock.
It does not arm the probe, reserve the firmware slot, advertise an
interface or start a timer. The old desktop prototype reserved a request
before checking the primary. That could strand an unsupported first
channel or consume the probe when a first supported connection dropped.

Run accepts either the first supported join or **one** confirmed
disconnect and rejoin before the request. The two radio port epochs,
first publication, disconnect, supported primary and both generation
increments must agree. A roam is not a disconnect. A published join
newer than the grant cannot consume it. Cancellation after arming is
still final. The two sanitizer builds each exercised both reconnects
and 22 refusals, then produced identical driver bytes and 1,084 imports.
These tests use generated events, not a live Apple peer.

The [desktop helper](../tools/peer_start.py) checks the running station,
camera state, local operator, recovery and pinned executable. It does
not require a GTX login receipt. Its [native check](../radio/peer/request_policy.m)
repeats the driver UUID, station, worker, AC, Intel screen and en1
checks immediately before submission. One administrator boolean is
accepted only on a fresh worker. A worker turn must consume the grant
in under five seconds. Reversed time, expiry, a second grant or a pending
policy observation cannot start one. No timer starts during login.

Before the interactive prompt, CoreWLAN must confirm a stable 20 MHz
primary (6, 36, 44 or 149) and list both that channel and 6 at 20 MHz.
It neither scans nor changes networks. Only a verified Apple CREATE
releases the parked GET, still limited to 100 ms. The integrated test
waits 88 synthetic seconds before arming and another 88 without a port,
then attaches with the existing association, with and without a verified
private station address. The family claim and release path run under
both sanitizer variants. No live Apple claim or transfer follows from
the fixture. The first-minute event report can predate a desktop request:
check current paired interfaces and traffic independently.

After the helper observes a pair, the foreground command checks the same
joined station for up to ten seconds. It requires two matching observations
of the controller, BSD and Skywalk objects, the completed startup step,
the Apple request and returned name, both functional roles and active
IEEE 802.11 medium. A paired port alone no longer makes the command
succeed. This readback issues no second request. It is local evidence,
not proof of synchronization, file delivery or clipboard exchange.

The optional `--finder` on this same request checks the Apple-signed
AirDrop launcher and powered controller before graphics and thermal
sampling, and checks for the same powered controller again afterwards.
Combo had two USB interfaces but no Bluetooth power. That case now
stops before the additional sampling or any peer submission. Two matching
observations of the offer or claim, finished worker, two roles and
wireless medium precede opening Finder. The helper checks the original
camera state, Bluetooth controller, link and peer again before opening.
It discards both samples and requires two fresh matching Apple claims
on that pair. As of December 28 the offer and post-launch observations
each have their own ten-second window and 21-read cap. The single Finder
launch is bounded separately at five seconds. A late offer no longer
consumes the time needed for the claim. A changed Bluetooth identity,
reversed clock or expired window still blocks success. The subsequent
`airdrop` check tests local transport prerequisites only.
A missing claim is **not** a reason to reset the service or run a
second startup. The launch preflight passed on plain macOS; the
post-offer path is covered by fixtures, not yet by this hardware.

Before an Apple request there may be only an offer, with no discovery
filter. After a claim, Run also needs matching reports of a verified
filter release and a consistent worker phase. A port with an open,
uncertain, missing or changing report is not a pass. The separate
`./orchard airdrop` command checks that release again around the local
CoreWLAN check. A retired observation is not synchronization. Never
repeat the request to force a different result.

If the worker returned successfully but the Finder checks failed, the
helper releases the device lock and checks whether the same station
and boot are still present. It then looks for local `wifip2pd` failures
only during the desktop checks. A missing-capability reason must be
the only one, followed by one matching port failure on the same process
and thread within 1 ms on both clocks. Other matching failures are
counted without attributing a cause. Silence is inconclusive. The
first minute after boot is a separate historical check, not evidence
of a new desktop request.

**Plain boot, December 21:** the station was active on 36, but its
BSD auto medium was still Ethernet. The peer service ignored the port
as non-Wi-Fi 505 ms after Wi-Fi added it. This differs from Ready's
missing-capability report on a recognized Wi-Fi interface. Bluetooth
was powered and local Handoff listeners were active on plain boot.
Six HTTPS samples bound to the Marvell port returned 200 with a matching
local IPv4 on the same recorded join over two minutes. The default route
was unchanged at the checks. Neither a received file nor a pasted
cross-device label was confirmed.

#### Configuring the named peer

**2026-12-21. Experimental, 24G720 only.** Append `--peer-setup` to
`--on-demand --idle-query`. This is not part of normal startup. On this
build the system peer manager can configure an idle interface directly,
including zero-initialized requests. Requiring a pending over-the-air
timing agreement for these local preferences blocked setup. A name alone
must not grant radio access either.

- [Check the dispatch paths](../tools/peer_setup.py), not just the SDK
  types. Twelve additional routes and the reviewed manager and driver
  bodies are pinned. The build-only Clang overlay corrects six records
  in a scratch directory. In particular, the native timing request
  reads a sixth word; the old declaration ended at 20 bytes. Changed
  headers, methods, lengths, table slots and missing declarations stop
  the build. Nothing modifies the SDK or system frameworks.
- [Local setup](../radio/peer/PeerSetup.hpp) round-trips the reviewed
  cluster, election, channel, rate, window and presence preferences under
  the Wi-Fi gate. A local root must match this port. The preferred channel
  is not a tuning command. Only the active 204 bytes of the 400-byte
  channel proposal are imported. Reuse the [live schedule checks](../radio/peer/PeerLocalChannels.h)
  for those entries, and zero the rest on readback. A new cluster discards
  old fields. A replacement channel invalidates the old proposal.
- [Activation](../radio/peer/PeerSetupMethods.inc) is separate. A valid
  unsynchronized enable request returns not-ready, not bad argument or
  success. A disable on an idle peer is idempotent. No peer key, neighbor,
  reply, template, clock, packet, or radio permission comes from preferences.
  The non-idle transaction path still requires the original proofs.
- Run `./orchard airdrop` on a matching boot. The optional
  `OrchardPeerSetupHistory` is a cumulative bitset published outside
  both gates. Bits 0..7 record local fields, 8..9 timing and channel
  proposals, 10 all eight defaults present together, 11 an enable
  request awaiting timing, 12 disable, 13 unsupported input and 14 a
  readback. The checker requires two equal samples with a matching
  offer and request. Absence is unknown. These are not live state or
  evidence that an iPad saw, accepted or received anything.

The [host test](../tests/peer_setup.inc) repeats local setup both before
and after association on four primary channels with the original or
already-held controller reference. It checks intact requests, reply
boundaries and 16 valid sequences, rejects 3,200 changed schedule bytes,
1,536 cluster mutations and 768 foreign roots, and confirms no station
worker change or cancellation. Hardware discovery and a completed
Apple transfer are separate tests.

#### Distinguishing rejected discovery frames

For the separate [Share build](FUSION.md#reproduce-share), add `--rx-evidence` after
`--wireless-medium` when using `tools/build_peer_device.py`. This is
not in the verified wireless USB image. There is no registration
request, additional receiver, monitor mode, radio command, channel
change or data send in this option. It preserves the same independent
AC startup and requires all of the wireless build prerequisites.

After a confirmed Apple claim, `./orchard airdrop` checks two copies
of the report. The original version (0x10) and the new version
(0x11) have identical progress flags in bits 0-4. The new version can
report why **some** frames failed across that observation window:

| Bit | Evidence on a rejected frame |
| --- | --- |
| 5 | Matching broadcast discovery prefix, missing or unsupported radio header. |
| 6 | Matching prefix but no confirmed integrity, including PLCP or FCS problems. |
| 7 | Integrity check passed but the RX timestamp could not be used. |

A prefix does not authenticate the sender. The receiver checks the
current association, authorized port, filter epoch, receive bounds,
channel, fragment, address classes and prefix before recording a
reason. It never records an address, payload, timestamp or frame count.
The bits are cumulative, not necessarily from the same packet.
Missing flags do not prove success. Reasons cannot create a
registration, bind the sender, extend a window, or authorize a send.
Even a timed candidate needs independent clock measurements.

The [queue fixture](../tests/peer_prediction.inc) exercises missing
metadata both with the bytes absent and with a missing header flag.
It checks unrelated traffic, damaged and missing FCS, a bad timestamp,
and recovery with a valid packet without retaining earlier frame data.
The [report tests](../tests/test_check_airdrop.py) check all 256 low
bytes for both versions, an unknown version and incomplete claims.
These are host tests, not a physical iPad observation.

#### Why a received action had no usable time

The private `--rx-quality` option follows `--try-session`. After an
intact discovery action fails the existing time reader, the
[receiver](../radio/peer/PeerPrediction.h) sets its rejection flag and
one class in the same atomic update. It uses the original NXP
[timestamp layout](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_decl.h#L1363-L1413).
The additional classes are cumulative, not mutually exclusive across
frames. They cannot unlock a clock, an address, a channel or a send.

| Bit of the home receipt | Rejection |
| --- | --- |
| 24 | Accuracy not reported or zero, including an empty field |
| 25 | Unsupported flags, position or unit |
| 26 | Invalid counter representation or uncertainty interval |
| 27 | Base interval valid; air position conversion failed, e.g. insufficient rate information |

Version 4 uses bits 28-31. The [reader](../tools/check_airdrop.py)
also accepts the previous high byte 0x31 without these details.
It requires a stable claim and matching discovery progress in both
samples. A disagreement between the rejection flag and the new class
mask is inconclusive. Do not interpret a missing record as a firmware
capability.

On 24G720 the [ring fixture](../tests/peer_prediction.inc) rejected
four bad action times in one listening window, retained both station
receipt masks and accepted a subsequent valid synthetic action. The
report tests check all 256 high bytes with both settings of the timed
and rejection flags, and changes between samples. No packet, address
or timestamp is exported. There is no new radio operation or added
authority to turn host arrival times into a peer clock.

#### Station timestamps during discovery

Visit adds `--home-receipts` to the
`--late --rx-evidence` station build. It is not in Run or normal macOS.
The [receiver](../radio/peer/PeerMapReceipts.h) records descriptor classes
on ordinary station completions during the existing 100 ms discovery
window, only while the filter is open and the association and both RX
epochs match. It neither opens another filter nor starts a clock query.

`./orchard airdrop` requires two stable reports, matching progress bits
and an Apple claim. Each side of the first timed action can show plain
data, nonzero base fields, partial or invalid metadata, 32-bit or 64-bit
timestamps, or other descriptors. Only locally addressed unicast data
can contribute the two timestamp classes. No packet, address, count
or time value leaves the driver. Before and after mean processing order,
not arrival order over the air. Equal widths on both sides do not prove
a common clock, an uncertainty bound, synchronization or permission to
transmit. An empty set does not establish a hardware limitation.

Do not infer the missing measurement from a Linux radiotap capture's
TSFT field. The pinned [NXP shim](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2004-L2007)
fills it from host jiffies. The optional
[device timestamp](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2250-L2277)
has its own width, accuracy, units and position. Visit examines
descriptor classes on the Mac, not the Linux-exported time field.
It does not supply independent clock witnesses or a local transmit
schedule. A physical test can establish whether the port, filter
and timestamp data exist before attempting the next timing change.

Two builds on 24G720, with thread and address/undefined behavior host
checks respectively, produced identical diagnostic drivers. Four generated
station completions and 30 refusals exercised the new path. Rebuilding
without this flag reproduced the verified Run executable on the Kingston
byte for byte. No live station timestamps were measured.

### Home channel 36

On Auto, the actual station joined a 5 GHz network on channel 36.
Finder saw the iPad and iPhone but the reverse direction was not
confirmed. A small text file sent through Apple's AirDrop share panel
went from Waiting to Failed. No peer Wi-Fi interface appeared during
the attempt. Dismissing this panel can complete the sharing API call
even after a failure. Require a file on the destination as proof.

The [Home USB trial](FUSION.md#home) changes one specific precondition:
the station may already be on **36**. This is not a fourth channel to
visit. [PeerHome.h](../radio/peer/PeerHome.h) admits it only with
`ORCHARD_HOME_36` in the isolated mapped build or its fixtures. Country,
active channels 6 and 36, association, width, local schedule, peer
epoch and remaining time still matter. Firmware map classification
and the separate off-channel dwell set are unchanged. No frequency
change, firmware policy write or scan is requested by this feature.
It does not establish that Apple will offer a port on that channel.

The [host fixture](../tests/peer_arrival.inc) reconstructs two channel
sequences [reported on another chipset](https://github.com/jedbillyb/airdrop-mt7921/blob/main/docs/FINDINGS.md#5-sync-result).
It generates the rest of the frames and descriptors locally; they
are not captures from this Surface. The expected 16-position masks
on 36 were `0xc0c0` and `0x8a83`. All 328 changes to other primary
numbers were refused. Across 36, 44 and 149 the receiver also checked
196,608 rate pairs, 196,608 integrity pairs and 2,904 bit flips.
Address and thread sanitizer runs produced identical driver bytes.

`./orchard wifi-link` picks the extended hint only with the Home or
Wi-Fi driver identity, matched controller and policy/map markers. The Apple
channel list is not a country authorization. With no station on one
of the selected channels, the check can report channel numbers from
the existing cache. It never chooses a different network.

#### Short visits on a single primary

**Visit (December 21).** The [Visit build](FUSION.md#visit) adds an
opt-in device route distinct from the host-only model below. It requires
`--late --home-receipts --single-visit`. Only the MLAN main worker may
use the shorter prediction, with a matched home channel, direct sender,
two independent clock brackets, completed Apple discovery evidence and
a released management filter. The target must remain in the current
extended window. The receipt classes above are **not** a clock source.
The [worker cases](../tests/peer_prediction.inc) run the PCIe/controller
path with synthetic clocks: two of four offsets qualified, none crossed
the boundary. The original rule accepted zero of four. Removing only
`--single-visit` reproduced the previous receipt build byte for byte.
No over-the-air timing, local schedule or transmission is established.

The [timing check](../radio/peer/PeerSchedule.h) also has a **host-only**
alternative for sparse channel lists. In the
[four-window model](https://github.com/seemoo-lab/owl/blob/master/src/sync.c#L20-L51)
the counter advances every 16 TU but the countdown covers 64 TU. Within
one extended window, measure the difference of the two countdowns
without adding an extra 64 TU. Require two independently bracketed
receipts, both claiming the same direct election-v2 root. Accept only
positions 0 and 1 predicting 2, or 1 and 2 predicting 3. The entire
target stays inside that same channel visit. Keep the original checks
on observation age, matching schedules, drift, guard and station time.

The Home build runs the ordinary radio fixture, then compiles a second
fixture with `ORCHARD_INTRA_EAW` for the projector alone. Neither the
MLAN objects nor the device kernel use that switch. The
[extra cases](../tests/peer_single_visit.inc) supply two synthetic
RxPDs and a new station clock pair per case. With masks `0001`, `5555`,
`c0c0` and `8a83` on channel 36, the ordinary rule accepted zero of
12 attempts. The alternate rule found eight candidate intervals and
refused all four boundary crossings. Both refused 144 inconsistent
samples. The host check also enumerates 65,536 counter starts. A
prediction does not supply a hardware timestamp, an Apple interface,
a local transmit window or proof of AirDrop delivery.

### Same-channel peer experiment

The offline TX fixture now requires an intersection of local and remote
windows on the station's own channel. It compares the AP address and
channel against the MLAN association at encode, enqueue, dispatch,
descriptor construction and just before transport. An
awake radio, open port, live peer epochs and remaining continuous-clock
budget are required. No scan or remain-on-channel may be active.
The fixture rejects expiration, a different AP, a channel change and
a scan while preserving the station packet. A slot is at most 16,384 us.

These are **synthetic** slots. A cached BSS does not establish physical
channel presence, peer clock synchronization or firmware support.

### Station clock correlation

The [association patch](../trials/peer-association.patch) stamps a successful
station join, disconnect and channel-change events independently of interface
creation. A reconnect to the same AP on the same channel invalidates the old
clock sample, neighbor, queue entry and received buffer. This does not
retire the port used for cleanup. Exhaustion blocks further peer use. An
owner still needs to serialize events, discard samples across sleep and
drain any pending firmware work.

With a synthetic reply the original [GET_TSF handler](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L9703-L9746)
copied the timestamp but reported zero bytes. The [test patch](../trials/peer-clock.patch)
zeros the request body, checks both PCIe envelopes, the station lifetime,
association, request, command and exact completed length. Unlike a dwell
reply, the first two payload bytes are **not** an echoed action. The
[fixture](../tests/peer_clock.c) accepted all 65,536 low words of a valid
timestamp and rejected 131,102 damaged replies or repeats.

[Timebase conversion](../radio/peer/PeerTimebase.h) takes two non-overlapping
request brackets on the host continuous clock. It checks for clock jumps,
accounts for microsecond quantization and rounds the opening later and
the deadline earlier. The synthetic limits (1 ms request, 65,536 us horizon,
1 to 1,000 ppm tick-duration uncertainty) are test inputs, not measured
8897 behavior. No sample establishes an AWDL schedule: the caller must
separately know the peer's window in station time and bound transmission
latency. The test compares 65,536 projections to an integer reference.
In the [transmit queue](../tests/peer_tx.c), a packet was admitted at the
last eligible instant, a second one was rejected one nanosecond later,
and a queued station packet still completed.

The [one-shot sampler](../radio/peer/PeerSampler.h) uses the normal
`MLAN_IOCTL_MISC_CFG` GET_TSF request. Keep each request and result together
in dedicated storage outside the kernel stack. Use only with a serialized
MLAN owner. The [integrated fixture](../tests/peer_radio.c) confirmed that
the completion runs inside the command lock **before** PCIe returns its
response buffer. Do not chain a second request in that callback or reuse
the storage until cleanup has finished. A timed-out host wait does not
cancel a command.

The fixture links all 27 modules, including the station IOCTL, command
queue, PCIe command and response handling. Clock, timer, register and
mapping callbacks are simulated; no DMA mapping is created. It checked
2,050 completions. These include 512 direct failures and 512 more through
the main MLAN loop and simulated PCIe interrupt while station data was
in flight. Each failure was followed by successful queue reuse.
Cases include cancellation, firmware status, truncated length, wrong tag,
invalid time, scan, reconnect and late completion. It also rejected an
overlapping request in four phases of each exchange. This does not show
that the real card supports the command or can meet the time budget.

None of the peer patches are in `station.cfg` or `lab.cfg`. No firmware clock query
was sent, no peer interface created and no Apple transfer verified.

#### Separate station clock trial

**Built on 24G720, not installed.** Binding-17 tests one prerequisite
for measuring peer timing. It has one station, no secondary interface
and no peer transmission. There is no clock client in the internal
station, `native.cfg`, `compute.cfg` or `pair.cfg`. The last of these
tests mapping only. Do not put the new bundle on a working profile.

```sh
bash scripts/build_marvell.sh native-clock
./orchard verify-station --clock "$BUILD/build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
```

Use the printed build directory for `BUILD`. Both personalities need
the additional `orchard,station-clock` marker and binding-16 mapper policy.
Neither normal nor USB automatic-start markers are permitted.
[The helper](../radio/clock/request_clock.m) inspects without arguments.
It is not an installer. A future attended trial would first have to
qualify the device mapper and the station **separately**. Attachment
is distinct from firmware startup. Only a published link on its first
completed join can qualify for one `--measure-clock` request. Read its
result separately with `--status`; never repeat the request. There is
no background poll, scan, change of channel or management-frame filter.

The [MLAN station IOCTL](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L7072-L7099)
prepares [GET_TSF](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L9703-L9746).
The [clock patch](../trials/native-clock.patch) and
[worker](../radio/clock/StationWorker.h) check the queue outside
the command completion and retain two distinct requests through cleanup.
The command must have the original tag, exact lengths, a zeroed payload
on submission and a non-sentinel reply on the same association.
The completion cannot issue another command. After PCIe returns the
first buffer and the command queue drains, the worker checks ownership
again before the second request. Reconnection, shutdown or a different
station address, AP, country or channel invalidates the measurement.

Only two durations and a clock difference leave the driver on success.
The 1 ms request limit, 65 ms total limit and 1,000 ppm consistency
test account for a whole microsecond of quantization on either side.
These limits are test criteria, not established firmware performance.
Neither this station clock nor the [descriptor's 32-bit arrival field](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L1747-L1751)
supplies an independently latched peer reception time.

Two clean builds matched for the helper, property list and executable.
All 936 imports, nine class sizes and 1,458 virtual slots matched.
The build checks 561 C++ and 862 C stack records. The
[single-station test](../tests/station_clock.inc) links all 27 MLAN
units, including the main worker, PCIe interrupt path and actual IOCTL.
With simulated I/O and firmware it completed 256 pairs and rejected
50 cases. The command, port, marker and result tests use a separate
[host fixture](../tests/station_clock.m). No real firmware answer,
clock accuracy, AWDL interface, transfer or Universal Clipboard result
has been established.

### Peer availability windows

The [paired sampler](../radio/peer/PeerCalibration.h) issues two ordinary
station clock requests between worker dispatches. A completion may only
retire its own request. Idle requires a returned PCIe command buffer, no
pending command, timer or worker, and an available queue entry. Retain
both requests through actual completion and transport cleanup, including
after cancellation. A consumed pair cannot authorize another slot. The
owner must invalidate it on power, scan and lifetime transitions.

The [schedule check](../radio/peer/PeerSchedule.h) accepts only the tested
subset of the [synchronization fields](https://github.com/seemoo-lab/owl/blob/master/src/frame.h#L87-L119):
16 TU availability windows, four windows per extended period and 16
operating-class entries. It requires two observations in adjacent extended
periods from the same independently bound neighbor. The complete sequences
and master must agree. Two observations alone may leave several possible
schedule offsets. If **any** of those offsets puts the next window on
another channel, do not use it. See the [clock calculation](https://github.com/seemoo-lab/owl/blob/master/src/sync.c#L30-L63)
and [Intel implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/include/AWDLCoex/AWDLPeerSchedule.hpp)
for comparison. This is not a discovery, authentication or channel-change mechanism.

**Missing on the 8897:** both observations need bounded receive times in
station microseconds. The [RxPD](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L1710-L1759)
describes two **32-bit nanosecond** values in one word, not a 64-bit TSF.
The [management event](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L3687-L3695)
does not carry that descriptor. PCIe dequeue time alone cannot bound
earlier firmware delay. Do not substitute it, an AP beacon timestamp or
an uncalibrated constant for the missing measurement.

[PeerArrival.h](../radio/peer/PeerArrival.h) tests a possible input **before**
MLAN strips the descriptor. The [optional header](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_decl.h#L1363-L1417)
describes a [timestamp](https://www.radiotap.org/fields/timestamp.html),
not necessarily [TSFT](https://www.radiotap.org/fields/TSFT.html). Its
[use in the driver](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L423-L438)
does not show that this firmware delivers it on an ordinary peer port.
The test accepts only a bound peer on the station channel, both metadata
flags and a first-bit-of-MPDU timestamp with known nonzero accuracy
in microseconds or nanoseconds. It does not request headers or monitor mode.

**Narrow counter update, 2026-12-16.** The optional timestamp may also
have the 32-bit flag and a zero high word. This is **not** the base
RxPD ToA field. The [8897 card profile](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_pcie.c#L77-L84)
declares no 11mc support. Do not infer a ranging clock from the shared
descriptor layout.

For a narrow counter, two independent hardware latches must supply the
same period and nonzero reset generation, and bracket this specific
descriptor in an already extended device clock. Keep both edges of the
accuracy interval together through wrap. Select the first lower edge
strictly after the left latch; the entire interval must end before the
right latch. The 131.072 ms maximum bracket is shorter than even one
32-bit nanosecond period. A missing extension, domain change or counter
restart between the two observations disqualifies the prediction.
Neither a dequeue timestamp nor the peer's clock can create a latch.

The receiver derives the field offset from the
[NXP management layout](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L724-L746)
and the [16-byte action header](https://github.com/seemoo-lab/owl/blob/master/src/frame.h#L26-L53).
In this narrow profile it requires a complete, unfragmented broadcast PSF
or MIF from the bound sender, the AWDL cluster address and the reviewed
[protocol version](https://github.com/seemoo-lab/owl/blob/master/src/version.c#L21-L23).
The sender's two clock fields are not local timestamps. The next window
and master must both name the home channel. This is a conservative filter,
not a claim that all Apple peers stay on that channel. A matching source
address is not proof of peer identity.

The [arrival test](../tests/peer_arrival.inc) varies all 256 values of
the first eight header bytes individually, checks 93 shorter bodies with
internally consistent lengths and repeats with zero and all-one sender
clocks. The [schedule test](../tests/peer_radio.c) checks every value of
both channel fields and the reserved byte, including a sequence that
would otherwise match channel 149 despite announcing 44.

Two independent hardware observations must bracket the arrival on the
same association and correlate that clock with the station clock. At most
131,072 us may separate them. Both projections must overlap, their union
must fit in 1,000 us, and the confirming observation must precede the next
sample. Neither the metadata nor these clock pairs have been obtained on
the Surface. The fixture uses different simulated clocks, checking all
65,536 unit/flag combinations for each resolution and every shorter buffer.
The updated binding-18 ASan/UBSan run additionally checked 49,158
synthetic narrow counter readings near wraps in both units, including
large extended clocks and failed brackets. The ring exercised both
widths, a reset, an invalid period and a mid-pair width change.

The [integrated fixture](../tests/peer_radio.c) ran 1,024 pair attempts
with 1,664 simulated completions and 192 accepted single-use projections.
It checked every 16-bit counter and every 16-position channel mask,
including wrap, conflicting schedules, overlapping 6 GHz channel numbers,
changed station associations and expired observations. Run the same
`tools/check_peer_build.py` command as above. The tests use generated
timing records only. This does not add an `awdl0` port to any boot.

### Local Apple schedule

On 24G720 the synchronization channel request occupies 400 bytes.
The [older header](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/include/Airport/apple80211_ioctl.h#L1005-L1023)
has the same total size but describes a different array. Independent
checks of the installed peer manager and Broadcom reader agreed with
the [Sequoia Intel implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L544-L555):
byte 5 is the count (1 to 32), entries start at 12 with stride 12,
and the first channel number is at 16. The period in windows is count
times (step + 1) times (duplicate count + 1). The [checker](../tools/check_peer_build.py)
pins the two readers and six user-request envelopes to the recorded build.
SYNC_PARAMS and SYNC_STATE require 24 bytes each, not 20 and 8. Do not
cast either to the old declaration. A length check is not evidence for
the fields or even the size of an internal protocol argument.

[PeerTimeline.h](../radio/peer/PeerTimeline.h) tests only a generated
16-entry, four-window, 20 MHz profile with no repetitions. It requires
a separately bounded local window, a live owner revision, unchanged
association and an active station channel on the current Marvell country
plan. It intersects local and remote time on one continuous clock. Neither
the remote counter nor the arrival of a configuration request establishes
the local phase. It has no registration, channel switch or send operation.

The [integrated test](../tests/peer_timeline.inc) checked every 16-bit
mask and local counter, an unaligned input, every shorter length, flags,
country change, channel restrictions, one-nanosecond deadline overrun,
schedule retirement and reconnect. The firmware, peer, owner revision
and local timing were simulated. No Apple sequence has been received by
this driver. Obtaining reliable timing and coordinating a real synchronized
peer remain prerequisites for a two-way AirDrop test.

#### Mixed channel sequences

Rejecting an entire local sequence because an **unselected** slot
names another 20 MHz channel can discard usable windows. The
[decoder](../radio/peer/PeerControl.h) also recognizes non-home
positions in the 36 to 48 and 149 to 161 groups (spacing four),
with the existing 5 GHz flags. See the
[operating class reference](https://github.com/torvalds/linux/blob/v6.12/net/wireless/util.c#L2008-L2015)
for the 20 MHz channel sets. The native control record has Apple
flags, not an on-air operating class field.

In builds through Clock only a matching entry for **6, 44 or 149**
can contribute to the home mask. A schedule alternating 36 and 44 can
have usable positions on 44. Only [Home](#home-channel-36) can also
use positions on 36 when already associated on 36.
There is no channel switch, permission to transmit
on a new frequency, change to the Wi-Fi join list or proof of an
iPhone presence. Active-channel and country checks still apply.

The [host test](../tests/peer_timeline.inc) checks every combination
of the low channel and flag bytes, every single-bit change across
the active portion of the record, and every local counter with only
the final position on the confirmed channel. Recognizing other
entries must never turn them into home positions.

#### Synchronization control records

The [control adapter](../radio/peer/PeerControl.h) consumes six generated
little-endian records. The checker also pins twelve field readers, setters
and master-selection routines on 24G720. The [older definitions](https://github.com/laobamac/itlwm/blob/83c423ec5e9791d4f0a5a42cc97e98133642230a/include/Airport/apple80211_ioctl.h#L1039-L1050)
are too short. The [AX210 example](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L3173-L3213)
is a layout reference, not evidence of support on the 8897.

| Input | Bytes | Deliberately narrow accepted profile (version 1) |
| --- | ---: | --- |
| Sync enabled | 12 | Word at 8 is one; zero revokes everything except the revision counters |
| Sync parameters | 24 | 16 TU at 4, 8, 12; bounded nonzero period at 16, unused for timing |
| Sync state | 24 | Role one, master at 8, nonzero byte-sized mode at 16, no warm-up or other flags |
| Presence | 8 | Four windows |
| Master channel | 8 | Current social channel of both the AP and bound peer |
| Synchronization channel sequence | 400 | 16 entries and four windows per entry, including the station channel |

Unused positions after the 16th channel are not retained. Other unknown
fields including the last parameter word must be zero. For
the four parameter words only, all ones can preserve a previously
validated value. Partial profiles, changed association or peer epochs,
and disagreement with the master from the two observed windows cannot
arm a grant. A master need not be the source of a data frame. Even
identical control updates withdraw queued grants. These are conservative
test constraints, not general Apple protocol requirements.

[Tests](../tests/peer_sync.inc) cover all 720 control orders, 125 wrong
scalar lengths, reserved bits, unsupported roles, address changes, power
loss, disable and replay. The 2026-12-15 binding-12 run passed all six
[typed setters](../radio/peer/PeerSetters.hpp), 544 malformed request
envelopes, 18 stale owner updates, and all 27 MLAN units under ASan
and UBSan. Use `--slow-host` with `tools/check_peer_build.py` to allow
longer compilation and host test wall times without changing the radio
deadlines. This does not register an Apple interface, elect a
master, negotiate with a phone or program a firmware clock. No real
Apple control stream or usable AirDrop transport has been observed.

#### Reading the current timing agreement

The [typed readers](../radio/peer/PeerGetters.hpp) require a writable
envelope independent of the setter. The six GET sizes on 24G720 match
their SET sizes; the presence-mode length check is at a different
offset. The checker pins all twelve methods individually. These sizes
apply to the reviewed request path, not arbitrary internal pointers.

The [MLAN reply](../radio/peer/PeerAnswer.h) is deliberately narrower
than a general configuration getter: only report a complete agreement
inside the usable overlap for this association. Require the original
control and window revisions before and after clock reads, and recheck
the power, slot, address, country and active station. It generates
clean records from accepted fields. It never returns the original
caller buffer, the keep-existing sentinel or the unused schedule tail.
For comparison, see the [Intel timing getters](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp).

Require the same reply serial and original writable span even **after**
the final worker callback. A revoked or replaced operation cannot write
to the caller. The final local receipt check never invokes the worker.
Under ASan and UBSan the [fixture](../tests/peer_answer.inc) returned
all six generated replies, rejected 2,490 wrong or stale output envelopes and
150 stale agreements (including 72 in-callback changes), and preserved
the caller's output on failure. Both the unoptimized run and the full
27-unit optimized build passed. These are synthetic, serialized calls.
They do not show that macOS has issued them or that a peer is present.

#### Virtual interface handoff

On 24G720 the virtual-interface creation request checks for **32
bytes**. The [ABI check](../tools/peer_layout.py) pins the request
handler and checks every relocation in a separate x86-64 object for
[OrchardPeerInterface](../radio/peer/PeerVirtual.cpp). All 563 virtual
slots resolve by exact ownership and method signature: 495 inherited,
68 local including the twelve timing methods. All 538 undefined symbol
names occur in the reference kernel. This is not proof of export,
loading or runtime compatibility. The object has no service personality.
The [Intel interface lifecycle](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L2779-L2929)
is a comparison, not a Marvell firmware implementation.

The [creation path](../radio/peer/PeerCreate.hpp) accepts only role 6,
version 1, the independently observed secondary MAC, a blank return
field and a writable envelope. It needs two consistent
[worker observations](../radio/peer/PeerRegistrationWorker.h) less
than 100 ms from the original request. These bind the same controller,
address generations, association, BSSID, channel and probe. While the
owner holds both ports, [BSD inspection](../radio/peer/PeerBSD.hpp)
checks the roles, indices, link addresses, interface prefix and actual
unit. Only the assigned name is returned, and only after commit. A
failed attempt must release its own hold, not detach an existing port.
The final port and registration review can call back into the host.
Recheck the original writable span and all input bytes **after** that
review, then consume the claim and return the name without callbacks.
Do not return the same claim to a second creation request.

The [host fixture](../tests/peer_create.cpp) exercises two simulated
unit assignments and rejects 147 mutations per matched association.
The installed station still returns unsupported for this request.
Neither an isolated subclass nor a name is sufficient for AirDrop.
The next section describes the isolated owner build. No live attach,
simultaneous Marvell address operation or peer traffic is established.

#### Command routing

Run `python3 tools/peer_dispatch.py` on the pinned 24G720 collection.
The [offline check](../tools/peer_dispatch.py) verifies 60 entries across
the legacy, external and internal GET and SET tables, including expected
empty entries. It checks the individual command and final virtual slot
in 16 typed operations: creation, six timing pairs and three template setters.
The 32- and 40-byte virtual BSD envelopes use a different route from
internal Skywalk calls. The legacy tables lack the six timing pairs.
Do not use a header's fallback ioctl size as evidence of a valid span.

The isolated interface checks the specific command before and after
callbacks. A refused update retires the agreement. None of these
checks grants access to the address in a request header. A runtime
owner must still supply a verified kernel buffer with the correct
direction, lifetime and exact length. The checker sends no requests
and cannot establish that macOS has called the driver.

#### Sync frame template

Request 151 on 24G720 has **one internal setter**, slot 542. Neither
the external and legacy tables nor the internal getter provide a route.
The peer manager prepares a 16-byte descriptor with a zero first word,
length at byte 4 and a separate temporary buffer at byte 8. The
[Intel comparison](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L3372-L3395)
also distinguishes this data from a complete frame. The comparison
does not establish a buffer lifetime or a Marvell transmit command.

The isolated [template holder](../radio/peer/PeerTemplate.hpp) accepts
only a normalized value supplied by the gated owner. It checks the
lengths of the [tagged fields](https://github.com/seemoo-lab/owl/blob/master/src/frame.h#L56-L85)
within 512 bytes. It rejects duplicate types, fragments, timing fields,
channel sequences and unknown types. Service parameters and data path
state remain opaque beyond minimum lengths; this does not interpret or
authorize their contents.

Only a descriptor made by that holder can meet the typed setter.
Neither address from an external caller is dereferenced. The
[owner](../radio/peer/PeerOwner.inc) checks the original bytes and both
ports again on return. A successful call permits one local copy for
less than 100 ms, not a transmission. A new update, failed replacement,
timing change or withdrawal retires the copy. The
[host fixture](../tests/peer_template.inc) uses invented records.
There is no live Apple buffer owner, radio advertising or peer discovery
in this test. Normal Wi-Fi and the [automatic USB path](FUSION.md#station-or-board-audit)
do not include this object. Selecting the manual audit path with A
does not enable AWDL either.

#### Primary discovery messages

The original USB and internal drivers do **not** advertise to iPhones.
The reviewed 24G720 collection has three distinct internal-only template
routes. There is no corresponding external or legacy table entry.
The [checker](../tools/peer_dispatch.py) also compares the primary
message builder, both setters and the receiving driver methods.

| Request | Driver slot | Format in the isolated peer build |
| --- | --- | --- |
| 149 | 541 | One immediate broadcast master indication |
| 151 | 542 | Sync template, not a master indication |
| 225 | 550 | One scheduled broadcast master indication |

For 149 and 225, the local Sequoia producer uses a 1,200-byte limit.
The consumers load a 16-bit length at +40 and a **pointer**, not inline
bytes, at +48. This agrees with the
[Intel reference](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L3396-L3429).
Do not cast the older packed header to an array or infer pointer validity
from an address range. The shape is not proof of a buffer lifetime.

The [message formats](../radio/peer/PeerPayload.hpp) and
[shared holder](../radio/peer/PeerTemplate.hpp) accept only bounded,
normalized values. The first profile accepts the broadcast destination,
profile word 6 and a context matching the local peer address or AWDL
cluster. It does not infer the meaning of those six bytes. The immediate
route requires zero scheduling fields. The scheduled route requires a
nonempty bitmap and an offset inside one 16 TU interval. Repeated service
response fields are possible; their contents are opaque. These are local
limits, not an assertion that all Apple messages meet them.

The caller must supply a fresh station and peer, and hold the controller
gate. The recipient must consume the exact descriptor from that slot,
on the correct method. A sync record and an indication may coexist;
timing updates and withdrawal retire both. The
[tests](../tests/peer_indication.inc) use invented fields and never
transmit them. This still needs a trusted producer of the normalized
input, device clock and second-role evidence, a supported transmit
path and a real transfer in both directions. No device names, addresses
or contents from this Mac are logged.

#### Local discovery timing

The [timing builder](../radio/peer/PeerAnnouncement.h) is for the isolated
MLAN worker, not the installed station. It produces just two elements:
synchronization parameters and a separate channel sequence. It cannot
issue a clock read, set a channel, start a radio, return an interface name
or send a frame. Neither element is an entire PSF or MIF.

The source of the channel list is the **local 400-byte agreement**,
not a packet from another device. Check all 16 positions. Require the
same eligible home channel throughout; channel 6 uses operating class 81,
44 uses 115 and 149 uses 124 for this 20 MHz subset. Never advertise an
infrastructure gap as an available home slot. The field order and
countdown convention can be compared with
[OWL's layouts](https://github.com/seemoo-lab/owl/blob/master/src/frame.h#L87-L123),
[transmitter](https://github.com/seemoo-lab/owl/blob/master/src/tx.c#L89-L130)
and [local counter](https://github.com/seemoo-lab/owl/blob/master/src/sync.c#L30-L49).
The profile flags are an interop hypothesis, not a macOS contract.

Require the existing pre-guard edge, six committed timing fields, two
station reads, four phase observations and matching unwrapped local
ordinal. Account for the whole edge interval and outward-rounded drift.
Both extremal start times must indicate the **same** 1,024-microsecond
unit. Reject a window without room for the remaining cost. Validate the
session, publication serial, association, country plan and live slot on
both sides of the local scheduler reads. Build twice, parse the results
with the receive decoder and compare before returning anything.

The [worker test](../tests/peer_announcement.inc) exercises the actual
patched MLAN control path with host clocks. It does not measure firmware
queue latency. A callback timestamp or a queued packet is **not** a
bound on the first transmitted bit. Validated device timing, an owned
Apple message, two simultaneous firmware roles and real peer traffic
are still needed. The normal, work and audit drivers are unchanged.

#### Second address check

An interface number may arrive after the first 100 ms readback is
already stale. **Do not lengthen that window.** On the first connection
only, keep the original completed GET requests alive, wait for a verified
BSD attachment, then use [a second fixed mailbox](../trials/peer-renew.patch).
The [worker](../radio/peer/PeerWorker.h) replaces the active slot once
under the connection lock. An old callback cannot complete a new GET.
Both mailboxes remain owned until worker and command teardown. A
disconnect, cancelled original check or change in the adapter, either
generation, station, secondary address, BSSID, channel or association
invalidates the handoff.

The [C++ adapter](../radio/peer/PeerRenew.inc) only copies immutable
results after publication by the MLAN worker. It checks continuous
boot time, not wall time, against the start of the new three-command
sequence. There is no synchronous call from the Wi-Fi command gate
into an MLAN command. A record can never authorize a transmit.

The simulated BSD delay was 500 ms. The PCIe fixture handled 138 GETs,
rejected 57 stale completions, completed three fresh triples and drained
24 interrupted checks. It rejected a third attempt and expired the renewed
record at 100 ms. This tests ownership and timing, not firmware behavior.

#### Controller integration

Two separate x86-64 relocatable objects are built from the checked
binding-12 source. The [controller patch](../trials/peer-owner.patch)
applies only to a new temporary source tree. No firmware, module entry
point, kext, load request or startup call is produced. Its
[registration owner](../radio/peer/PeerOwner.inc) is inactive until an
independent owner supplies an actual MLAN context, verified request
spans and a way to schedule and complete the original Apple operation.
It does not advertise AWDL support.

1. Prepare an AWDL Skywalk object and two distinct registration records
   on the Wi-Fi gate. The [BSD client](../radio/peer/PeerPort.inc)
   is separate from the station. Only the network worker may claim it
   and only once. Registration is asynchronous.
2. Apple's [network controller](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkController.cpp#L885-L917)
   normally selects the controller or its output queue. Override both
   initial and subsequent handler assignments. The down interface drops
   all output. Only an independently enabled peer in the isolated build
   can use the [peer output path](#peer-output-path). Accept only
   [peer flag changes](#peer-input-path), never an interface command
   that could bring up or change the station. The
   [hidden interface property](https://github.com/apple-oss-distributions/configd/blob/main/SystemConfiguration.fproj/SCNetworkInterface.c#L4020-L4045)
   is limited to this new client.
3. BSD [starts with the controller's address](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L2074-L2105).
   Require a different, down, private interface. On this interface
   alone, accept the independently observed address or replace a copy
   of the station address with the secondary address and read it back.
   Never accept an unrelated address or change the controller MAC.
4. Observe the actual port, renew the address evidence and only then
   accept the 32-byte request. A call before readiness or after expiry
   does not return a fabricated name. A real system may not retry.
5. On shutdown, close admission first. The interface cancels the
   active call and withdraws the timing agreement once, even when the
   BSD port is still attached. The owner retires its stored record
   without scheduling a second cancellation. Finalize the bound ifnet before
   requesting asynchronous termination off the Wi-Fi gate. Retain the
   objects until the data link, network open and registry parent are
   all gone. A concurrent attach or failed finalization prevents release.
   A later drain can finish without exposing the peer again.

[The link check](../tools/peer_controller.py) compared 1,458 station
slots and 903 peer slots against the separate builds. Only station
slot 546 changed from an inline unsupported stub to the typed creation
handler. All 930 original dependencies were retained, 127 additional
system names were found and the firmware symbol stayed unresolved by
design. Symbol presence does not establish a usable kext export.
With identical kernel flags the binding-12 reference has two warnings.
Applying the same compact station changes to the isolated controller
reduced firmware upload from 2,680 to 120 stack bytes and the station
connection worker from 2,296 to 136. The checker rejects a new frame
warning over 2 KiB and measures both functions against 512-byte limits.

In the original ASan/UBSan build the [port test](../tests/peer_port.cpp)
exercised four lifetimes, eight setup and 33 attachment failures. The
[owner test](../tests/peer_owner.cpp) exercised two successful claims,
16 interrupted setups, 26 rejected claims and two duplicates. The shipping interface,
Bluetooth and the native Wi-Fi picker were not modified. Real activation
still needs firmware and scheduling evidence, validated callbacks and
an attended Apple-device transfer in each direction.

#### Timing replies across the two queues

The [worker patch](../trials/peer-publish.patch) withdraws old answers
before MLAN runs. Only the owner of the main-processing token follows
adapter pointers. It checks both completed registration probes, the
current station, peer and window before [publishing](../radio/peer/PeerPublish.h)
all six normalized replies together. The last usable time is the end
of the shared window less the worst-case operation budget. A new
window must supply its own clock evidence; a renewed registration
alone cannot keep the old window alive.

The [record](../radio/peer/PeerPublication.h) lives in the second
probe until both queues drain. Neither side waits for the other.
If busy, the reader fails or the publisher withdraws and skips this
pass. The [gate](../radio/peer/PeerRenew.inc) verifies the host,
generation and probe history around its continuous clock read. The
[getter](../radio/peer/PeerGetters.hpp) requires the same publication
serial and field after the final caller-span check, before copying
to the caller. Even replacing the agreement with identical bytes
invalidates the old ticket. Clock reversal, expiry, link loss or
policy withdrawal closes the gate. This is read-only and grants
no transmit permission.

The [host fixture](../tests/peer_gate.cpp) runs the actual gate code.
The [worker tests](../tests/peer_publish.inc) inject 52 interruptions
over 13 clock reads. The [two-thread test](../tests/peer_threads.inc)
checks 600 ordered handoffs (200 unchanged, 200 revoked, 200 replaced)
then races 16,384 attempts per queue. Run the binding-12 checker normally
for AddressSanitizer and UndefinedBehaviorSanitizer, and separately with
`--thread-sanitizer` for race detection. These tests use synthetic peers
and windows. They do not supply a trusted Apple request span, a source
of real peer timings or a working AirDrop link.

#### Timing updates across the two queues

**A queued SET is not a successful SET.** The Wi-Fi gate cannot change
MLAN state directly, nor can it wait for the worker while holding the
gate. In the isolated build each renewal owns a [single request slot](../radio/peer/PeerChange.h).
The slot carries no borrowed buffer and no user address.

1. The [worker](../radio/peer/PeerApply.h) must first bind an independently
   projected peer inside the current home interval. It checks both
   registrations, the association, master, radio state, country and
   remaining budget. Only the current channel (6, 44 or 149) is eligible.
   A target is not an authorization to send.
2. A trusted caller must supply an independently bounded request before
   final dispatch. The [owner](../radio/peer/PeerOwner.inc) copies only
   the active fields, withdraws the old replies and schedules MLAN. Of
   the 400 channel bytes only 204 are active. The rest are zeroed.
   A one-use ticket identifies this operation, not just its contents.
3. Under the main-processing token, after pending events, recheck the
   clock and station on both sides of the change. Only one policy
   revision may be consumed. Rechecking a completed update never
   applies it again. Reads, scheduling and data delivery are blocked
   until confirmation. Disconnect or a failed check cancels the change.
4. Only after `OrchardChangeCanConfirm` may the original caller present
   that ticket to the [typed setter](../radio/peer/PeerSetters.hpp).
   Recheck ownership, span, contents, deadline and ticket before
   reporting success. A later identical request cannot stand in for it.

The [order tests](../tests/peer_change.inc) cover all 720 permutations
of six settings (4,320 changes), 20 rejected handoffs, ticket exhaustion
and 26 clock interruptions. The [C++ fixture](../tests/peer_gate.cpp)
passes six updates and a disable through the actual MLAN main loop and
interrupts 25 gate checks. Both sanitizer builds also exercise 256
threaded applications against 16,384 concurrent queries.

The tests supply the outer caller and observations. The pinned dispatch
tables do **not** establish that Apple provides an asynchronous owner
before the synchronous setter, or that a failed call will be retried.
No live caller is connected, no firmware behavior is inferred, and
this is not evidence of an AirDrop transfer.

#### Gate lifetime

The isolated controller takes one [call record](../radio/peer/PeerCall.hpp)
per controller, pinned until teardown. The trusted dispatcher must hold
the Wi-Fi gate and verify a kernel buffer's origin, direction and exact
length before opening the scope. This class does not authenticate a
request, allocate or pin memory, or accept a userspace address.

The request must match the controller, both port generations, initial
association, registration, timing field, span and use. A reply cannot
authorize an offer; a confirmation needs the original MLAN ticket.
Only one receipt can be issued per scope. Rechecking that receipt
does not create a new one. Consume it after the last callback, before
returning a result. Closing or cancelling clears the borrowed pointer.
The next call has a different serial even if the storage is reused.
This is a gate-only operation, not a lock shared with interrupts.

The [controller tests](../tests/peer_owner.cpp) cover all six fields
in each direction, stale generations, same-buffer reuse, duplicate
receipts, nested calls, cancellation and single-use completion. The
typed fixture exercises reply revocation at the last confirmation.
The production Apple dispatcher and an on-device peer remain untested.

#### Controller-owned timing records

The [registration owner](../radio/peer/PeerOwner.inc) can now carry a
timing request across a worker turn without keeping an Apple buffer
address. A trusted caller must first normalize the kernel record and
authenticate its origin. This is an internal gate API, not a user client.

* `submit` checks the field and exact wire length, then copies the active
  bytes into the controller's eight-byte-aligned storage. The 400-byte
  sequence keeps only the 204 bytes used by this implementation; the tail
  is zero. There is one outstanding change per owner.
* `complete` returns waiting while the worker owns the change. Only its
  original owner, station and peer registry IDs, serial and worker ticket
  can complete it. `abandon` withdraws the change. Neither path spins
  inside the Wi-Fi gate.
* `read` and the last stage of `complete` call the six
  [typed getter/setter pairs](../radio/peer/PeerInvoke.hpp). Success
  requires a consumed receipt, not just a successful return code.
  A failed read does not publish partially filled output.

Recheck both port identities as the last typed callback returns. A
finished setter cannot stand in for a live port pair. Cancel the timing
agreement if the pair changed and leave the caller's output untouched.
The [controller fixture](../tests/peer_owner.cpp) tests 66 transactions,
including a replacement at the last callback, delayed completion,
cancellation, stale owners at a reused address and a method returning
success without consuming the receipt.

The [combined test](../tests/peer_handoff.inc) keeps the simulated Apple
ports but uses the driver's [receipt methods](../radio/peer/PeerReceipt.inc),
registration owner, C++ worker callbacks and the MLAN command loop. It
publishes the second port before asking MLAN to renew the first readback.
Each of twelve registrations completes six changes and six reads. The
test clears the source after submitting, requires a waiting state before
the main loop runs, and rejects a second completion of the same operation.
Six runs expire normally. Six replace a port while returning a getter;
none of those outputs is released. All 72 subsequent reads fail. This
does not authenticate an incoming Apple request, create a physical peer
or demonstrate an iPhone transfer.

#### Schedule ownership in the queue

The [test-only adapter](../radio/peer/PeerOpportunity.h) keeps a copy of
one peer prediction, one independently bounded local window and the
400-byte channel request. No packet retains a pointer to the caller's
storage. A new revision replaces the old state even for identical times.
A rejected update revokes the previous state; the high-water mark
survives withdrawal, reassociation and interface teardown. Replaying a
revision or reaching the maximum value cannot reopen it.

The window owner can no longer pass an independent sequence to the
queue. Capture the nonzero policy counter after all six controls and
**before** measuring the local phase. Each control replacement, even
an identical one, invalidates the phase and the queued slot. An
unsuccessful attempt still consumes the proposed slot revision. The
separate counters survive withdrawal and never wrap.

The [encoder and queue](../radio/peer/PeerTransmit.h) now require the
installed revision. They recalculate the overlap and check the station's
current country plan. A queued frame must still match the complete slot,
peer and remaining time budget. The [MLAN experiment](../trials/peer-tx.patch)
repeats the check after the optional accounting callback and before
transport. It cannot cancel packets already submitted to firmware.

The clock fixture exercised admission just before and at opening, the
last eligible instant and one nanosecond later. The [queue fixture](../tests/peer_tx.c)
rejected fifteen changes at each of four handoffs (60 cases), preserving
the ordinary station packet each time. The complete 27-unit build and
sanitizer tests passed. This is serialized host simulation. A live owner
must synchronize scheduling with queue access, retire schedules on power
and policy changes and measure actual dispatch-to-air latency. There is
no installed transmit path or AirDrop transfer result.

#### Measuring a local window

**2026-12-17, isolated host test.** The [local clock bridge](../radio/peer/PeerPhase.h)
does not take proposed opening and closing times from the caller. It
needs an independent, synchronized **local** scheduler reporting its
generation and unwrapped window ordinal. The [combined test](../tests/peer_prediction.inc)
still simulates that source and the device. The ordinary Marvell station
and the Kingston profiles have no such source. A remote counter, Wi-Fi
association or the time an interrupt arrived cannot stand in for it.

After all six settings are committed and the predicted remote interval
opens, bracket each of two additional station GETs with local scheduler
observations. The first two observations must agree. The second pair
must agree on exactly the next ordinal, even across a 16-bit wrap.
Keep the same association, prediction, owner, master, country, policy
and synchronization generation throughout. Each command must drain
before its concluding observation. Do not reuse the command storage
or tokens from the remote prediction.

For station clock values `A` and `B` in microseconds, the local edge
lies between `A` and `B + 1`. Reject a bracket wider than 1 ms.
Open no earlier than `B + 1` and close no later than `A + 16384`,
subtracting time at **both** ends for guard and outward-rounded drift.
Project those limits to continuous time with both GET uncertainties,
then intersect with the prediction and channel plan. This cannot
extend a remote deadline or authorize a retune. The owner must retire
the window if its clock or synchronization changes.

An early version accepted a pair 400 microseconds apart at an unrelated
station epoch. The pair was internally consistent. Both samples must
now also agree with the last station calibration from the prediction.
The [queue tests](../tests/peer_phase.inc) cover that regression, ordinal
wrap, a repeated identical setting, stale association, delayed and
replaced readings, token overlap and the exact maximum bracket. Eight
valid cases and 33 refusals passed with the 8,000 boundary checks.

**MLAN worker.** The [worker](../radio/peer/PeerPhaseWorker.h) now
owns the last two requests. Its [storage](../radio/peer/PeerPhaseIO.h)
lives with the probe, separate from the four anchor and two calibration
requests. Completion can claim only the active address and must release
it before another sample. Neither a late completion nor cancellation
permits reuse. Inside the worker, check for drained commands without
holding a queue lock over a clock read or submission.

The worker samples the local ordinal before and after each GET in
separate dispatches. An unchanged ordinal between GETs waits for the
next wake, for at most one millisecond from the first request. A new
generation, lost synchronization or departure from the approved channel
invalidates the proof. A four-TU guard applies at both ends. The clock
reader is an internal dependency, not a radio command or a user-supplied
callback. With no reader the worker cannot establish a window.

Four valid windows ran through the MLAN command and interrupt code with
simulated device replies. For **each** new request, the test disconnects
the station, changes the ordinal, changes generation, removes the reader,
delays the response, reports failure or corrupts the tag in separate
runs. All 14 runs discarded the pair and refused a repeated completion,
without publishing a window. The 252 additional input frames are test
data, not iPhone traffic.
This is not evidence of a synchronized local radio, an Apple peer
interface or an iPhone transfer.

#### An aligned local clock

There is a timing problem with looking for a local transition only
after opening the remote interval. A synchronized edge can occur
*before* the remote opening guard. The next edge is then outside
the same 16 TU interval. The earlier host scenario advanced its local
counter inside the interval. That exercised an offset clock, not an
aligned one. See the [OWL clock model](https://github.com/seemoo-lab/owl/blob/master/src/sync.c#L30-L63)
and the [Intel follower](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L825-L853)
for the distinction between an extended period and an individual window.

The [early observer](../radio/peer/PeerPrediction.h) can instead
read a **separate synchronized local scheduler** on main-worker
turns between calibration and the opening guard. No firmware request,
control operation or grant is made by a clock read. The lower bound
is the time **before** the last read of the old ordinal. The upper
bound is the time **after** the first read of its successor. Include
both read durations in the 1 ms maximum. Require unchanged master,
association and generation. Check the old low word against the observed
counter, never set the local clock from it.

After the guard, require all six new control commits with no duplicates.
Both fresh station GETs now have to remain inside the **same** new
local ordinal. Use their forward projection as an additional limit, never
to backdate the edge. The [boundary check](../radio/peer/PeerBoundary.h)
uses the latest opening and earliest closing, four TU at each end and
drift rounded up over a full period. The original remote interval,
permitted channel, worst-case duration and current lifetime still apply.
There is no permission to change channel.

The [host timing tests](../tests/peer_boundary.inc) cover 11,000
drift and interval combinations. In the [worker test](../tests/peer_prediction.inc)
the aligned local counter follows elapsed time through an edge 200
microseconds from each reading. Two aligned and two offset windows
completed with simulated clocks. Each path also received 14 interrupted
GETs. Ten more pre-guard scenarios, including a missing reader,
generation changes, a clock reversal, and a mismatched counter,
retired before any local GET or reply. These used 220 additional
synthetic frames, including the lead and trail callbacks.

Early observations depend on worker turns: a single wake at the remote
opening cannot supply the earlier readings. The [quiet station
path](#waking-after-clock-calibration) below requests earlier turns when
an independent reader is bound. No synchronized scheduler is installed
on the Surface, and no network traffic was generated by these tests.

#### Receive queue timing

**Offline only.** The [receive check](../radio/peer/PeerIngress.h) stamps
host time and a non-reusable schedule revision at PCIe dequeue, before
MLAN publishes the buffer to its worker. Clear both stamps on reuse.
Only peer data takes the extra time sample. At the receiving callback,
recheck the peer, both port generations, association, regulatory policy,
home channel, local/remote overlap and remaining budget before and after
copying. Drop the private copy on a late failure. This uses the same
conservative cutoff as transmit, not a measured receive latency.

The [ring test](../tests/peer_ingress.inc) links all 27 MLAN units,
including the PCIe ring refill, `mlan_rx_process` and STA receive code.
It uses a 32-slot ring and one spare buffer, synthetic frames and
simulated register, mapping and host callbacks. It holds the worker
on 256 ordinary iterations and all 17 failure cases. 3,072 peer frames
and 1,024 station frames passed. All 17 changed cases failed, including
clock failures, a country change and a same-address schedule replacement.
One stale association was rejected before the host callback. There were
4,112 callbacks and 4,113 single buffer releases; ASan and UBSan passed.

**Additional offline management frames (2026-12-14):** a test-only
receive wrapper takes a single sample before descriptor removal, then
runs the existing MLAN worker. A serialized slot retains decoded timing
and identity fields, not a packet pointer. After release and overwrite,
the second clock observation consumes that slot, even on failure.
It must still match the station, AP, peer, both generations, association,
channel and country. Of 80 generated records, 64 succeeded, six were
rejected at intake and ten at confirmation. All 80 buffers were released
once, none reached the data callback and no slot could be reused without
a fresh sample. No running controller contains this test wrapper.

This bounds **host queue residency**, not when a packet was on air.
The simulation serializes policy changes. The actual host still refuses
secondary data, and there is no AWDL registration or Apple delivery path.
A live owner would need independent synchronization, on-card address
and filtering evidence, and a verified transport before attempting that.

#### From two arrivals to one worker target

**Bindings 12 and 18, host experiment, not an AirDrop service.** The
[isolated patch](../trials/peer-prediction.patch) saves the host buffer
capacity and connects the [prediction](../radio/peer/PeerPrediction.h)
to MLAN before descriptor removal and at the main worker's drain point.
It does not authorize an address. The later [action filter](#action-filter)
is a separate, required step on this isolated path. Run
the [peer build check](#peer-interface-isolation-experiment) on the
source for each binding, once with `--slow-host` and again with
`--slow-host --thread-sanitizer`. The build drops all changes when its
temporary directory goes away.

1. A serialized owner must explicitly select the peer after both address
   readbacks, in the same association. One renewal owns one attempt, and
   remains allocated until the workers and callbacks drain. A packet
   cannot create an owner or choose its dispatch budget. RX requires
   the exact 4 KiB allocation profile and captures only copied fields.
2. Outside both workers, confirm each observation using two independent
   receive-clock latches. A later frame cannot replace a pending one.
   After the second confirmation, a fresh pair of station clock commands
   must drain before projecting a home-channel window. These samples
   cannot be repurposed as the receive-clock latches.
3. An early main-loop call leaves the prediction pending. A later
   dispatch must already be inside the interval and have sufficient
   time left. No spin, timer or retune is requested. Recheck the clock,
   registrations, country, channel, policy and lifetime on the way into
   the change lock and again before publishing a target. Disconnect
   retires the prediction even if an earlier callback resumes.
4. Only the worker's original prediction can supply the remote window.
   The six local settings, confirmations and independently bounded local
   period are still necessary. A target alone permits neither a timing
   reply nor data transmission.

The [integration test](../tests/peer_prediction.inc) runs the secondary
startup and both address triples, RX ring, actual STA and main loops,
station GETs and the C++ timing gate. It overwrites each of 778 returned
buffers, covers 43 failed cases and the final admissible nanosecond,
and completes twelve independent sets of six settings and replies.
Each clock pair follows the current renewed probe, not a reused test
index. A pair numbered for a previous registration must fail. A
policy replacement during the final clock read originally armed an
obsolete target. That regression now has an explicit check.

Card replies, clock correlations, owner dispatch and local timing are
synthetic. The [GPIO report](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L4140-L4153)
describes a pin event relative to beacon time, not the device clock
of an individual receive descriptor. No GPIO, monitor mode, peer
discovery, network change or over-the-air transmission is involved.
The test cannot establish a live Apple control caller, usable timestamps,
an `awdl0` interface, AirDrop or Universal Clipboard.

#### Clock requests on the MLAN worker

**2026-12-16.** The [host](../radio/peer/PeerRenew.inc) can now ask the
[worker](../radio/peer/PeerClockWorker.h) to calibrate after two confirmed
arrivals. Neither RX nor an IOCTL completion can initiate this. The
[patch](../trials/peer-clock-worker.patch) is confined to the isolated
build. It routes two fixed request addresses separately from the station
clock and the two address readbacks. Keep the entire renewal alive until
the last callback and transport cleanup, even when a disconnect has
already retired the prediction.

The main loop checks the association, channel, policy, time and command
queue before each GET. A pending mapped station measurement stops the
attempt. A busy queue or identical clock tick waits for a separate worker
pass; a new pending command returns to MLAN's normal dispatch. The first
sample must postdate confirmation, not the worker's later progress checks.
The second reply must drain before projection. A valid projection is not
permission to transmit.

The host fixture covers both immediate and deferred second reads. It
tests an interrupted host dispatch, competing station ownership (binding
18) or changed policy (binding 12), a wrong command tag, firmware error,
late return, disconnect, cancellation, reassociation, swapped token and
cancelled command. It also offers foreign, duplicate and wrong-slot
completions under the real command lock. The card, independent latches
and explicit caller are still test inputs, not evidence that 8897
firmware provides usable peer timestamps.

#### Combined-boot peer build

**2026-12-16.** The same experiment now builds against the mapped
binding-18 station used by `all.cfg` and `fusion.cfg`. This is a
**host-side test**, not a new driver on the Kingston. Use the reference
checkout from [peer isolation](#peer-interface-isolation-experiment).
Set `FUSION_SOURCE` to the private source directory printed by
`bash scripts/build_marvell.sh native-fusion`.

```sh
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
python3 -B tools/check_peer_build.py "$FUSION_SOURCE" build/peer-35299f91 --slow-host
python3 -B tools/check_peer_build.py "$FUSION_SOURCE" build/peer-35299f91 --slow-host --thread-sanitizer
```

The [build](../tools/check_peer_build.py) pins the mapped host, mapper
include, MLAN tree and executable separately. It reuses the station's
existing DMA callbacks and scratch storage, not the older station's
unmapped implementation. All 58 generated daily binding-12 files matched
their pre-change contents in a side-by-side comparison.

The [reply selector](../radio/peer/PeerClockMux.h) keeps both station
request addresses reserved after cancellation. A missing ownership
callback or a pending station measurement blocks a peer reply. Never
retry a rejected station response under peer rules. The original
single-station clock measurement still requires one interface. The
combined experiment does not convert that measurement into a peer clock.

Both sanitizer runs passed on 24G720, including the [clock ownership
cases](../tests/peer_clock.c), 432 simulated prediction frames and 41
refusals. The linked host preserved 941 imports. The combined object
added 125 system names, two fewer than binding-12 because the mapped
driver already uses them. Of 1,458 station slots only the reviewed
virtual interface creation changed; 903 peer slots matched. There is
no loadable bundle, firmware or automatic registration in this build.
Real simultaneous address readback, a calibrated receive clock, Apple
peer registration and a two-way [AirDrop transfer](https://support.apple.com/guide/security/airdrop-security-sec2261183f4/web)
are still unverified.

#### Peer build with board checks

**Build comparison, not a boot option.** The [board checker](../tools/peer_board.py)
uses a second private build alongside the pinned binding-18 Fusion
station. Give it the source directory reported by either
`bash scripts/build_marvell.sh native-board-lease` (the Kingston
mapper policy), `bash scripts/build_marvell.sh native-board-pmu`
(the [PMU rehearsal](FUSION.md#read-only-pmu-rehearsal)) or
`bash scripts/build_marvell.sh native-board-audit`
(the [station or board audit](FUSION.md#station-or-board-audit)), or
`bash scripts/build_marvell.sh native-board-handoff`
(the [Link controller](FUSION.md#retained-radio-handoff)).

```sh
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
python3 -B tools/check_peer_build.py "$FUSION_SOURCE" build/peer-35299f91 --board "$BOARD_SOURCE" --slow-host
python3 -B tools/check_peer_build.py "$FUSION_SOURCE" build/peer-35299f91 --board "$BOARD_SOURCE" --slow-host --thread-sanitizer
```

Check the board source set, station binary, library declarations and all
941 original imports. Bring just the mapper and board checks into the
temporary controller, not the firmware, matching personality, station
receipt counter or read-only second-role owner. The peer experiment has
its own second-role worker. The two must not be active together.
Compile with the exact board flags. Check the compiler's input list for
all eight, ten or eleven copied policy files, reject stale copies, then verify the
combined vtables and imports as for the separate mapped build.

**2026-12-18.** Two station builds with the handoff produced the same
executable. The separate peer build applies the same gate and controller
patch to the Fusion sources, checks all eleven copied files including
`RadioPhase.hpp` plus the generated gate, and refuses station-role
headers. Its ASan/UBSan run passed with 1,458 station slots, 903 peer
slots, the clock and receipt tests and the concurrent teardown cases.
There is no firmware or matching personality in this peer build. The
physical Link station deliberately has **only** the read-only role
survey. The two configurations are not interchangeable. On ordinary
macOS the station and Bluetooth were powered, but no Marvell AWDL
interface could be verified. No visibility or file exchange is claimed.

This does not change the profile on disk. `go.cfg` has the station
survey, not this controller. Neither a compiler match nor a second
firmware address is an Apple peer registration or an AirDrop transfer.

#### Peer output path

**2026-12-16, isolated build only.** [The BSD output handler](../radio/peer/PeerPort.inc)
never uses the station queue. It requires the completed Apple create
request, published peer port and an up interface. Take one nonblocking
borrow, copy the frame into [one owned slot](../radio/peer/PeerOutbox.h)
and release the original mbuf once. A crowded or closing slot drops
the packet. The worker owns the copy, not a pointer into BSD. Acceptance
by the slot is not a transmission receipt.

Only the [MLAN main worker](../radio/peer/PeerEgress.h) may inspect the
adapter. Before withdrawing its last reply, require both registrations,
the same association, publication serial, measured prediction, six applied
controls, local revision, peer, channel and unexpired home slot. Check
again around allocation and IPv6 serialization. The worker releases
the allocation on rejection; after queue insertion MLAN owns it until
completion. No station fallback.

On binding 18 both ASan/UBSan and TSan passed [384 competing handoffs and
34 stale cases](../tests/peer_outbox.cpp). The [controller and worker
test](../tests/peer_egress.inc) produced two secondary packets and rejected
nine interruptions or invalid frames. The two controller builds resolved
1,066 system names each. The test supplies the up transition and consumes the
packets in memory. No physical interface was enabled, no frame was sent
and no real peer was discovered. The [combined USB entry](FUSION.md#timed-menu)
uses a separate address survey, not this transport.

#### Finishing a BSD detach

**2026-12-17, isolated build.** The [network stack](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkStack.cpp#L506-L529)
can release the unit number once the detach call returns. The
[superclass](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L2139-L2158)
stops output and blocks for the ifnet. Returning early just because
a packet callback is active is not a completed detach.

Close admission first. Use a per-port
[recursive mutex](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IOLocks.h#L193-L237)
and reject reentry. Packet, flag, multicast, attach and gated shutdown
paths can only try the lock. The final network stack callback, off the
Wi-Fi work loop, waits for the last borrower and retains the turn through
superclass detach. Do not wait from the Wi-Fi queue. An unconfirmed
withdrawal is still a reason to retain the owner, not to free a live port.

The [two-thread test](../tests/peer_port.cpp) reproduced early return
with the old busy flag. It now checks 64 overlapping output and detach
pairs, one release per packet, a single detach per interface, rejection
on the Wi-Fi gate and failed lock allocation under ASan/UBSan and TSan.
The separate kernel object requires all five lock operations. This
test is not evidence of live macOS publication or a file transfer.

#### Queued peer transmission

**2026-12-16, host fixture only.** A pending return was misleading.
The [normal classifier](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_shim.c#L1840-L1861)
assigns this SNAP frame to [WMM](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_wmm.c#L3032-L3052).
WMM had already completed it with failure when the caller received
`PENDING`. Keep the second BSS disconnected and its controlled port
closed. Do not pretend it is associated with an AP.

The [worker](../radio/peer/PeerEgress.h) instead uses that BSS's
[non-aggregating queue](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_txrx.c#L366-L385).
An occupied ring, pending station traffic or command takes precedence.
MLAN still schedules the dequeue and builds its TxPD. Check the admitted
role, original request token, transmit budget and channel again
[after DMA synchronization](../trials/peer-dispatch.patch) while a
withdrawal requires only unmapping, not a register write.

The [combined test](../tests/peer_dispatch.inc) reproduced the WMM drop,
then compared 64 actual mapped frame images across two simulated ring
wraps with unicast and multicast traffic at both length limits. It
exercised 42 additional refusals. Of 88 mappings, 24 were withdrawn
without publishing. All mappings were released. The 432 received
frames in the same run used the normal receive pool. A simulated
descriptor completion is **not** firmware acceptance, transmission of
an 802.11 frame or an acknowledgment from a peer.

**Binding-12 correction, 2026-12-17.** The first full daily-source
fixture stopped at the refused doorbell. The peer build had applied
the submit and receive patches but missed the [lifetime patch](../trials/station-lifetime.patch)
already present on binding 18. Apply all three in the isolated tree.
For the host callback's pre-write refusal only, restore the shared
ring position and busy flag and clear the descriptor under the lock,
then release the mapping. This is not recovery after a posted device
write. Neither the installed station nor the pinned upstream changes.

#### Peer input path

**2026-12-16, isolated build only.** The [port](../radio/peer/PeerPort.inc)
allows `SIOCSIFFLAGS` on its own assigned interface. Apple's [network
dispatch](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L1362-L1386)
passes the ifnet in the first argument. On the target XNU,
[setting UP precedes the callback](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/if.c#L3733-L3754)
and its error is not enough to block traffic. Check the controller,
ifnet, index, unit, address, admission and two-role registration. Both
directions require UP, RUNNING and the same successful change serial;
a competing change invalidates it. Never call the shared Ethernet
controller's enable or disable method. Limit the peer MTU to 1,484:
14 bytes of Ethernet and 16 bytes of peer framing fit in 1,514 bytes.

The [PCIe callback](../trials/peer-delivery.patch) schedules the main
worker, which drains a pending RX before withdrawing the publication.
Station callbacks and secondary frames take different paths. Only the
worker can [validate and copy](../radio/peer/PeerDelivery.h) the bounded
secondary IPv6 frame. Recheck the firmware time, home window, publication,
channel and association before and after copying. The [BSD handoff](../radio/peer/PeerInput.inc)
borrows both lifetimes without waiting. Use a fresh mbuf and recheck
before the immediate [inputPacket call](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IONetworkInterface.cpp#L848-L873).
Never submit a pointer into a ring page, retry a consumed mbuf or send
a rejected packet to the station.

[IPv6 attachment](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/netinet6/in6_ifattach.c#L683-L692)
requires multicast. Demand the [inherited capability](https://github.com/apple-oss-distributions/IONetworkingFamily/blob/main/IOEthernetInterface.cpp#L338-L356)
before publication and during traffic. Do not set the flag in the
driver, request all traffic or assume that the adapter has actually
installed a group filter. The [port test](../tests/peer_port.cpp)
checks four lifetimes, 38 attachment failures and 19 rejected flag
transitions. The [PCIe handoff test](../tests/peer_delivery.inc)
delivered two of 16 simulated receipts to the host fixture and refused
or dropped the other 14. The [input fixture](../tests/peer_input.inc)
checks the separate mbuf lifetime. This is not an active ifnet, an
observed Apple peer, or an AirDrop transfer. Neither the ordinary
station nor the USB address reader contains this peer path.

#### Peer multicast

**2026-12-17, isolated build only.** An IPv6 discovery group must be
requested by the peer port, reflected in the matching secondary firmware
reply and still current during the final input handoff. The ordinary
station's multicast settings cannot satisfy any of these checks.

* On a flag change, add or delete, invalidate the old port serial first.
  Read [XNU's referenced list](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/kpi_interface.c#L2382-L2420)
  only for the assigned ifnet. A valid zero-count list has a terminator.
  An [address error](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/bsd/net/kpi_interface.c#L2819-L2843)
  or an incomplete snapshot is not a request to clear the filter.
  [Copy and sort](../radio/peer/PeerGroupBSD.hpp) at most 32 distinct
  IPv6 link addresses from at most 256 entries, then free the references.
  Never enable all-multicast or promiscuous reception as a fallback.
* The [worker](../radio/peer/PeerGroupWorker.h) consumes a complete
  snapshot, not a delta. It checks the live association, channel, idle
  command and packet queues, and the independent closed secondary port.
  Use the typed [NXP command](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_cmd.c#L1188-L1210)
  even for removal: the [normal setter](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_ioctl.c#L675-L710)
  skips the empty list. No MAC control change. Never recycle any of the
  32 request addresses during a registration. Exhaustion blocks new
  group input; this is a bounded experiment, not a permanent service.
* Require the full [204-byte command echo](../radio/peer/PeerGroupReply.h)
  including the unused tail, command drain, a successful completion in
  less than 100 ms and a fresh serial. Neither an empty success nor an
  old reply permits delivery. This is a conservative acceptance rule;
  the 8897 firmware's actual reply shape and filter scope are unknown.
  A down port revokes eligibility immediately. Reopening requires a
  new snapshot even when the name and addresses match.

The [host tests](../tests/peer_groups.cpp) exercised all 33 list sizes
and 16,384 racing updates. [MLAN](../tests/peer_groups.inc) rejected 14
preflight cases and 18 bad replies; the full list, removal and mDNS
address completed. The [same PCIe fixture](../tests/peer_delivery.inc)
now covers 22 receipts: two unicast and one subscribed multicast handoff,
19 interruptions or drops. This uses IPv6 addressed to `ff02::fb`, not
a DNS application payload or a real transmission. There is no physical
filter result, peer interface, discovery or AirDrop transfer here.

#### Management receive

**2026-12-17, isolated controller and host queues only.** The first
action has to be deliverable before an IPv6 data connection exists.
That does not make it a discovery service. A separate owner must already
have selected a peer on the station channel. Nothing in the packet can
choose a peer, change frequencies, start a transaction or authorize TX.

1. Only after validation, [RX](../radio/peer/PeerPrediction.h) copies
   the second action into a fixed renewal slot, before returning the
   packet. Keep the first 24 bytes of the three-address header and the
   body. Drop the [Marvell length and fourth-address storage](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L1878-L1902).
   Compute the [descriptor signal](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L626-L634)
   in a widened type; reject an unusable reading rather than substitute
   the access point signal.
2. Both independent receipt confirmations are required. The [gate](../radio/peer/PeerRenew.inc)
   owns the measured slot exclusively through delivery. Recheck both
   address readings, registration generations, sender, actual ports and
   monotone time. Expire at the earlier of 16 TU from confirmation and
   100 ms from the start of renewal. No MLAN locks in the Apple gate.
3. [Copy into a management buffer](../radio/peer/PeerManagement.inc) only
   after checking its capacity. Check length again after the copy.
   The Sequoia [type-12 handoff](https://github.com/retropineaple/ForbiddenItlwm/blob/d11dfc95d4156fa91c9eb6d5283b93d218a7bc0a/ForbiddenItlwm/AirportItlwmV2.cpp#L1132-L1158)
   and [72-byte metadata](https://github.com/retropineaple/ForbiddenItlwm/blob/d11dfc95d4156fa91c9eb6d5283b93d218a7bc0a/include/AWDLManagementFrame.hpp#L4-L50)
   are interoperability references, not an Apple API guarantee. Return
   unused buffers once. After submission the receiver owns the buffer,
   even on a drop. Clear the renewal copy and only then request clock
   calibration if the association is still valid. Never retry the frame.

The [fixture](../tests/peer_management.inc) checks a poisoned original
allocation, all 65,536 signal pairs, 24 premature calls, eleven rejects,
retirement before and after transfer, and one gate-to-clock dispatch.
The independent clock-only cases exercise the worker separately. The
test receiver is not Apple and the timing inputs are synthetic. No
management filter is armed, no native peer is attached and neither
discovery nor an iPhone transfer has been demonstrated.

#### Action frame time

**Isolated peer controller only.** The two Sequoia references differ.
The [earlier implementation](https://github.com/retropineaple/ForbiddenItlwm/blob/d11dfc95d4156fa91c9eb6d5283b93d218a7bc0a/include/AWDLManagementFrame.hpp#L4-L50)
leaves the tail empty. The [Intel handoff](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L424-L443)
on 24H32 assigns a 32-bit receive time at byte 48.
[Its clock convention](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L542-L590)
requires window times in the same units and time domain.

**24G720, checked locally.** Both receive-event variants match the
[Broadcom field order](https://github.com/StreamUnlimited/broadcom-bcmdhd-4359/blob/953f6d11b48a8178904c831722f231627a53a6ef/include/bcmevent.h#L649-L669).
The Apple producer supplies rate, signal and MAC time at bytes 40,
44 and 48 of its type-12, 72-byte record. The
[build check](../tools/peer_controller.py) pins the producer, buffer
overload, peer-manager dispatch slot and receiving methods. The peer
report reads the last of these words in **big-endian** order and its
firmware-time getter returns the result directly. This is a field
conversion, not an instruction to swap the whole record. With the
previous x86 encoding, modeling the peer read changed 3,998 of 4,004
timestamps. All 4,004 now round-trip, including wrapped zero. These
checks establish neither the physical time origin nor the precision
or units of the Marvell receive sample.

The [Marvell gate](../radio/peer/PeerRenew.inc) now requires both
confirmed receipts to belong to the live peer. The first confirmation
must precede the second interval. That interval must fit inside one
millisecond and end no later than its own confirmation. Keep the full
station-clock bounds and primary rate unchanged across buffer acquisition,
copy and submission. A mismatch before submission returns the buffer;
a change afterward prevents calibration but cannot recall a frame.

For the [72-byte record](../radio/peer/PeerManagement.inc) only, use
the midpoint of the second interval in station microseconds, reduced
modulo 2^32 after the calculation. This bounds rounding and measurement
error together to 500 microseconds for integer timestamps. A wrapped
zero is possible. Never substitute a host dequeue time or either value
from the sender. Only a verified 5 GHz legacy OFDM primary adds the
20 MHz flag. The rate field stays zero, not a Marvell index. The scheduling path
still uses full intervals, never the midpoint. Do not combine this
timestamp with a host-clock window message. No window events, clock
source, entitlement, or peer transport are granted by this change.

The [host checks](../tests/peer_management.inc) exercise 4,004 bounded
intervals including 32-bit rollover, 20,020 changed observations and
six invalid bounds. The handoff test checks all 72 bytes and refuses
substituted clocks and link generations during the buffer copy.

#### Matching a 5 GHz primary

The [OWL channel constants](https://github.com/seemoo-lab/owl/blob/master/src/channel.h#L48-L50)
use operating class 128 for both 44 and 149. The original strict
20 MHz parser missed that representation. A bare sequence still
cannot qualify a class-128 slot. The [arrival path](../radio/peer/PeerArrival.h)
requires the authorized sender, matching 5 GHz band and exact primary
in the received packet. Only a zero [rate_info](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L1725-L1737)
with a raw legacy [OFDM rate code](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cfp.c#L937-L951)
of 5 through 12 provides the extra evidence. The normalized indices
4 through 11 are not the descriptor values. Preserve and recheck that
evidence separately for each observation. Never infer a primary from
a group center, an adjacent channel or a 6 GHz operating class.

This affects the isolated receive experiment only. It does not enable
80 MHz operation, change the station channel, register an Apple peer
or demonstrate discovery. The [descriptor fixture](../tests/peer_arrival.inc)
tested all 131,072 rate and format pairs across the two primaries.
Only 16 qualified. The controller linked with 1,081 resolved system
imports on the mapped station test build. Both sanitizer runs used
synthetic frames, not an iPhone.

#### Management receipt integrity

Before admitting timing or copying a management frame, check the
**firmware** flags. NXP [defines bit 6](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.h#L2624-L2631)
and [inverts it on export](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_shim.c#L2008-L2019).
It indicates FCS **success** in the receive descriptor, unlike the
[radiotap failure flag](https://www.radiotap.org/fields/Flags.html).
The isolated peer path requires zero PLCP error. No padding or extra
flags are allowed. A valid checksum detects corruption; it is not a
peer identity, timing or authorization proof.

| Raw flags | Handling before any timing or management handoff |
| --- | --- |
| `0x40` | Firmware says the FCS passed. No trailer is inferred. |
| `0x50` | [Bit 4](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.h#L2624-L2631) also indicates a retained FCS. Require four bytes counted by **both** lengths. Compare the little-endian IEEE CRC-32 of the 24-byte on-air header and body. Omit the Marvell length word and reserved fourth address. Pass only the validated body length onward. |

NXP [counts the body](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_rx.c#L729-L741)
before [subtracting an FCS in monitor mode](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L3439-L3440).
This does **not** establish either representation on the normal 8897
management path. Monitor mode stays forbidden. The
[descriptor fixture](../tests/peer_arrival.inc) checks every flags
byte against every PLCP status on both 5 GHz primaries, for each
representation. Host zlib generates the test trailers independently;
the driver imports no checksum library. The tests invert each on-air
bit individually, truncate the trailer with and without correcting the
lengths, and check that the management copy contains exactly the
original header and body. The PCIe fixture places both missing and
corrupt FCS evidence before a valid frame in each observation window.
The [station survey](#station-receipt-survey) still only
counts candidate metadata. It does not feed the isolated peer path.
Neither an installed station nor its input filter changes.

#### Receive sampling position

Use the [firmware timestamp](https://www.radiotap.org/fields/timestamp.html),
including its [sampling position](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_decl.h#L1363-L1394).
Only the isolated [action receiver](../radio/peer/PeerArrival.h) has
the on-air frame length and PHY metadata needed for conversion. The
station survey and calibration witnesses still require position zero.
No signal timing, position or clock relationship on this Surface has
been established by this calculation.

| Sampling point | Interval that both independent local measurements must enclose |
| --- | --- |
| First bit or symbol of the MPDU | The original interval, including accuracy and quantization. |
| Start of PLCP | Also cover the next 25 us: a 16 us preamble, 4 us SIGNAL, the whole first 4 us DATA symbol and 1 us margin. |
| End of PPDU or MPDU | Also cover all preceding DATA symbols and 1 us margin. Require a validated retained FCS. Include the tail and padding even when sampling at MPDU end. |

Never shift the measurement out of its original bounds to fit the
bracket. Nonzero positions normally require channels 44 or 149
(also 36 in the Home and wireless builds),
explicit [5 GHz OFDM flags](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.h#L2368-L2378),
legacy 20 MHz format, no MCS or wider-format metadata and a known rate.
Use the [OFDM symbol count](https://github.com/torvalds/linux/blob/v6.12/net/mac80211/util.c#L124-L144)
with the three-address frame and FCS, excluding the Marvell-specific
fields and any interframe space. The 16 SERVICE bits fit in the first
symbol at all eight rates. The 1 us margin covers up to 1,000 ppm
over a sub-millisecond interval. Preserve 32-bit wraps; reject absolute
underflow, overflow and any total uncertainty over one millisecond.

The [timing test](../tests/peer_symbol.inc) uses independent symbol
packing. Of 196,608 length, position, rate and clock cases, 173,112
fit and 23,496 were too wide. It also checks strict bracket edges,
all channel flag values, rate/format pairs, unit/position/flag bytes,
conflicting metadata and the 64-bit bounds. No peer is selected by
this code and no clock observation is fabricated when metadata is absent.

#### Channel 6 receive timing

The separate `--rx-erp` build of `tools/build_peer_device.py` requires
`--rx-evidence` and its prerequisites. Neither option is in the
verified USB image. This changes only the nonzero sampling-position
calculation on a station **already on channel 6**. It does not tune
the radio or permit a new operating class. No change to the station
clock, receive filter or permission to transmit.

The [receiver](../radio/peer/PeerArrival.h) requires unambiguous
[2.4 GHz OFDM flags](https://www.radiotap.org/fields/Channel.html)
(`0x00c0`) and one of the eight legacy
[NXP rates](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cfp.c#L1179-L1182)
(raw codes 5 to 12). No CCK, mixed modulation, half rate or MCS.
For both end positions, include the entire
[six microsecond signal extension](https://github.com/torvalds/linux/blob/v6.12/net/mac80211/util.c#L124-L144)
in the earlier bound. Do not include SIFS. A PLCP-start sample still
includes only the original 25 us preamble and first-symbol bound.
End positions still require the retained FCS and an independently
verified checksum. Nothing synthesizes a missing timestamp.

The [symbol tests](../tests/peer_symbol.inc) cover 196,608 cases per
band. On channel 6, 173,000 fit and 23,608 exceeded the uncertainty
limit, 112 more refusals than on 5 GHz. The
[frame tests](../tests/peer_arrival.inc) pass 32 complete channel 6
observations and reject 208 negative cases. The baseline without
the option continues to refuse all 65,536 channel flags at each
nonzero position on 6. This is host evidence only. No conclusion
about the metadata the Surface's physical 8897 supplies.

#### Action filter

**2026-12-17, isolated bindings 12 and 18 only.** No new peer
operations in the daily kext or on the Kingston. The [command path](../trials/peer-action.patch)
uses the 8897 [management indication command](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_cmd.c#L3839-L3850).
The normal [misc request](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_misc.c#L3362-L3384)
installs a local mask before a firmware reply, and its [response](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L3991-L4006)
writes a result into the caller's buffer. Neither behavior proves the
firmware has applied a setting. Do not change the station mask.

* Require a separate, verified secondary role, the same station
  association and a peer selected independently of RX. Only the
  [main worker](../radio/peer/PeerActionWorker.h) may issue a command.
  Read a zero baseline, set action subtype 13 only, then read the mask
  back. No monitor mode, user-supplied mask or raw event delivery.
* Use separate request addresses for all six possible commands.
  [Validate](../radio/peer/PeerActionReply.h) the original command,
  matching BSS, epoch, sequence, sizes, result, action and exact mask.
  A callback can finish its own step but cannot issue another one.
* [Tag the PCIe receipt](../radio/peer/PeerActionReceipt.h) before RX
  enqueue. Clear recycled metadata. Consume a peer action only in the
  same renewal and the same one of the two observation windows, with
  the original descriptor, timestamp, policy and address checks.
* Close with SET zero and GET zero before any management handoff.
  After an ambiguous install, retire the observation. A recovery GET
  must confirm the exact action mask before removal. An unknown mask,
  lost association, replaced owner or unverified final state blocks
  reuse. A queue stall or missing completion is **not** evidence of
  release. No callback can revive a retired observation.

The [radio test](../tests/peer_action.inc) inspects all 18 command
bytes including PCIe framing. The firmware replies and peer timing
are test inputs. It checks 16 faults at each of six steps, eight
interruptions and stale frames across both observation windows. This
cannot establish that the card supports GET, independent filtering
or reception of management frames on that BSS. Live use still needs
an independent clock correlation, a real controller attachment and an
iPhone transfer through [Apple's peer transport](https://support.apple.com/guide/security/airdrop-security-sec2261183f4/web).

#### Observation on the station worker

**2026-12-17, isolated build only.** The Wi-Fi gate can now enqueue an
already approved [neighbor and timing limits](../radio/peer/PeerObservation.h).
It checks both published port IDs, the fresh registration, their MAC and
association generations, and the home channel. A packet does not choose a
neighbor, authorize discovery, or supply a deadline. This is internal
controller code, not a user command or a public timing setter.

The [gate](../radio/peer/PeerRenew.inc) owns the slot only while copying
the values. It wakes the existing station worker without reading live
MLAN state or retaining the caller's storage. The
[worker](../radio/peer/PeerActionWorker.h) defers to a busy station,
revalidates the association and timing, and starts the same checked
filter sequence as above. Each confirmation requires two independent
cross-timestamps, the same binding and the matching receive window.
Only the worker can advance to window two or close the filter after the
second observation. A late callback cannot bring back a retired slot.

The [integrated test](../tests/peer_prediction.inc) now enters through
the controller and traverses both queues for the successful examples.
Both binding 12 and binding 18 passed 17 interrupted handoffs with zero
simulated firmware writes, 778 simulated receipts and 43 prediction
refusals. Those are host results. The test supplies the initial approval,
Apple port objects, hardware timestamps and firmware replies. There is
no independent source of these cross-timestamps confirmed on the 8897,
no installed peer controller and no iPhone transfer result.

#### Peer startup and teardown

The [controller turn](../radio/peer/PeerLifecycle.inc) runs only in the
isolated owner build. A separate worker must pin the controller, station,
MLAN context, call storage and all three work loops until teardown
finishes. It may not hold the network, interrupt or Wi-Fi gate or run
on any of their threads. The Wi-Fi action is synchronous and short:
only the caller performs network registration, requests a renewal or
requests network termination, after leaving the gate.

Pass the first station proof once. A pending BSD publication returns
`waiting`, not a name. On a subsequent port notification the gate
checks the actual ifnet and both port identities. Only then may the
worker request fresh station evidence. `renewing` is not a creation
receipt. The original Apple operation must still pass the normal
span, role, address and generation checks.

Shutdown closes admission before attempting to take the worker slot.
An interrupted registration, renewal or asynchronous termination must
drain; do not repeat the original command. Keep the owner until a
shutdown turn returns `done`, including after a rejected operation.
The [lifetime tests](../tests/peer_owner.cpp) cover missing, repeated
and interrupted callbacks, shutdown during publication, delayed
finalization, and one detach per attached client. The
[MLAN handoff](../tests/peer_handoff.inc) uses this same path. The
host stands in for the Apple callbacks and port notifications. No
startup task or peer service was installed.

#### One peer attachment per controller

The [isolated service](../radio/peer/PeerService.inc) supplies the
attachment worker's call record and exact creation buffer. The outer
worker must keep the original MLAN context and controller alive until
`done`. The service additionally retains the station and three work
loops until that last turn. It never schedules itself. A wait for BSD
publication, renewal, drain or termination is a return to the caller,
not permission to sleep on the Wi-Fi queue. Close admission before
draining. [XNU cancellation](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.c#L1319-L1369)
does not make later submissions impossible. A retained OSObject also
does not pin the C host or keep a terminated service active.

An original, normalized creation record must match the renewed link,
including the sampling time. Only its controller's 32-byte copy, on
the issuing thread inside the Wi-Fi gate, is admitted by the typed
station method. A raw pointer or a copy at another address fails.
After the method returns, require the owner's claim, the unchanged
input and the exact assigned name. A success without a claim, a
changed name, a late error after commit or a shutdown during return
closes the session. Never infer a name or retry an uncertain claim.

The [host tests](../tests/peer_owner.cpp) reproduced an earlier
false success when the simulated method skipped the owner entirely.
The corrected version passed 35 registration, interruption and drain
sequences under ASan/UBSan and separately under TSan. The
[MLAN integration fixture](../tests/peer_handoff.inc) now exercises
this path instead of supplying a permissive writable-span callback.
The [combined build](../tools/peer_controller.py) requires the worker,
admission and typed submission symbols. A binding-12 x86-64 kernel
object reported 120, 40 and 152 static stack bytes respectively.
These figures are per method, not the total call-chain cost.
Neither a typed pointer alone nor the fixture is proof of a live Apple
request. The OS ingress still needs a trusted normalization and
completion path, and the real network worker must close before the
station, interrupt loop and MLAN context are dismantled. These changes
are not in an installed driver or the role survey.

#### Link loss during peer registration

The first worker could report `renewing` after the link was gone. A
second test showed that an unpaired address record could still obtain
the assigned name. The [service](../radio/peer/PeerService.inc) now
checks the original station and port publication on subsequent turns.
Before creation, it stops at 100 ms from the BSD witness. This is a
conservative upper bound, not a substitute for checking the request's
own clock. A claimed port can survive that interval only with the
original, still paired records. A reconnect is not a renewal.

For managed requests, the inner setter no longer opens the output
path. The outer caller checks the pair both before submission and
after the typed method returns, compares the two live port identities
and validates the returned name before opening output. A lost match
after commit closes the owner; there is no second attempt. The
[host fixture](../tests/peer_owner.cpp) passed 38 creation and shutdown
cases plus 10 association, pairing and expiration cases under both
ASan/UBSan and TSan. This is not an on-air result.

#### Registration deadlines

Use the host's continuous nanosecond clock at both ends. Reject a
reversed clock or five seconds without a verified BSD attachment,
measured from the original sample. This is a local resource limit,
not a radio timeout. A caller must still schedule an off-gate turn to
observe the limit if no publication arrives.

Use the earlier of the BSD witness plus 100 ms and the command's own
expiry for initial capability and CREATE. Waiting for the command to
reach MLAN must not extend the first deadline. The controller test
reproduced an advertised channel after the first deadline by delaying
command dispatch 40 ms. Recheck at commit and again after the station
method returns, before allowing output or returning a name. Do not
expire a completed pair merely because CREATE is no longer possible.
All eight boundary cases, including expiry on return, passed with
ASan/UBSan and TSan. No kernel request or peer discovery was made.

#### Bounding the radio clock

The [cross-clock solver](../radio/peer/PeerCrossTime.h) needs two
independent local observations on opposite sides of an action receipt.
Each observation must be timed *before* it can occur and *after* completion,
and carry an independently proven RX clock, generation and counter era.
An interrupt or buffer dequeue is not the start of that interval. A
timestamp in the action itself is not an independent observation.

Two separate station `GET_TSF` replies surround each pair. The solver
projects each observation from both ends, rounds outwards for drift
and quantization, rejects disjoint answers and keeps the wider envelope.
It handles 64-bit counters and witnessed 32-bit wraps in ns and us.
The [prediction worker](../radio/peer/PeerPrediction.h) requires
increasing serials and non-overlapping measurements on the same link.
After two windows it releases the action filter and reserves a third
clock pair for scheduling. It cannot reuse a measurement as the final
clock read or switch receipt sources halfway through.

The [numeric tests](../tests/peer_cross_time.inc) cover 1,203,000
projections, 180 invalid pairs and six station command pairs. The
[queue tests](../tests/peer_prediction.inc) also exercise the original
MLAN command and response paths with synthetic observations. This is
not a source of measured Surface timestamps. The NXP
[GPIO timing command](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L4138-L4154)
is a different mechanism. No usable TSF pin or shared station/peer RX
clock has been established here. Neither the station-only build nor
these tests enable AirDrop.

#### Bracketing on the MLAN worker

In the isolated build, the station owner can select bracketing **before**
the confirmed filter opens. The [clock worker](../radio/peer/PeerClockWorker.h)
then runs a station `GET_TSF` before admitting a receipt in each window.
It accepts the two independent device observations only after RX has
released its buffer. A later main-loop turn submits the other `GET_TSF`.
Only a successful comparison can open the next window. The final
projection still requires a verified filter removal and two new reads.

All six commands use separate pinned request addresses and tokens.
Callbacks never submit the next command. A late reply cannot complete
another window, and a controller that submits already-converted times
cannot mix them with worker measurements. In particular, a packet
queued before the leading response cannot count just because RX ran
late. There is no new user selector, timer or firmware command type.

The [worker fixture](../tests/peer_prediction.inc) runs the upstream
command queue with synthetic replies, including both narrow-clock
wraps, 12 failed measurements and normal filter release. The original
1,120 prediction frames include deliberately early and late packets.
One missing-FCS case per active window raises this to 1,269, and a
corrupt trailer per window to 1,418. The local schedule case below
adds four more test frames, bringing this to 1,422. The count is derived from the
number of scheduled windows and injected faults in the test. This
tests the ordering of independent observations, **not** the availability
of a matching pair on this firmware. The feature remains unselected on
normal and USB boots. No change to the working station interface.

#### Station receipt handoff

The isolated [controller](../radio/peer/PeerManagement.inc) can choose
the clocked path when it queues the initial observation. It cannot switch
an open filter to this mode. The two receipt records for each window
carry the connection and device-clock identities, prior bounds and just
the [12 timestamp bytes](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_decl.h#L1363-L1394).
Use the stated unit, accuracy, position and width. A generic
[timestamp](https://www.radiotap.org/fields/timestamp.html) is not
automatically a [station TSFT](https://www.radiotap.org/fields/TSFT.html).

The [gate](../radio/peer/PeerRenew.inc) checks the two live port IDs,
renewal, window, ordering, generation and rollover era. It copies only
normalized values. It never follows an MLAN pointer or submits a command.
A stale handoff does not consume an open window. Only the worker can
use the trailing station sample to establish the combined bounds. An
unrelated source of precomputed times cannot complete this path.

The [handoff fixture](../tests/peer_handoff.inc) checks six successful
pairs and 120 malformed submissions. The [interrupt fixture](../tests/peer_prediction.inc)
covers a station transfer delaying filter removal and a free queue
starting removal in the same interrupt turn as the last timing response.
All timestamp sources and device replies in this test are synthetic.
Neither an independent hardware clock source nor the two port lifetimes
on a real Surface are established by this test.

#### Keeping the station through attachment

The isolated [controller](../radio/peer/PeerOwner.inc) now owns its
station-validity callback. The worker cannot install an arbitrary
callback that approves a stale connection. It supplies the initial
token, call storage and independent request admission. None of these
is a substitute for a verified Apple dispatch buffer.

The [host check](../radio/peer/PeerRenew.inc) uses the first immutable
registration and atomic lifetime markers. The exact adapter, both
epochs, original sample, addresses, channel and association must match.
Check for a lost or withdrawn link both before and after the network
factory, service registration and address renewal. A cancelled renewal
cannot leave the interface current. Do not walk the live station cache
or take its connection lock from the Wi-Fi gate.

The first record identifies the station during asynchronous BSD
attachment, even if registration takes half a second. It does not
extend the 100 ms window for fresh address evidence. A second
registration and independent timing observations are still required.
No changes to the installed controller, scan list or automatic join.

#### Requesting a peer from macOS

Only the [isolated controller patch](../trials/peer-owner.patch) changes
the station's existing capability query. The
[Intel comparison](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmV2.cpp#L1228-L1238)
reports bit 32 for a role-6 request and bit 29 for dual-band scheduling.
These are implementation observations, not a published Apple contract.
On the 8897, [offer the first bit](../radio/peer/PeerCapability.hpp)
only for an eligible home channel. Permit the second bit only for a
5 GHz home on 44 or 149 (also 36 in the Home overlay) with both that
channel and channel 6 active.
Do not set either for an unrecognized country, a blocked, passive or
DFS channel, or an ordinary 5 GHz home outside this set.

Before creation the [owner](../radio/peer/PeerOwner.inc) checks the
registered ports, current station, two firmware address observations
and the original 100 ms renewal limit. After a claim the connection
identities must still match. A capability read does not extend the
deadline, claim a name, open a transmit window or force macOS to
request an interface. An early or cached system query may never
see a new answer. The corresponding
[reference creation code](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L2779-L2848)
is for a different chipset. Never substitute a guessed interface name.
The installed station and the Kingston role survey remain station-only.
This does not establish system discovery or an AirDrop transfer.

The [host owner test](../tests/peer_owner.cpp) covered 2,305 capability
cases including every single-byte channel and plan value, both country
positions and an out-of-range index, plus lost links, an expired renewal,
the wrong sender and shutdown. It passed with ASan/UBSan and TSan in
separate runs. The callbacks and channel plans in this check are simulated.

#### Refreshing the recorded capabilities

The installed 24G720 family has a second path besides a direct station
query. Its controller retains a copy of the capability record. The two
observed callers of its loader set OS features or reset the interface;
neither is a suitable way to respond to a late firmware renewal. The
[ABI check](../tools/peer_capabilities.py) matches eight named methods,
four direct calls and three virtual slots. It follows both the WCL and
the direct getter paths. The [final link](../tools/check_peer_final.py)
also checks the local controller and station slots. A code-free import
table resolved the loader and bit query to IO80211Family 1200.13.1 on
the Surface. This is a private interface, specific to the recorded build.

Only the isolated owner calls the [loader](../radio/peer/PeerCache.inc).
On the retained worker the [pump](../radio/peer/PeerPump.inc) now checks
at 4, 8, then 16 ms intervals while waiting for CREATE. Waiting 100 ms
before looking again could miss the entire renewal. The original 100 ms
expiry still applies. The claimed interval is 250 ms; the independent
wakeup for a measured management frame is unchanged.

* Require two matching firmware observations and an eligible current
  channel. Check all 152 flag positions against station-only output
  before requesting a refresh. Never touch a cache with unknown flags.
* Hold the Wi-Fi gate and require exactly one matching getter callback
  from the same thread and station during the load. Verify the flags
  again using the family bit reader. A load routed elsewhere, changed
  flags, a lost pair or a late answer cannot authorize another load.
* Close admission before withdrawing. An active station that retains
  stale peer bits holds teardown until the bits clear or the original
  interface goes away. Never repeat an uncertain write or load through
  a replacement interface. No cache offsets are written, no feature
  setter is called, and the station is not reset.

The [cache tests](../tests/peer_cache.inc) change each of 152 bits on
three home channels, then test 451 changes outside the owner's bits
or, with primary 36 enabled, 608 baseline changes and 601 foreign changes
after publication. An unrelated change must not be overwritten on
withdrawal. They also cover duplicate, missing and wrong-sender calls,
stale answers and interrupted publication. The
[integrated test](../tests/peer_handoff.inc) carries
the same MLAN registration into a simulated station cache, through
creation and retirement. The system may still not request a virtual
interface. None of this starts the peer driver, publishes an interface
on the Surface or proves that an iPhone can see it.

The [capability getter](../radio/peer/PeerCard.inc) is shared by the
driver and host fixture. Before the fix, the owner could verify the
pair but a direct query on the Wi-Fi thread still saw only the station.
In the isolated `--controller-peer` candidate, a reader on that thread
inside the same gate can also query a current offer. This does not
permit a cache load on the Wi-Fi thread. Off-gate reads, a different
sender, missing proof, expiry, loss of the controller reference and
radio shutdown still return the station bits alone. The fixture
reproduced the discrepancy before the change. The USB wireless
configuration without this option rebuilt to its original hash.

On a daily boot, the Wi-Fi power preference is separate from this
experiment. On a [combined boot](FUSION.md#station-or-board-audit)
a missing GPU release blocks starting the radio, including Bluetooth.
Neither the login helper nor the capability reader may override that stop.

#### Returning an assigned name

The isolated [station setter](../trials/peer-owner.patch) now accepts a
typed framework request on the station gate during the renewal turn.
This is a different boundary from the
[Intel comparison](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L2663-L2689).
It requires an already normalized, writable kernel object for the whole
call. Never pass the contents of a raw BSD ioctl pointer to this path.

On 24G720, `python3 -B tools/peer_create.py` checks nine named methods,
twelve relative targets and six slots in the installed kernel collection.
The [offline check](../tools/peer_create.py) and the final link require:

* A direct 32-byte handler and a separate handler that zeroes a local
  record and copies in at most 32 bytes. Both offer command 94 to WCL
  before falling back to the typed setter. WCL can consume the request.
* The command check at slot 408, the infrastructure protocol type check
  and the setter at slot 546. Bind these to the actual Orchard station
  table, not a method with a similar name on the controller.
* The copy handler passes its local record to the setter. Only on success
  does it attempt to return the same bounded length. The typed callback
  cannot see that length or the later copy result. A successful return
  cannot prove that a caller received all 16 name bytes. The other entry
  point does not itself provide this copy boundary.

The reference chipset's role-6 creation path passes the requested address
to its proximity interface. This does not tell us which address macOS
will request on a Surface. Keep the independent Marvell readback check;
never substitute a station address or silently accept a different one.
The actual caller, buffer provenance, gate timing and OS acceptance still
need verification. No live SET was sent in this check.

[Creation](../radio/peer/PeerService.inc) works on an owned copy. Check
the radio, active country plan and original home channel again, along
with current registration and the two address receipts. Commit only
the assigned BSD name after comparing the complete request and plan.
Reentry with a different pointer cannot borrow the current claim. A
lost receipt or changed output after claim closes the owner instead
of trying a second name. The host test compares one successful return,
22 refusal cases and a late change to each of 32 request bytes. This
does not start the worker on hardware or implement a peer data path.

#### Creation history

Only the isolated peer build reports `OrchardPeerCreateHistory`.
The retained worker publishes after a claim or during teardown, never
from the setter. Bits accumulate; they are not a current link state.
Missing history is inconclusive. No names, addresses or packets are
included. Internal submissions do not count as inbound requests.

| Bit value | Observation |
|---:|---|
| 1 | Family capability offer verified |
| 2 | External typed setter entered |
| 4 | Worker, sender or station not ready |
| 8 | Different role |
| 16 | No current paired registration |
| 32 | Creation window expired or clock invalid |
| 64 | Address differed from the firmware readback |
| 128 | Final creation refused |
| 256 | Name returned to the typed caller, not proof of delivery |

**Check the Apple claim separately from the port.** The matching BSD
and Skywalk services can appear before Apple requests the interface.
On this driver, `./orchard airdrop` and `./orchard continuity` require
both services, the same active station and a stable history containing
bits 1, 2 and 256. A different sample is inconclusive. The read-only
Handoff check does not require an AirDrop claim. A recorded zero on
Auto means no offer was observed. A 1 alone means the offer was made
without a recorded request. A request with no returned name is not a
pair. Even a 259 is not proof of radio synchronization or file receipt.
See [the receiving-device checks](DAILY-USE.md#check-receipt-on-an-ipad-or-iphone).

Host tests reject a mismatched address without opening output, then
accept the correct request before expiry. The TSan build linked with
1,083 imports and 2,361 methods. The Kingston survey does not include
this experimental peer controller.

#### Overlapping Apple requests

`--claim-turns` is a separate build option after `--wireless-medium`
in `tools/build_peer_device.py`. Neither the internal daily driver
nor the verified `wifi.cfg` image includes it. The
[queue fixture](../tests/peer_turns.inc) reproduces two lost requests
in the original implementation, **after** the cache offer succeeds:

* During a family CREATE, the network worker found its guard busy.
  It treated the rejection as a reason to close admission, causing
  the original request to fail. Now an occupied turn reschedules
  without changing the registration, issuing another CREATE, or
  losing a pending management signal. Delays are 1, 2, 4, 8, 16, 32,
  and 64 ms. An eighth consecutive collision closes admission.
* A family request already ahead of the worker in the Wi-Fi queue
  could fail because the worker held the request guard across the
  wait for that queue. The [worker](../radio/peer/PeerService.inc)
  now pins the task separately and acquires the request guard only
  inside the synchronous callback. Shutdown still latches immediately.

The original 100 ms expiry applies throughout, even if the last
delay exceeds the remaining time. No stale operation gets a fresh
clock. Both orders now commit once in the fixture. It also checks
the seven backoffs, shutdown, lost registration, expiry at both
boundaries, collision exhaustion, one measured delivery and final
detach. This is not an explanation for a **missing** offer, a test
of Apple's actual queue timing, or evidence of a received file.

#### Prompt follow-up after a claim

The same opt-in build can shorten two waits inside that 100 ms.
Polling alone could leave up to 16 ms before checking the confirmed
address pair and another wait after returning a name. The
[station worker](../radio/peer/PeerSignal.inc) now signals once for
the matching pair and once for the first successful name return.
If the claim arrives first, one notification covers both. Expired
observations are consumed without retry. The family callback only
sets a bit and schedules the existing MLAN worker. It never takes
the network worker's lock or calls into the firmware.

After MLAN returns, the worker checks both observations, the station
and the original clock. Under its lock the peer pump accepts only
increasing notifications from the same active controller, context
and generation. It can [cancel a pending wait](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.c#L1256-L1298)
and request an immediate turn. A running callback checks for new
work before scheduling its next wait. Neither notification permits
a transmission, reopens admission, extends the observation or skips
the worker's normal checks.

The [signal tests](../tests/peer_signal.inc) exercise both orders
and 14 missing or expired observations. The [worker tests](../tests/peer_turns.inc)
cover duplicate delivery, simultaneous requests, a running callback,
and shutdown. These are host tests, not hardware latency measurements.

#### Keep the first compatible join available

The optional `--defer-home` build of `tools/build_peer_device.py`
requires `--claim-turns`. It is not in the deployed station. A first
join on a known but unsupported primary (for example 48) used to spend
the only chance to start a peer observation. Now the
[MLAN event hooks](../trials/peer-first-home.patch) record that join,
and station publication under the connection lock records the host
token. Neither arms a mailbox nor sends a firmware command.

Only an immediate station disconnect followed by a new join on a
supported primary can qualify. The [event check](../radio/peer/PeerFirstHome.h)
requires the three exact successive association numbers from startup,
the host token advanced by two and unchanged port generations. It never
requests a scan, channel change or disconnection. It cannot rearm a
used probe. Sleep, a roam, a gap or a missing publication invalidates
the path. The original time limits, fresh station / peer / station
address reads and channel checks still apply.

The [fixture](../tests/peer_first_home.inc) refused 18 broken event
sequences before issuing a command. Both the direct and deferred paths
passed the same revalidation cases under the address/undefined behavior
and thread sanitizers. This does not establish iPad visibility, a working
Apple peer interface or a file transfer.

#### One off-gate network worker

The [experimental overlay](../trials/peer-pump.patch) adds one passive
[client](../radio/peer/PeerPump.hpp) to the controller before station
publication. It has no personality, user client or service announcement.
It does not open its provider. Only the main MLAN callback after a
completed first address observation may arm it. The worker checks the
session again. An expired observation or changed radio cannot authorize
registration. Only channels 6, 44 and 149 (also 36 in
[Home](#home-channel-36)) are candidates and the active country
plan must allow them. There is no automatic retune.

The [worker](../radio/peer/PeerPump.inc) uses a
[non-overlapping thread call](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.h#L68-L91).
Only its own callback adds a periodic turn. Short delays allow BSD
publication to complete; a pending detach backs off to 250 ms. A callback
cannot renew the original 100 ms firmware deadline. On removal, close
admission first, then use the
[unopened-provider deferral](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IOService.h#L455-L462).
The controller must retain the context and loops until the last worker
notification. Do not wait for a queue action from its own work loop.

The first delayed-detach test caught a direct stop of an already started
Skywalk interface. Request termination off the Wi-Fi gate instead. Wait
for the network port and peer to lose their parents and open clients
before releasing either. This also covers failure between a successful
Skywalk start and port setup. See XNU's
[finalization and stop order](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOService.cpp#L3065-L3159).
When there is no confirmed detach the worker holds the resources; it
does not retry registration or release them on a timer.

The [host test](../tests/peer_pump.inc) runs the worker with simulated
thread calls. Both sanitizer runs passed five setup failures, 17 stop
orders and 128 races. This is not a live IOKit termination test. The
two station overlays build separately from firmware. No peer worker
is present in normal startup, the Kingston role survey or a packaged
driver. The real typed callback, controller detach, independent radio
timing and bidirectional data still require on-device validation.

#### Waking for one confirmed management frame

The 100 to 250 ms idle cadence above cannot deliver a frame that is
valid for less than 16.384 ms after confirmation. After MLAN returns,
the [host hook](../trials/peer-pump.patch) checks for the measured phase
and the renewed association. It can signal the original worker once.
The signal contains no MAC address, timing, buffer pointer or packet.
It cannot approve a neighbor or turn a normal Wi-Fi frame into an action.

The worker replaces a pending deadline only if XNU
[actually cancels it](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.c#L1256-L1298).
If the callback has already begun, its next decision consumes the
pending flag under the same lock. This avoids an extra invocation
after final detach. An immediate request is **not** a scheduling
guarantee. Stale frames and stale registrations still fail.

Only the [retained worker](../radio/peer/PeerService.inc) enters the
Wi-Fi gate from outside all three work loops. There the existing
[management handoff](../radio/peer/PeerManagement.inc) rechecks both
interfaces, the receipt and the clock before loaning one buffer to
the Apple interface. An ambiguous return closes admission without
repeating the handoff. No gate waits for the firmware worker.

The [worker tests](../tests/peer_pump.inc) exercised twelve dispatch
and shutdown cases and 64 pairs of competing notifications with both
sanitizer builds. The [MLAN fixture](../tests/peer_management.inc) uses
the same gate with synthetic clock readings and an Apple buffer model.
These are not over-the-air results. The hardware timing inputs,
initial neighbor authorization and a real peer connection remain
unverified. Nothing in the normal or survey driver submits these events.

#### Waking after clock calibration

This is a second problem, after the management handoff above. The
last GET can finish before the target opens. If ordinary Wi-Fi is
quiet, no subsequent interrupt is guaranteed in a 16 TU interval.
The [predictor](../radio/peer/PeerPrediction.h) issues one scheduling
request after publishing the prediction and releasing its private phase.

Use a [dedicated thread call](../radio/peer/PeerWindowWake.inc).
Passing a later deadline to a queued station call could displace an
immediate job under [XNU's thread-call rules](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/osfmk/kern/thread_call.h#L108-L121).
Convert the remaining duration from continuous nanoseconds to an
uptime deadline. On callback, check the original link generation,
renewal, lifetime and latest usable time again before waking the main
worker. The [shutdown path](../trials/peer-window-wake.patch) drains
both calls before freeing their context.

In the [host fixture](../tests/peer_wake.inc), four on-time events
queued the main worker. Nineteen cases stopped before enqueue and
thirteen more were dropped on callback. Before the quiet-station
change both binding 12 and 18
reported 72 static stack bytes for scheduling and 40 for the callback
in isolated controller builds. The test uses a synthetic
clock. No timer issues a firmware command, grants an Apple window
or changes channel. There is no guarantee of a timely callback,
synchronized local clock, or live peer. These calls are not installed.

**Quiet station.** The isolated host can now request turns at half-
millisecond intervals during the last eight milliseconds before opening.
Only an existing local reader and completed calibration select this path.
The same dedicated call requests at most 16 earlier turns and the original
opening. A late event skips missed times. A stopped or replaced link cannot
rearm. No scheduler thread reads the ordinal: only MLAN, outside its
queue locks, can take the measurements. If worker turns coalesce or miss
the one-millisecond bracket, no evidence is invented.

The one-shot call prevents overlapping callbacks. The station closes
admission before two passes over both calls, since
[waiting for a call](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/kern/thread_call.c#L1318-L1357)
alone need not drain a later submission. In the queue test, the computed
deadlines replaced hand-picked timestamps on both aligned paths.
Twelve interruptions at each of 17 turn positions blocked all 204 stale
callbacks. This is host scheduling coverage, not measured hardware jitter.

#### Local schedule and measured wakeups

The isolated [controller](../radio/peer/PeerManagement.inc) can attach an
already synchronized local schedule to one bracketed observation. The
[worker](../radio/peer/PeerRenew.inc) copies it before publishing the request.
No callback, scheduler anchor or address is imported through an Apple
setter or a user client. The window number is computed on the continuous
local clock, including rollover of the low 16 bits. Bind it to both
interface IDs, the renewed registration, channel, addresses, master and
generation. Require an existing current 16 TU interval, expiry within
the original 100 ms request lifetime and room to advance without wrapping.
The controller must cancel the pair if it loses synchronization.

The original worker still compares two independent observations, six
controls, both station clock reads, the live master and local edge.
The first timing elements went through the new controller clock reader
on the host. Losing the connection or observing an earlier, expired or
retired clock cannot produce an ordinal. The [handoff
test](../tests/peer_handoff.inc) covers 17 rejected bindings and 14 stale
reads. No synchronized epoch was obtained from a live Apple interface.

The [user-space measurement](../tools/measure_peer_wake.cpp) uses the
same [next deadline and rollover arithmetic](../radio/peer/PeerTurn.hpp)
as the isolated driver. On the Intel Mac:

```sh
mkdir -p build
xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror tools/measure_peer_wake.cpp -o build/measure-peer-wake
build/measure-peer-wake
```

On 2026-12-17 five runs on the Surface during a throttled build measured
10,379 actual [Mach timer wakes](https://github.com/apple-oss-distributions/xnu/blob/main/osfmk/kern/clock.c#L1414-L1437).
The clock edges were scheduled locally at varying phases, not observed
from the radio. All 640 edges were bracketed within 1 ms; the longest
bracket was 941.9 microseconds. Per-run p95 wake lateness ranged from
434.0 to 495.1 microseconds; one wake was 1,211.6 microseconds late.
This does **not** bound kernel queue or transmit latency. The NXP
[status record](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_ioctl.h#L493-L543)
reports type, token and result, not the time of the first transmitted bit.
The isolated controller is not in the daily or combined USB drivers.
An accepted native peer port, actual synchronization, radio delivery
and an iPhone transfer remain unverified.

#### Window start on the station clock

On macOS 15.7.7 build 24G720, the [event check](../tools/peer_events.py)
reads the installed kernel collection without contacting the adapter.
It checks three virtual slots, ten function bodies and the three cases
for start, extension and end (41, 42 and 43). A different build needs a
new review. The [Intel implementation](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L557-L583)
is a comparison, not an ABI guarantee. Its host time is not a timestamp
for a Marvell frame.

The [MLAN worker](../radio/peer/PeerPhaseWorker.h) now builds a **private**
[36-byte start record](../radio/peer/PeerWindowStamp.h) at the fourth
local phase mark. It requires a watched group boundary (every four
16 TU windows). The full ordinal, controller generation, policy,
revision and 64-bit clock interval stay with the worker. Copy the
12-byte channel description from the checked local sequence, not
from a received operating class. Use follower role 2 only for the
narrow direct-root case. The parser compares both received claims
against the peer address, master, [election-v2 fields](https://github.com/seemoo-lab/owl/blob/master/src/frame.h#L128-L156)
and any legacy election or synchronization tree. A sender claiming
to be root is not proof of authority or a way to select a peer.

Use the last station calibration before the edge and both GET_TSF
replies after it. Bound the observed transition twice, including
sampling duration, tick quantization and drift. Require overlap and
keep the **union** of the bounds, at most 1 ms. Only the time at byte
20 is narrowed to a big-endian 32-bit midpoint. This uses the same
timebase as [management receive](#management-receive). A packet arrival
timestamp or a predicted remote interval is not a local window edge.

The [queue test](../tests/peer_prediction.inc) carries two synthetic
election records through the patched receive path. The unwrapped
window 65540 becomes sequence 4. The [record test](../tests/peer_announcement.inc)
rejects 19 changes including network replacement on the same channel.
This does not provide a live synchronization source. No start is
posted without a corresponding end and a verified interface lifetime.
This calculation does not authorize a transmission or change the
station or any boot profile.

#### Address continuity across a window group

Four 16 TU windows occupy 65.536 ms. The first 100 ms address sample
may expire between the measured start and the end of that group.
Reusing a timestamp from a packet, or just moving the expiry, could
pair measurements taken on different associations.

The isolated controller can ask to observe one group by setting
`watch_group=1` on its local schedule. The [MLAN worker](../radio/peer/PeerWindowWatch.h)
withdraws the local slot immediately after measuring the fourth phase
mark. There is no transmit opportunity on this path. Require a clean
mailbox, the same channel plan and policy, and the same address,
association and scheduler identities. While the original observation
is still valid, issue a separate three-GET address check. It has private
storage, callback routing and tokens 14 through 16 relative to the
original probe. The [issue path](../radio/peer/PeerIdentity.h) checks
the overlap deadline again immediately before publishing each request.

All three replies must arrive before the old deadline. Date the new
100 ms **measurement** from the fourth mark, not the last reply. This
does not refresh the port registration, extend the local clock, change
the active policy or restore a slot. On a stale result the worker
discards the edge. No call transfers an event to Apple.

The [station-ring fixture](../tests/peer_window_watch.inc) checks a
match across the original expiry and refusal at the new expiry, eight
faults at each of three replies and ten changes after matching. The
observations use a synthetic station, not an iPhone. This mode is
absent from both ordinary startup and the Kingston station drivers.

#### Closing a group without guessing its length

The [controller](../radio/peer/PeerOwner.hpp) can supply a second
local schedule through a [single-use lease](../radio/peer/PeerEndLease.h).
Require the same binding, generation, master and exact phase, an
independent expiration, and overlap with both address observations.
Cancellation during publication cannot turn a spent lease back into a
ready one. No firmware, radio plan or port setting changes here.

The [worker](../radio/peer/PeerWindowClose.h) observes the transition
from ordinal +3 to +4 on separate turns. It does not add 65,536 us to
the reported start. After the boundary, use the last opening sample
and **two new** GET_TSF observations to enclose the transition in
station time. Reject a late turn, a changed opening word or association,
a boundary wider than 1 ms, non-overlapping durations, or a crossing
of the low 32-bit clock. The native end check does not handle that wrap.
An incidental turn less than 136 us after the upper observation cannot
spend either request. This leaves room for drift and integer rounding;
it does not waive the final clock comparison.

The [station fixture](../tests/peer_window_end.inc) covers five complete
groups (including both sides of a wrap, an early wake and a delayed
turn), 27 refusals, a missed deadline and
[disconnect then rejoin](../tests/peer_handoff.inc) at each of the nine
closing callbacks. On stop, withdraw the measurement, retain any
outstanding request through cleanup and do not rearm.

The Mach timer tool above also accepts `--group` for the current plan,
`--compare` for the 8 ms versus 16.384 ms lead, `--spaced` for
dense versus spaced returns with the longer lead, and `--follow` for
a fixed versus relative final turn. Each comparison
alternates the order of the two plans over the same 128 local phases.
The spaced plan requests at most nine closing wakes, starting 16.384,
8 and 3 ms before the target and then using 0.5 ms steps. The target
is 0.5 ms **after** the expected transition. The current plan moves the
last turn to 0.5 ms after the observed wake at or after the transition.
Require that wake within the original limit. A final turn over 1.5 ms
late or outside the lease cannot queue work. The extra time does not
extend the boundary deadline.

On the Surface on 2026-12-18, five paired runs per comparison gave:

| Plans compared | Both edges within 1 ms, first plan | Second plan |
| --- | ---: | ---: |
| Original vs earlier | 429/640 | 631/640 |
| Earlier vs spaced | 640/640 | 640/640 |

The second comparison used 20,758 vs 15,306 total user-space wakes,
including opening wakes. Load varied; compare within each row only.
These counts test the brackets, not whether the later command can run.
The tool now reports that additional wake separately.

A further five alternating runs (`--follow`) under load yielded 548
qualifying pairs with a fixed final turn and 557 with a relative one.
Of 640 groups per plan, **467 vs 557** also had a timely follow-up,
using 13,759 vs 13,792 total wakes. The remaining 83 groups missed at
least one bracket on the latter plan. These are local Mach waits on a
generated clock grid, not observations of an Apple peer, kernel dispatch
or radio timing. The worker retains its evidence privately. No Apple
event, synthesized counters, replay, discovery or transfer. Neither
driver on the boot media contains this experiment.

#### Peer import resolution

The two build commands above also run a [kernel library check](../tools/peer_imports.py)
on 24G720. This is stronger than finding names in a kernel symbol table.
After comparing the pinned combined import set, exclude the deliberately
absent firmware symbol. Turn just the remaining names into an ordered
table of pointer references in a temporary bundle. Require zero addends,
no definitions or branch relocations, and an exact match for every
import. The table has no controller code, entry point or device match.
Use the station's pinned library declarations and the system's
`kmutil libraries` resolver. The canonical path matters: `/var` and
`/private/var` were not interchangeable in the bundle lookup.
The following is the pre-multicast baseline. The extended controller
requires exactly three list functions and seven management functions
on top of the original digest. The [ABI check](../tools/peer_controller.py)
also verifies the IO80211Buffer table and allocation slot 35 in all
three pool classes. This check does not establish runtime ownership.

| Station | Original names | Additional names | Resolved |
|---|---:|---:|---:|
| Daily binding 12 | 930 | 127 | 1,057 |
| Mapped binding 18 | 941 | 125 | 1,066 |

The same table check resolved the 941 original station names alone.
These counts establish library resolution, not a successful load or an
Apple peer connection. Neither installed station changed. Nothing from
the combined controller is inside the temporary bundle.

#### Private controller link

The [final-link check](../tools/check_peer_final.py) takes the same
binding-18 source and reference as the [board comparison](#peer-build-with-board-checks)
and requires the **audit** or **mirror** build for its third argument. Run it as the
login user on the reviewed development Mac. It is not an installer.

```sh
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
python3 -B tools/peer_events.py
python3 -B tools/peer_capabilities.py
python3 -B tools/check_peer_final.py "$FUSION_SOURCE" build/peer-35299f91 "$BOARD_SOURCE" --thread-sanitizer
```

The original object-only check and the host queue tests have to finish
first. In a private temporary directory, compare the three remaining
module, firmware and entry objects against both station builds. Link
the reviewed controller there without a personality or loading it.
Require a distinct build ID, exact imports, both entry addresses and
the same firmware bytes occurring once. Compare every method against
the combined controller before relocation, distinguishing local
addresses from imported methods. An unchanged symbol list alone would
miss a method in the wrong slot. Remove the executable after checking.

On 2026-12-17 the 24G720 ThreadSanitizer run and private link passed:
1,081 imports, 2,361 method slots, both entry points and one unmodified
723,540-byte firmware image. The host test used synthetic packets and
addresses. No radio registration, peer message, real transfer or
Apple interface was tested. No firmware or build product is distributed
here. The Kingston and internal drivers remain separate.

**2026-12-18, capability refresh.** On 24G720 the integrated
ThreadSanitizer run passed with the three-channel cache tests and
the second firmware query. The private link retained 2,361 method
slots and the same firmware, with 1,083 imports. The two additions
are the family capability loader and bit reader. This does not put
the peer build on the Kingston, turn on Wi-Fi or test a transfer.

**Mirror selection.** Use the clean `native-board-mirror` build
directory as `BOARD_SOURCE` for the updated private comparison. The
[peer overlay](../tools/peer_controller.py) applies the same handoff,
ownership and selection patches as the station to a separate copy of
the original Fusion controller. The [dependency check](../tools/peer_board.py)
pins the Mirror source tree and binary, requires both new headers and
checks both post-open calls in the peer controller. It rejects any
station role survey owner in the peer build. There is no peer kext on
the recovery drive.

On 24G720 the Mirror comparison with ThreadSanitizer confirmed all
13 policy dependencies, 1,083 imports, 2,361 methods, both entry points
and one unchanged firmware image. The disposable executable was
removed. This did not register a peer port or transmit anything.

#### Station receipt survey

**2026-12-16, private rehearsal only.** Build with
`bash scripts/build_marvell.sh native-board-rx`. This version of the
[mapped board trial](FUSION.md#receipt-and-typing-rehearsal) answers a
narrow question: does an ordinary association expose candidate receipt
metadata? The pinned NXP code defines both a
[base descriptor](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h#L1710-L1760)
and an [optional timestamp](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_decl.h#L1363-L1417).
Those declarations do not establish what this firmware delivers.

Only the existing, explicit, privileged `measure-clock` operation arms
the [observation](../radio/clock/StationObserve.h). It examines at most
128 ordinary station receipts in the first two seconds. No new command,
timer, channel or filter change, monitor interface, station join or
remote discovery. Count only after the mapped receive callback succeeds
and before MLAN strips the header. Busy writers may skip a sample.
The five-word report keeps the original four timing words and adds one
versioned counter word. A new connection cannot inherit those counts.
There is no packet storage, address, channel or absolute time in this
report. The earlier four-word helper and station builds remain distinct.

| `clock-status` field | Interpretation |
|---|---|
| Other | Unsupported or incomplete descriptor layout. |
| Plain / base pair | No extra header. Nonzero base ToA/ToD bytes alone are not a calibrated timestamp. |
| Partial / unsuitable | Incomplete flags, unqualified layout, CRC error or unusable timestamp. |
| Candidate 32-bit / 64-bit | Passed the [same numeric decoder](../radio/peer/ReceiptStamp.h) as the peer experiment. Counter alignment, accuracy and peer operation remain unverified. |

The manual clock request still has its original eligibility conditions.
The new status method requires the new gate, helper and controller.
An early read is a snapshot. Do not repeat the clock request to increase
the count. Zero samples cannot establish lack of firmware support.
Station observations neither authorize peer operations nor establish
an [Apple peer-to-peer link](https://support.apple.com/guide/security/airdrop-security-sec2261183f4/web).

Two clean builds matched exactly for the driver and helper. The
[ring test](../tests/station_observe.inc) passed 256 synthetic packets
unchanged through the actual MLAN queue and host mapping callbacks,
including three refused sync attempts, a 128-sample cap and 32 drained
slots. Direct checks covered both descriptor sizes, expiry, rejoin and
truncations. The interrupt function kept its original 104-byte static
frame. The three measurement functions used 72, 40 and 16 bytes. All
941 imports matched. No radio test, peer interface or AirDrop result.

#### Station role survey

The original `all.cfg` stopped during [GTX mapping](FUSION.md#all-devices)
on 2026-12-16. That boot had no published station, Marvell Bluetooth
USB function or `awdl0`. It did not reach firmware startup. This is
neither an authentication failure nor a result for the role survey.
Do not change saved networks to fix a missing driver on a stopped boot.

Can the 8897 firmware return a second address without changing the one
used by the connected Mac? The [combined radio rehearsal](FUSION.md#second-radio-role-rehearsal)
puts that question in the actual mapped driver. Unlike the separate
peer fixture it has **no peer TX, RX, event, clock control or Apple
virtual interface**. It cannot advertise or accept an AirDrop.

The [role table](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlinux/moal_main.c#L2239-L2288)
distinguishes BSS type from BSS number. The host uses two slots,
station and Wi-Fi Direct, each numbered zero within its own type. After
the regular 18 initialization commands the worker runs three address
GETs: station, second slot, station again. Only the exact middle request
from the active owner can target the second slot. No secondary address
is assigned. The second port must stay closed and disconnected.

The [owner](../radio/peer/RoleOwner.inc) publishes a category, never a
MAC address. `OrchardStationRoleResult` is absent while waiting. An
unchanged station address and a valid second response give **1**
(distinct) or **2** (shared). Neither result verifies simultaneous
operation. A changed station address, stale owner, missing response or
cancelled operation cannot qualify the station. A shared reply is not
treated as a peer identity. No public API selects or rewrites a slot.

On a mapped station `./orchard airdrop` now checks the same startup
result against two station snapshots before printing the category.
It returns 77 even for a distinct address. The released survey builds
have no peer transport, so there is no Bluetooth or AppKit probe in
this branch. No new firmware request, device search or file transfer.

The [receive check](../radio/peer/RoleLink.h) records both live slot
generations only for approved station data at PCI receipt. Dispatch
requires the same two live generations. The initial test exposed a
packet queued *before* approval but delivered *after* it. The corrected
[ring test](../tests/station_observe.inc) delivered 288 valid station
frames, rejected 224 premature, cancelled, stale or misrouted frames
and released all 512 buffers. The same MLAN build ran 256 station
clock pairs and 60 refusal cases. These were host tests with synthetic
traffic, not a measurement of Surface firmware.

Even a distinct result needs independent clock evidence and a live
Apple peer interface before testing discovery and transfers in both
directions with an iPhone. Wi-Fi association and Bluetooth audio alone
are not that evidence.

### Controller ownership

The [Pace observation](FUSION.md#station-owner) narrowed the failure
to controller startup after the matched probe and before the PCI ID log.
Apple's [PCI open and close implementation](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1987-L2077)
copies the client's mapper flag to the device on open and removes it
on close. The previous driver checked for an absent flag even **after**
opening. That rejects the expected live state. The old build did not
distinguish the individual returns in that block, so the branch that
actually failed is not proved by the log alone.

The [Owner patch](../trials/native-owner.patch) uses the same
[ownership predicate](../radio/fusion/StationOwnership.hpp) on both
sides of the open. Before open it requires no holder or mapper flag.
After open it requires this controller as the actual holder, the same
provider and the true flag on both parties. Recheck after binding.
The held mapper object, generation, endpoint, page and host-span checks
still apply. No system mapper fallback. A failed start logs a fixed
stage rather than an address. The observer now checks the open device's
mapper flag and parent as well as the controller. Only the new build
uses this policy. The [host fixture](../tests/station_owner.cpp) checks
wrong owners, late changes, invalid flags and inactive clients.

### Live PCI selection

On [Owner](FUSION.md#mirror) the failure was after a successful PCI
open and power observer registration, before the controller bound its
private domain. The old gate accepted only absent or zero selection
even while open. On this build, three other live PCI endpoints with
the device mapper flag and a parent had the four-byte little-endian
selection 0x11. The failed endpoint had already closed when examined.
This is a testable explanation, not a captured value from that open.

The [Mirror patch](../trials/native-mirror.patch) takes one retained
snapshot of the property. The [selection check](../radio/fusion/StationSelection.hpp)
allows 0x11 only after a successful map and while the requesting
controller holds the actual PCI open. The selected parent must still
be the identical private mapper retained by the gate. Recheck after
binding. A type, size or value mismatch cannot qualify the controller.
Before mapping, require zero; after release but before attachment,
require absent or zero. No system mapper fallback or automatic retry.

The previous menu remains backed up; ordinary radio startup, camera
and touch jobs are unchanged. This build cannot exchange Apple peer
traffic. A firmware address category and a measured clock would be
prerequisites for the [separate controller](#private-controller-link).

### Physical BAR matching

On [Mirror](FUSION.md#span), attachment succeeded in the kernel, but
both apertures reported `register-descriptor`. The two 1 MiB assignments
matched PCI configuration and the registry memory list. Both indexed
`getPhysicalAddress()` values differed from the bases. The register
fallback did not establish an index. The host timed out before firmware.
No retry, change to the idle predicate or change to daily dispatch.

[Span](../radio/fusion/StationBars.hpp) follows the [GTX check](../gpu/gp106/BarState.inc):
compare the CPU physical segment for BARs, keep the device mapper for DMA.
See Apple's [descriptor implementation](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IOMemoryDescriptor.cpp)
and [PCI register selection](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1309-L1333).
Require two distinct, aligned, prefetchable 64-bit ranges. Resolve each
register to exactly one indexed descriptor, check its entire physical
span with `kIOMemoryMapperNone`, then verify the map, descriptor, length
and register readback. Unwind both maps on failure. No hard-coded BAR
addresses and no register-only fallback on this trial.

The compiled station drops only the descriptor address import. The
[host test](../tests/station_bars.cpp) covers both index orders and 15
refusals. The separate peer build must use identical BAR source and
include dependencies, without the station role survey. A real station
startup, role readback and clock check are still outstanding.

### Saved service repair

On the recorded Dock login the driver registered en5 as IEEE80211, but
its saved network service still identified the hardware as Ethernet.
An unsaved interface generated by SystemConfiguration on this Mac uses
**Type=Ethernet, Hardware=AirPort**. These are distinct keys. Renaming
the service or changing Type cannot add native Wi-Fi or a peer interface.

`./orchard wifi --review-service` only compares the records. The
[repair helper](../tools/repair_wifi_service.m) requires this exact
24G720 installation, en1 primary, the verified but disconnected en5
with no routable address, its original service order and the expected
four-field interface record. It does not read network passwords, edit
the known networks list, remove services or cycle the interface.

```sh
xcrun clang -Os -Wall -Wextra -Werror -fobjc-arc -framework Foundation \
  -framework IOKit -framework SystemConfiguration tools/repair_wifi_service.m -o build/repair-service
build/repair-service --review
```

Only for the original defect: the reviewed helper's explicit, local
administrator `--apply` operation backs up the original interface and
service order in a root-only file in /var/db, then uses Apple's
[commit](https://developer.apple.com/documentation/systemconfiguration/scpreferencescommitchanges(_:))
and [apply](https://developer.apple.com/documentation/systemconfiguration/scpreferencesapplychanges(_:))
operations. Use the same helper's `--restore` from a local administrator
terminal to reverse it **only** with the matching repaired record,
receipt, unchanged ordering, idle en5 and independent connection.
Neither operation is part of startup. Do not apply twice.

**2026-12-20, applied once.** Saved and generated fields now match;
CoreWLAN confirmed power. A later password-free join request returned
-3900 without another driver association submission. Scanning worked;
a new association, DHCP, traffic and wake are separate checks.
Use the Apple menu for a saved network. Do not put credentials in scripts.

### One peer driver

The [One T entry](FUSION.md#one) uses a separate device build, not a
fixture-enabled station. Both personalities require `orchard,peer-home`
and the paired status check requires `peer-home-v1`. The station keeps
the Dock mapper and verifies the two firmware addresses before use.
The secondary path is only for the registered Apple peer request, not
an arbitrary BSD interface or a substitute LAN sharing application.

After the first confirmed Apple claim and renewed role check, the
[worker](../radio/peer/PeerRenew.inc) can request one bounded
management-action subscription on the current station channel (6, 44
or 149, also 36 in [Home](#home-channel-36)). This is not off-channel
hopping. It checks request ownership,
timing, BSS and generation, then closes and verifies the filter. The
worker cannot infer clock calibration from a host queue timestamp.
Do not treat a management frame, an Apple header or a candidate
timestamp as permission to transmit. An unconfirmed release is a
stop condition, not a request to retry.

Use `./orchard wifi-link` and `./orchard airdrop` after association.
These read the role history and discovery stage, not nearby device
identifiers or frame payloads. Check both the peer port and powered
Bluetooth; an Apple menu icon or a hotspot listing is insufficient.
The last on-channel sample includes a worker phase and, during a
command, the exact filter operation. A leading clock read precedes
listening. A timed candidate awaiting independent RX observations
cannot yet be used as a clock. A retired observation is history, not
a live neighbor. If removal is unconfirmed or uncertain, stop; a
read-only check cannot close or reopen the filter.

The new paths ran against pinned MLAN sources under the thread and
address/undefined behavior sanitizers. Actual peer registration,
hardware timing evidence, a usable schedule and a completed Apple
transfer remain unverified. See [Apple's transport description](https://support.apple.com/guide/security/airdrop-security-sec2261183f4/web).

#### Private station addresses

The first peer build checked the station against its original firmware
address even after Apple Wi-Fi had successfully requested another one.
On physical Dock there were six station address writes and six successful
readbacks. That is evidence of address transactions, **not** evidence
of a particular address or a peer failure. Do not turn off private
addressing to test for this.

The separate [station overlay](../trials/peer-station.patch) snapshots
the completed SET and GET only under the station firmware and connection
locks. [Both requests](../radio/peer/PeerStation.hpp) must still own
their storage, contain the same target, be complete and have no outstanding
length or error. An untouched station stays on the boot identity. The
[serialized worker](../radio/peer/PeerWorker.h) accepts the original or
a local unicast address distinct from the confirmed secondary. It copies
six bytes, not a pointer. Both three-GET rounds retain that exact pin and
still check current firmware and link epochs. Failed evidence suppresses
only the peer probe. No extra address SET or exposed address property.

The revised [CREATE handler](../radio/peer/PeerService.inc) can return
an existing BSD name to a repeated role-6 request from the same station.
The family must have already received the first successful name. Recheck
both ports, identity and request before copying only the name. Never
claim again, grant more time or substitute a different peer MAC. Compare
the [Intel driver's existing-interface case](https://github.com/kevineduardo/ax210-airdrop-awdl-hackintosh/blob/35299f918fd70b8e95880bdcf2995dc48642a38e/driver/AirportItlwm/AirportItlwm/AirportItlwmAWDLInterface.cpp#L2789-L2804).

ASan/UBSan and TSan builds matched byte for byte. The tests include
14 bad station handoffs, seven pre-command refusals, the first and
renewed address reads, and 64 altered CREATE lookups. These are host
tests. They do not prove a real Apple request, compatible channel,
RX clock, peer visibility or transfer. Rebuild and rollback instructions
are in [One](FUSION.md#revising-only-the-test-radio).

### Dock radio addresses

The [Dock](FUSION.md#dock) branch adds the local-role build to a
manual station, not the daily driver. Both host and firmware-command
code use the same request layout. When the two startup addresses
match, the only permitted secondary SET comes from the registered
startup owner after two GETs. It targets a locally derived address;
both roles must read back correctly, with no change to the primary.
Distinct addresses use three GETs and no SET. No peer data is submitted.
Missing confirmation blocks publication; do not retry on this boot.

The gate advertises `local-v1`. The controller must report initial
addresses as distinct (1) or shared (2) and final addresses as distinct
(1). The private receipt records categories, never the addresses.
This is a prerequisite for further testing, not an Apple peer transport.
Observe `./orchard airdrop` independently; a Wi-Fi join alone cannot
establish iPad visibility or a transfer.

### Bridge paired startup

**Physical Bridge, 24G720, 2026-12-19.** This plan passed startup on
the 8897 (723,540 bytes, 2,762 blocks, zero retries, `0xfedcba00`).
The native 5 GHz link passed [bound HTTPS checks](FUSION.md#bridge-hardware-results)
after manual selection. Both roles returned the same address (result 2).
There was no peer interface. The station test does not establish AirDrop.

To reproduce the address tests on a Bridge build without changing it:

```sh
python3 -B tools/station_span.py --mapped --clock --fusion --roles "$BRIDGE_RADIO_TREE"
```

The installed code only reads addresses. A second, disposable host build
applies [role-local.patch](../trials/role-local.patch). For distinct
addresses it still uses three GETs. For a shared address it tries one
internally derived, locally administered secondary address and reads
both roles back (four GETs and one SET total). The owner and exact
request are checked again before command construction. The host tests
reject copied or changed requests and check the station address. No
address was changed on the Surface. No clock synchronization or AWDL
traffic has been demonstrated on the card.

**Physical Step, 24G720, 2026-12-19.** The private station mapper and
controller attachment passed. The radio received 723,540 bytes in 2,762
blocks with zero retries and reported ready (`0xfedcba00`). The one
cached status read after timeout reported unsupported command `0x0020`,
the antenna GET after the previous reset request. No station was published.
This stopped boot cannot be repaired by changing Wi-Fi preferences.

The [paired plan](../trials/paired-antenna.patch) leaves antenna selection
to firmware. Only the two-role PCIe 8897 startup queue omits the RF
antenna GET. No write, response substitution, frequency, power or
regulatory change. A failure of a required command still cancels startup.
The one-role daily driver is unchanged. A host test uses the actual MLAN
queue and checks 17 ordered commands followed by three address GETs for
both shared and distinct addresses. It tests 422 malformed responses.
This is a station and address survey, not a running Apple peer interface.

### Step registration

**Physical Proof, 24G720, 2026-12-19.** The 8897 accepted 723,540 bytes
in 2,762 blocks with zero retries and reported ready (`0xfedcba00`).
After the station timeout the single cached result showed stage 9:
unsupported local command `0x0243` (INDEPENDENT_RESET_CFG). It was
not the region GET discussed below. The failure veto stayed set. No
port, peer clock, discovery or transfer was observed.

The paired host zeroed its registration structure. For this option zero
requests a SET; the [NXP command queue](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_cmdevt.c#L5597-L5609)
skips it for all ones. The old fixture supplied that value independently
of the host. [Step](FUSION.md#step) sets it before MLAN registration on
PCIe 8897 only. It leaves firmware reset policy alone and does not treat
a failed command as success. The fixture now uses the same initializer;
the build checks the real registration and MLAN copy sites. The separate
peer link also takes this initializer. A queue comparison using the
vendor code reproduced one reset request with the old zero value and
none with the initializer. The other ten initial commands kept their
order. The full host run also covered 18 commands and three address GETs
for shared and distinct addresses. Test station publication before
inferring anything about the second role. There is no live AWDL interface
in this test profile.

### Startup boundary

**Physical Span, 24G720, 2026-12-18.** Both indexed BARs and the
private station mapper passed. The firmware transfer completed:
723,540 bytes, 2,762 blocks, zero retries, ready signature
`0xfedcba00`. The subsequent MLAN registration and hardware-spec
callback succeeded. The native port never appeared in 15 seconds.
A single cached status read showed init complete with failure, eight
events, last event `DRV_DEFER_CMDRESP`, role result 3 (rejected).
No second attempt. The Bluetooth USB function enumerated, but macOS
reported Bluetooth off. The independent network remained primary.
No peer interface, Apple discovery or transfer was demonstrated.

The event count is **not** a command index and rejection does not prove
a second role was queried. One candidate is the read-only region GET.
The [vendor error path](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_sta_cmdresp.c#L338-L341)
already handles lack of firmware support for this command. The previous
early check rejected every nonzero result before that path.

[Proof](FUSION.md#proof) preserves all owner, port, length, opcode and
tag checks. Only the original station GET, on 8897 during paired init,
can pass [NOT_SUPPORT](https://github.com/nxp-imx/mwifiex/blob/2e481212d262758cbd4d0fc7ea95a2ad5f704bc3/mlan/mlan_fw.h)
through to MLAN. The response must be header-only or echo an empty GET.
No change to country, channel, transmit limits or required commands.
[Tests](../tests/peer_profile.c) include both address modes, three
unsupported reply lengths and rejection of invalid echoes, wrong tags,
extra payload and unsupported mandatory operations.

On a Proof start timeout, the trial records a stop before reading cached
status once. `OrchardStartupBoundary` reports only the last validated
step or rejection and the locally queued opcode. A validated reply
does not imply completion of the vendor callback. The status cannot
authorize a retry. Keep the separate peer owner out of the station
survey; they cannot both own the second slot.

### Apple menu and peer status

On the recorded macOS build the menu treats matched combined driver
triples as display-only. Orchard does not ask Keychain for saved networks,
start an AirPods reconnect or request radio power on those trials. It
distinguishes the GPU board stop from a pending manual station. A mixed
set or a different macOS build cannot gain login power from the menu.
On the daily profile the existing one-shot Apple Wi-Fi power preference
is on by default unless the owner turns it off. A transient failure
of the kext metadata service could previously leave power unavailable
for the session even with a recognized driver. The [login check](DISTRIBUTION.md)
now uses a single snapshot and bounded metadata retries. Its independent
preflight and last check before the power request still require the
same approved driver and idle port. This is separate from an intentional
stop after a GTX fault, which the menu must not reverse.

On a connected native station, `./orchard wifi-link` reads
[CoreWLAN's current channel](https://developer.apple.com/documentation/corewlan/cwinterface/wlanchannel%28%29)
twice. Require station mode and the same band, number and width across
the two reads. The earlier Marvell association request can refer to a
network the radio never joined. Do not use it as a channel sample.
The output shows the band and whether the observed number fits the
isolated peer model (2.4 GHz channel 6 or 5 GHz 44 or 149), not the
network name or access point. For those three candidates, also compare
the 20 MHz entries from two reads of
[supportedWLANChannels](https://developer.apple.com/documentation/corewlan/cwinterface/supportedwlanchannels%28%29).
An empty or changing candidate list, a missing 20 MHz home channel,
or missing channel 6 on a 5 GHz home is inconclusive for peer use.
The [driver](../radio/peer/PeerCapability.hpp) independently requires
active channels and a country plan. Supported does not imply active.

An unsupported peer channel does not fail a Wi-Fi link. Even a match
does not establish synchronized windows or an Apple peer. The general
AirDrop check can show the same hint but never requires an access
point; the mapped role survey only points to the separate link check.
The [host test](../tests/apple_station_channel.m) checks 1,290 station
combinations and 1,536 width and list pairs without opening CoreWLAN.
On the stopped 24G720 boot, both commands returned 77 with en1 still
primary. No built-in link was present to check the real channel list.

The **AirDrop in Finder** command opens only the bundled
`com.apple.finder.Open-AirDrop` app, on click. The menu checks local
interface names for a canonical `awdl` unit. It does not probe other
devices, change visibility or treat a name as evidence of a link.
Use `./orchard airdrop` for the stricter Marvell interface check.
An actual iPhone discovery and completed transfers in both directions
remain separate tests. No other sharing service is substituted.

### Same-LAN alternative

An optional workaround uses [LocalSend](https://localsend.org/) on both
devices on the same trusted LAN. On this Mac, the notarized 1.19.0 app was
already installed; its signed ShareExtension was not registered. Registering
the existing extension and enabling it for the current user made AppKit
offer it for both a test file and plain text. No data was sent. On the
[iPhone](https://apps.apple.com/us/app/localsend/id1661733229), open LocalSend
and allow access to the local network. On the Mac select the item, then
**Share > LocalSend**. Verify the recipient before accepting. For the reverse
direction open LocalSend on the Mac. Keep confirmation enabled. To remove
the action, deselect LocalSend in macOS Sharing extensions.
This is a manual LAN transfer, not Apple AirDrop, Universal Clipboard,
or a background clipboard monitor.
