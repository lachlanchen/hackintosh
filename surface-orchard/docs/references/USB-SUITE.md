# Surface Book 2 USB hardware suite

The normal macOS boot after a cold restart attached the tested Marvell
controller and reported firmware registered/initialized. It still exposes
only a scan count. The installed Ubuntu and the Kingston now have distinct
mounts. All 1,042 recovery backup files and the previously used 380-file
passive profile were checked. The suite added 1,148 files in a new directory
and an opt-in GRUB menu. No internal EFI or existing USB boot entry changed.

1. Save work. Attach the keyboard base and AC. Keep the USB inserted.
2. Shut down and boot USB with Volume Down + Power. At Ubuntu GRUB press
   `c`, type `configfile /orchard.cfg`, and press Return.
3. Choose **Full hardware trial**, then select the usual macOS volume without
   setting a default. Log in and check the physical desktop before leaving.
   If boot fails, turn off, remove the USB and boot normally. Do not format
   the stick or change firmware security settings.

The full profile adds the single-register GPU identity probe on the tested
GPU-visibility configuration and the manual-start Wi-Fi scan-list build.
The second and third entries isolate Wi-Fi and GPU respectively. No GPU
power-on fallback, new Type Cover driver, system-volume patches or CUDA
runtime is enabled. The pieces have not yet been qualified together.

**After login:** `python3 tools/orchard_postboot.py` inspects the running
boot without hardware commands. The per-user trial observer records the
same allowlisted information under `private/last-trial-login.json` on
trial logins only; check its boot session before using a saved result.
It needs no administrator privilege and does not record SSIDs, passwords
or Bluetooth peer identifiers. Remove its plist from `~/Library/LaunchAgents`
to prevent subsequent login runs. No timers or keep-alive job are installed.

First confirm the panel and GPU identity state, the exact scan-list UUID
and the existing network route. The normal startup daemon intentionally
does **not** upload firmware on that UUID. Start the already installed,
hash-verified firmware manually in a supervised trial; a new PCI driver
can hang. With the core ready, open **Orchard > Scan Nearby**, select a
real listed network, and enter its WPA2-Personal password in the secure
field. Protected is not proof of WPA2-Personal: WPA3-only and enterprise
authentication are unsupported. Do not confuse a scan, association, DHCP,
actual traffic, or Bluetooth USB enumeration with one another.

Pairing, audio, touchscreen taps, trackpad typing/gestures and real sleep
require separate tests. Do not put a remote-only session to sleep or
take down its working network. See [display wake recovery](DISPLAY-WAKE.md).

## Normal restart with the Kingston attached (2026-11-26)

An ordinary restart returned this machine to normal macOS with the stick
inserted. A new kernel boot session, the normal Marvell build, Intel graphics
accelerator and absence of the GTX under its bridge identified the profile.
This verifies one restart, not a permanent firmware boot-order guarantee.

On that boot the FAT stick and the installed Paragon Linux volume again
appeared at case-colliding paths. Both paths actually resolved to the Linux
device; the Kingston did not mount at the configured dedicated path, even
though its UUID still matched the fstab entry. The one-time publisher
recorded zero verified USB trial files in this boot session. It did not copy
the aperture trial. Spotlight refused ordinary unmounts; no force unmount,
raw filesystem write or change of the internal EFI followed. Do not select
`/aperture.cfg` based on the existence of the offline profile.

If macOS cannot separate the mounts, use the prepared copy on the **installed
Ubuntu** with the stick connected: `python3 ~/Orchard-GPU-Trial/publish_aperture_linux.py`.
Require a successful readback before selecting the aperture trial. Leave
normal macOS selected when no one can recover a hung probe at the machine.
