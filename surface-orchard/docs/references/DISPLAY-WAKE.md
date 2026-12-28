# Surface Book 2: internal panel black after display wake

**Recovered on 2026-11-26**, 15-inch Surface Book 2, macOS 15.7.7 (24G720),
passive GPU-visibility trial, Intel internal display, on AC. The remote
desktop remained usable. This is a tested recovery for this case, not a
diagnosed kernel defect or proof that full-system sleep works.

## December 28, Twin to plain

The owner reported another blackout before restarting. Power management
recorded display off at 21:11 and on at 21:17, then an internal boot
at 21:18. The clock-adjustment warning makes log correlation uncertain.
No evidence here singles out a GPU command or a cause. The subsequent
plain boot showed no GTX endpoint. The 12-second Intel graphics sample
passed and both panel modes were available. No refresh requested.
An idle-display assertion was used temporarily for maintenance only;
no permanent power, lock, remote access or mode change.

## Restore the panel without rebooting

Keep the remote session connected and leave the base attached. Only
for a black physical screen after wake with a usable remote desktop:
save work and use the logged-in account, not sudo. In the repository:

```sh
./orchard panel --restore
```

The restore wrapper now checks for [graphics errors](STALLS.md#intel-display-watchdog)
for 12 seconds first. A graphics restart loop or incomplete sample
blocks the mode request. Do not use the standalone helper to get around
this refusal. The check is not a fix for a hung WindowServer.

If the sample passes, this builds the reviewed helper in a temporary directory, checks the
current state and requests one app-scoped cycle. It inhibits idle sleep
only while the helper runs. Wait for the command to return. Do not
interrupt it or run a second recovery. Run `./orchard panel` without
the flag for a **read-only** preflight. Exit 77 means the configuration
was not confirmed and the wrapper never requested a display change.

### Standalone helper for development

From the repository root, build the helper once:

```sh
mkdir -p build
xcrun clang -Wall -Wextra -Werror tools/panel_mode.c \
  -framework CoreGraphics -framework CoreFoundation -o build/panel-mode
build/panel-mode
```

With no arguments it checks the configuration without changing it.
Use only the wrapper above for recovery; the raw helper lacks the graphics check.

The helper requires a single awake, active internal panel, not mirrored,
starting in its 3240x2160 Retina mode. It switches to 1620x1080 pixels for
three seconds, retaining the same 1620x1080 logical desktop and 60 Hz.
It explicitly restores the original mode in the same local process.
Both mode requests use `kCGConfigureForAppOnly`, not a permanent setting.
No admin access, GPU load, reboot, EFI edit, or global sleep change is involved.

**Observed:** `Alternate mode observed: 1; original mode restored: 1`.
The owner saw several flashes, then a stable desktop on the physical Surface.
The exact timing is useful: the image returned during the mode cycle, not
during the earlier display-only wake. A successful software readback alone
does not confirm visibility. Check the panel itself. If this fails or the
preflight refuses, do not loop the command or kill WindowServer or UU Remote.
Arrange a normal-profile boot with local access and saved work.

## What narrowed it down

| Observation on the affected boot | Interpretation |
|---|---|
| Display slept at 20:58:32 and woke at 20:58:53. Intel logged successful eDP link training after both the original wake and a second display-only cycle. | macOS reported the display link up while the physical panel remained black. |
| Main built-in panel online and awake; 1024 gamma table entries with endpoints 0 and 1 on every channel. | Neither a disconnected display nor an all-black software gamma ramp was reported. |
| Backlight 244/1388 increased to 694 with readback. No image; restored 244 with readback. | Increasing the software brightness setting did not fix the problem. |
| UU privacy mode off, user confirmed. A full-screen UU window appeared briefly, then disappeared; the panel remained black. | A remote privacy cover did not explain the persistent black screen. |
| Native Intel modeset restored the physical image. No NVIDIA driver or CUDA workload ran. | Intel panel wake or scanout state is implicated; the underlying cause and the influence of the GPU-visibility boot remain unproven. |

No automated wake hook was installed. A future controlled comparison should
record normal versus GPU-trial boot, display-only sleep versus system sleep,
and physical visibility, with an independent boot option available. Do not
provoke another failure on the user's only working display just to collect data.

### Combined lab, 2026-12-13

The owner reported a black panel before restarting the first lab boot.
Local power history shows display off at 14:42:27 and on at 14:47:31,
then off at 15:02:32 and on at 15:11:11 (UTC+8). The next boot recorded
a software shutdown cause at 15:16:07. No corresponding new kernel panic
was found in DiagnosticReports. The next lab boot still reported both
panel modes. No mode switch was requested. The logs do not establish
physical visibility, the precise onset or a Wi-Fi, Intel or GTX cause.

### Second lab boot, 2026-12-13

On AC, `binding-6` still running, the recorded display-off event was
18:05:13 and the next display-on event 19:48:22 (UTC+8). No intervening
full sleep was seen in the reviewed power history. The owner reported
the physical panel black at 19:49. Remote input and desktop access worked.
The display power states were 4/4 (wrangler) and 3/3 (backlight display).
Both expected modes were available. GPU work in the preceding interval
was host compilation and simulation, not execution on the GTX.

One `caffeinate -di build/panel-mode --cycle` returned both checks as
one. The owner confirmed the physical Surface display was back. A later
read-only preflight passed. AC display idle was 15 minutes; system idle
sleep was disabled. These settings were not changed. No second live
cycle, automated wake hook, remote disconnect or reboot was requested.
The new wrapper above uses this same helper. Only its read-only path was
tested on the live desktop; its success, refusal and failure paths were
also [tested with a mock](../../tests/test_panel_recovery.py).

The timing points to a display-wake problem but does not establish when
the physical screen went black or which component is responsible.

### Join investigation, 2026-12-14

On AC, lab binding-7, the user saw the Apple Wi-Fi list but reported a
black physical display. The power history showed display-off at 11:10:56
and display-on at 11:26:56 (UTC+8), without a recorded system sleep
between them. AC display idle was 15 minutes. The wrangler reported 4/4.
No live GTX or IR operation was running. Neither the previous unexpected
power-off nor the display issue has a proven cause.

One `./orchard panel --restore` at 11:29 returned both mode checks as
one. The subsequent read-only panel check passed; the backlight display
reported 3/3 and brightness 244/1388. Software readback alone does not
prove physical recovery. No permanent display or power setting changed.

On the later binding-8 lab boot the owner reported another black panel.
After one read-only check and one `./orchard panel --restore`, the owner
reported a flash and a stable picture before restarting into binding-9.
No change to the GPU plan, normal boot or power settings was needed for
that recovery. A working temporary modeset is not a fix for the cause.

### Fusion identification, 2026-12-16

Local time (UTC+8), build 24G720. Display off at 12:29:53, on at
12:49:41. Intel logged eDP training and a short pulse around wake. The
owner confirmed the physical display visible before one GTX identity
request at approximately 12:50:35. BOOT0 matched and the original PCI
command was restored. No training mapping, engine inventory, camera
operation, station startup or GPU workload followed.

At 13:01 the owner reported a black screen. The intervening power log
showed no further display-off and no system sleep. No matching Intel
framebuffer error, eDP transition or hang was found in the reviewed
interval between identification and recovery. This does not establish
when the image disappeared or whether the identity read contributed.

One `./orchard panel --restore` observed both mode changes. Intel reported
`fakeVBL` transaction warnings at 13:01:44 and 13:01:48 **during the
recovery**, not before it. The owner confirmed the picture returned.
The read-only mode check passed. The combined trial was stopped for
the rest of the boot; return to ordinary macOS, not another GPU test.

### All Devices idle wake, 2026-12-16

On the separate `all.cfg` boot, macOS 24G720 logged display off at
18:55:06 and on at 19:17:29 (UTC+8) on AC. The Intel framebuffer logged
eDP power-up, successful link training and a short pulse on port A in
the wake second. The owner subsequently found the physical panel black.
The coordinated trial had not issued a GTX identity, mapping or inventory
request. No new camera or radio action had run. This episode shows the
symptom does not require a GTX request; the cause remains unconfirmed.

One `./orchard panel --restore` observed the alternate mode and restored
the original Retina mode. Intel logged fakeVBL messages during the mode
changes at 19:18:10 and 19:18:14. The owner confirmed the physical image
returned. A subsequent `./orchard panel` passed, the per-boot stop was
recorded, and `./orchard check-fusion-boot` returned 77. No reboot,
power-policy edit or permanent display-mode change was required.

### Second All Devices wake, 2026-12-16

On the boot that started at 19:42:55 (UTC+8), the GPU identification
finished at 20:25:11. A single memory request failed during mapper
selection at 20:31:29. The per-boot stop was already in place when
macOS recorded display off at 20:41:43 and on at 20:42:03. The owner
reported a black physical screen after the OS had declared it on.

Remote access still worked. One read-only panel check and **one**
`./orchard panel --restore` completed at 20:43. Both mode transitions
were observed and the owner confirmed the picture returned. No login,
reboot, persistent mode or power setting change was needed. The display
log describes OS state, not visible pixels. These observations do not
prove a GPU fault or exclude one. Never continue the trial on a boot
that lost the physical panel.

Later on that same stopped boot, macOS again recorded display off at
21:20:39 and on at 21:21:57 (UTC+8). The physical screen was black.
One refresh at 21:23 observed both mode changes, the owner confirmed
the desktop returned, and the read-only panel check passed. No new
device request intervened. This recurrence after display idle is a
reason to investigate the Intel panel wake path separately. No power
policy change, recurring refresh or login hook was applied.

On 2026-12-17 (UTC+8), still on the same stopped All boot, macOS logged
display off at 09:07:23 and on at 10:04:38. The owner reported a black
panel at 10:06. A single refresh observed the alternate mode and restored
the original at 10:06:58. Physical recovery on this occurrence was not
independently confirmed before shutdown. No new GTX operation occurred
in this interval. The next boot had a visible display. Keep panel wake
separate from any claim of GPU acceleration or a permanent display fix.

### Dock, 2026-12-20

On AC, system idle sleep was 0 and display idle sleep was 15 minutes.
Power history recorded display off at 17:47:55 and on at 18:46:16
(UTC+8), without a full system sleep. The owner reported a black panel
at 18:46. The GTX requests had already finished; only host-side code
tests were running. The combined hardware trial was stopped for this boot.
At 18:47 one `./orchard panel --restore` observed the alternate mode
and restored the original Retina mode. The owner confirmed the picture
returned. This is recovery after idle, not proof of a GPU cause or a
permanent fix. No display timer, boot configuration or login hook changed.
