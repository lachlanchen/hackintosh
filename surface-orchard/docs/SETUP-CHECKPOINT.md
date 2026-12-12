# Setup checkpoint: 2026-11-26

Historical setup log. The trial was subsequently booted and tested, and the
normal EFI updated with rollback. See [current results](FIELD-GUIDE.md).

**Latest:** the owner reported PASS from the Ubuntu live recovery check. The
Kingston now also contains an optional, separately launched OpenCore for the
Marvell trial. Its 393 OC files and bootstrap passed readback; the original
Ubuntu GRUB and EFI loaders are unchanged. No test boot of that new tree
has been observed yet. The internal EFI was not updated. Follow
[the hardware trial](HARDWARE-TRIAL.md), not the older preparation steps below.

## Completed this pass

- A real firmware-protocol regression was reproduced: an oversized odd helper
  request bypassed the size limit and was treated as a resend. The new test fails
  against pinned upstream and passes after patch 0002. The limit is now applied
  before decoding the retry bit, matching Linux mwifiex's validation order.
- The original firmware protocol tests still pass. Additional tests cover
  malformed requests, missing prior blocks, excessive CRC retries, transfer
  failure, helper/doorbell/firmware timeouts, removed-device register values,
  already-running firmware, and failures at all six reads and three writes of
  the normal simulated transfer. AddressSanitizer and UBSan report no errors.
- The patched kext and clients build. All 27 MLAN object files and the final
  kext pass the no-SIMD disassembly check. This is static validation, not a
  kernel lifecycle or hardware DMA test.
- Thirteen Python unit tests pass for audit privacy, recovery integrity,
  case-sensitive filesystem handling, partition identity, and staged changes.
- A recovery kit containing 1,042 checksum-verified files was copied to the
  installed Ubuntu home. It contains no automatic restoration action.
- An offline EFI candidate was generated under the project's private directory.
  The configuration differs semantically only by one appended Marvell kext
  entry for x86_64 Darwin 24.4 through 24.x. Automatic firmware startup is false.

## Boot validation findings

NVRAM reports `REL-106-2025-08-17 | MOD`. The official OpenCore 1.0.6 validator
reports three pre-existing findings in both the original and candidate:

1. A custom `ACPI/Quirks/EnableForAll` key.
2. A custom `Booter/Quirks/EnableForAll` key.
3. `csr-active-config` represented by two bytes (`ff0f`), not a valid standard
   four-byte value.

The first two keys belong to a modified OpenCore schema. Exact binary provenance
has not been established. The candidate adds no new validation errors, but that
does not make the complete config fully validated. Neither custom keys nor SIP
settings were removed, normalized, or deployed. The existing machine already
reports a custom, disabled SIP configuration; this project has not changed it.

**2026-12-12 provenance update.** The embedded build ID led to
[OpenCore-Mod 1.0.6_79ea932f](https://github.com/wjz304/OpenCore_Patch_Build/releases/tag/1.0.6_79ea932f).
The 10,412,739-byte release ZIP matched the SHA-256 from GitHub's release
metadata (`a354b0e6ad39b2f8a998477984b47ba5435e40bf93bb9b0fb75d1515a217d89d`).
The private GPU profile's loader and 11 bundled drivers matched this archive
byte for byte, including OpenRuntime. HfsPlus is a separate file. The
stock November 1.0.6 OpenCore and OpenRuntime are not identical to the
installed August MOD pair. This establishes a release match, not a
security audit or independent source reproducibility. No downloaded code
was executed during that comparison. [Offline checks](NVIDIA-RESEARCH.md#manual-mapper-gate-and-boot-review-2026-12-12)
use the previously reviewed local validator, not the executable in the ZIP.
The subsequent [virtual boot regression](NVIDIA-RESEARCH.md#virtual-boot-regression)
ran selected EFI components from the hash-matched ZIP in a disposable guest.

`kmutil inspect` was used only to inspect collections. Its successful exit is
not counted as successful linking, loading, or approval of the development kext.

## Saved artifacts

- Built driver and clients: `build/marvell.zz7CY3/build/`.
- Build manifest: `results/marvell-build-verification.json`.
- Failing upstream regression: `results/firmware-fault-baseline.log`.
- Passing patched tests: `results/firmware-fault-test.log`.
- Original boot validation: `results/opencore-baseline-validation.log`.
- Offline candidate and validation report:
  `private/marvell-test-efi-2026-11-26/`.
- Recovery kit as seen from macOS:
  `/Volumes/Ubuntu/home/lachlan/SurfaceBook2-Recovery-2026-11-26`.
- Same kit from the installed Ubuntu system:
  `/home/lachlan/SurfaceBook2-Recovery-2026-11-26`.

An earlier incomplete recovery-copy attempt is retained with the
`.initial-incomplete` suffix. Use only the final folder above. The validator
caught a filename-case assumption when moving from case-insensitive APFS/FAT
to ext4. The corrected tool preserves actual names and tests that behavior.

## Next required action

The separate Kingston USB (62 GB) is connected. Its Ubuntu 24.04.2 amd64
live boot files are present. GRUB config, kernel, initrd and three main squashfs
layers match the checksums on the stick. Only an ordinary new SB2 folder was
added. From the live desktop use the single command in [LIVE-CHECK.txt](LIVE-CHECK.txt).
It mounts the installed Ubuntu root read-only without journal replay, verifies
the pinned recovery manifest and all files, then mounts the internal ESP read-only
by PARTUUID and compares the three critical OpenCore files. It prints PASS
or STOP; it does not write a report to either disk. A Darwin-only checksum
run is not a completed boot check.

The internal EFI was compared read-only against the private baseline and
unmounted. Both installed systems' loaders are present; Ubuntu carries an
Auxiliary visibility marker. A separate menu-only config and validation report
are in `private/boot-menu-2026-11-26/`. The candidate adds primary Ubuntu and
Windows entries using full device paths; no picker defaults, kernel entries,
firmware boot order or live boot files were changed. It is not installed or
boot-tested. On a future deployment re-check the baseline hash, keep the original
handy, and check for duplicate auto-discovered entries.

Do not load the Marvell kext, start firmware DMA, root-patch NVIDIA, change GPU
power settings, or write an EFI partition before the recovery check. Driver
development can continue without claiming Wi-Fi, Bluetooth, or CUDA are working.

## Research references

- [Linux firmware request validation](https://github.com/torvalds/linux/blob/master/drivers/net/wireless/marvell/mwifiex/pcie.c)
- [OpenCore 1.0.6 release](https://github.com/acidanthera/OpenCorePkg/releases/tag/1.0.6)
- [NVIDIA investigation](NVIDIA-RESEARCH.md)
