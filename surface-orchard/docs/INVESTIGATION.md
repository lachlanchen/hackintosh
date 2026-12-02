# Investigation checkpoint: 2026-11-26

## Scope and boundaries

The user requires operation inside macOS on this Surface Book 2. Do not replace
that requirement with Linux, Windows, a VM, or remote training. Intel Metal is
useful progress toward local training, but is not a substitute claim of CUDA.

No experimental kext has been loaded. No EFI, NVRAM, SIP, boot arguments, USB map,
mouse settings, or Bluetooth settings were changed. EFI was mounted read-only
for inspection and copied under the Git-ignored private directory. Do not reboot
until the user has saved work and a known-working independent boot path exists.

## Hardware evidence

Current system: macOS 15.7.7 (24G720), Intel i7-8650U, 16 GB RAM. The SMBIOS model
and graphics properties are spoofed and should not be mistaken for real hardware.

| Device | Evidence | Interpretation |
| --- | --- | --- |
| Wi-Fi | Current PCI `11ab:2b38`, no attached driver | Marvell AVASTAR 88W8897 |
| Bluetooth | Current USB tree lacks `1286:204c`; historical Ubuntu log contains it | Device enumeration must be solved before selecting a macOS USB transport |
| Intel GPU | Current AppleIntelKBLGraphics/IntelAccelerator; tested Metal queue | Working compute, not just a displayed Metal capability |
| NVIDIA | Historical PCI `10de:1c20`, mapped by NVIDIA's installed supported-gpus.json to GTX 1060 | Pascal; absent from the current macOS PCI tree; VRAM not measured |
| Existing network | Realtek USB `0bda:c811` and its loaded driver | Preserve this working connection throughout experiments |

The existing EFI enables `SSDT-RMDGPU.aml` and sets `disable-external-gpu=1`
on the integrated GPU. Strings in that SSDT reference `_SB.PCI0.RP05.HGOF` and
`_INI`; this is consistent with a GPU power-off table, but it has not yet been
fully decompiled. Removing these settings would not supply a GPU driver and can
affect power, heat, and boot reliability. Leave them unchanged for the Wi-Fi test.

The USB map already contains HS06 with internal connector type 255. Current
HS06 has no child device, no connections, and no enumeration failures. Adding
another port-map entry does not address that observation.

Historical Linux dmesg reports Wi-Fi firmware download completing at 8.906603s,
then USB `1286:204c` appearing at 9.799654s. The firmware is 723,540 bytes, matching
the experimental port's image size. This chronology supports testing shared
firmware initialization first; it does not prove Bluetooth will enumerate or work
under macOS afterward. No Bluetooth driver has been implemented in this project.

## Intel computation and training

`gpu/MetalTrainingProbe.swift` creates an explicit Metal device and command queue.
It dispatches an affine kernel and compares all 4,096 outputs against CPU results.
It then uses Apple's MPSGraph autodiff and SGD on a 512-sample linear model for
200 steps. Both the initial loss and first parameter update are checked against
independent CPU calculations, and final weights must approximate `[2, -3, 0.75]`.
Every training step also checks that loss and weight tensors belong to the
selected Metal device. Repeated runs passed, including the reproducible script.

Observed initial loss: 4.7390332. Final loss: approximately 1.23e-11. Training took
about 3.3 seconds in the first run. Device name reported by Metal: Intel UHD
Graphics 617. This name reflects the configured graphics identity, not a new GPU.

This verifies a small training operation using the existing GPU framework. It
does not establish CUDA, PyTorch MPS support, transformer training, useful speedup
over CPU, or enough memory for a particular model. Modern PyTorch's published Mac
requirements must not be confused with this native MPSGraph test.

The initially selected Command Line Tools installation failed Swift module
imports with duplicate SwiftBridging definitions. The matching compiler and SDK
from `/Applications/Xcode.app` compile the test successfully. No global toolchain
configuration was changed.

The hardware-audit unit tests pass three cases covering nested PCI devices,
USB identity filtering, and removal of platform identity/NVRAM from the boot
report. These tests validate report handling, not driver correctness.

## Experimental Marvell driver

Pinned upstream: `samjay22/MarvellW8897` at
`18c4ea50b2f759e08668e491bc1dc0b44eb89007`.
Dependencies: MacKernelSDK `3f750085caa17ec3a7880f11c11bf4f48cd6a164` and
NXP mwifiex `2e481212d262758cbd4d0fc7ea95a2ad5f704bc3`.

Upstream reports intermittent real network traffic on a Surface Pro 4 running
Sequoia Recovery, not reliable operation on this Surface Book 2. It uses an
Ethernet-style interface; the standard macOS Wi-Fi menu is not implemented.

Our patch addresses three concrete issues before hardware testing:

1. The separately compiled NXP C sources lacked `-mkernel`; disassembly showed
   `xorps`/`movups` in ordinary routines. Add kernel, no-red-zone and no-SIMD flags.
   Also disable SIMD in the Xcode kernel target: its variadic print callback had
   conditional XMM saves even with the existing `-mkernel` setting. Artifact
   checks disassemble all 27 MLAN objects and the final kext for SIMD registers.
   This addresses a build hazard, not a proven cause of upstream disconnects.
2. Require `MarvellAutoStart=true` before scheduling automatic firmware startup.
   The shipped personality sets it false. Manual root requests remain possible.
   This is not a fully passive driver: attach still enables memory decoding,
   disables bus mastering, maps BARs, and reads registers. Loading can still fail.
3. Restrict user-client initialization using the same administrator privilege
   check already used by upstream firmware operations. Raw register reads/writes
   previously lacked that check. Kernel enforcement still needs runtime testing.

Build success and firmware simulation are not proof of real PCI DMA, interrupt
delivery, radio operation, reconnection, or safe unload. The Xcode 16.2 build warns
that the upstream 15.4 deployment target is newer than its 15.2 SDK; no APIs newer
than the SDK were needed to compile, but the resulting kext remains untested on
the running 15.7.7 kernel. The entire driver has not received a concurrency or
security audit. It is not ready for unattended installation.

## Next hardware test

The user has installed Ubuntu and Windows and an Ubuntu boot USB, and prefers
not to prepare another USB. An Ubuntu live USB is an acceptable recovery route
if it boots directly through firmware and can access both the internal FAT EFI
partition and a known-good backup. It need not boot macOS itself. The existing
internal OS installations may share the affected EFI, so are not independently
verified recovery paths merely because they are installed.

The original backup lives on macOS APFS. A subsequent setup pass copied a
checksum-verified recovery kit onto the installed Ubuntu volume under
`/home/lachlan/SurfaceBook2-Recovery-2026-11-26`. No USB bootloader was replaced
and no partition was formatted. Recovery still needs an actual independent boot
and read-only EFI check. The user has offered to reboot manually when requested;
do not trigger an automatic reboot. See `SETUP-CHECKPOINT.md` for newer results.

1. Verify the existing Ubuntu USB can boot and access the EFI and backup, or
   verify a separate known-good OpenCore boot. The private backup alone is
   insufficient. Do not erase an existing USB or reinstall an operating system.
2. Prepare a separate experimental boot copy, leaving internal EFI untouched.
   Check OpenCore configuration and kext dependency order with the matching
   validator. Keep automatic firmware startup false. Do not change GPU settings.
3. Boot the experiment, confirm attachment, and collect a before-state audit.
   A panic or attach failure is a failed test, not a reason to install internally.
4. With logs and rollback ready, use the built root client for one controlled
   firmware upload. Inspect HS06 and USB `1286:204c` again before starting MLAN.
5. If firmware succeeds, test MLAN initialization, scan, manual WPA2 association,
   DHCP, and traffic through this interface specifically. Keep credentials out
   of command histories and Git. Do not mistake Realtek traffic for Marvell success.
6. Only after reliable traffic, test reconnect, sleep/wake, sustained transfer,
   error recovery and Bluetooth transport attachment. Retain failure logs locally.

Runtime privilege checks, firmware timeout handling, DMA cleanup, interrupt
teardown, and stop/start races require dedicated testing before everyday use.

## NVIDIA/CUDA gap

The last NVIDIA macOS CUDA release was 10.2, whose Mac installation guide targets
macOS 10.13. NVIDIA's open kernel modules target Linux, Turing or newer, and require
matching firmware and user-space components. They are not a source drop for this
Pascal GPU on macOS 15. A PCI ID match or ACPI power-on change cannot replace GPU
memory management, command submission, firmware handling, synchronization, and
the compatible CUDA user-space stack.

No NVIDIA driver or CUDA compatibility layer has been written, installed, or
tested here. A future implementation would need a separately scoped architecture
and source/license review, then device bring-up, bounded command execution, and
independent numerical tests before any training claim. There is no verified
completion timeline or evidence that the entire requested stack can be delivered.

Follow-up research found OCLP's Pascal non-Metal graphics compatibility path.
This narrows the earlier discussion: the lack of a supported CUDA stack does
not rule out all experimental Pascal graphics acceleration. See
`NVIDIA-RESEARCH.md` for the exact source, limitations, and missing CUDA evidence.

## References

- [Experimental macOS Marvell source and limitations](https://github.com/samjay22/MarvellW8897)
- [Linux Surface Book 2 hardware notes](https://github.com/linux-surface/linux-surface/wiki/Surface-Book-2)
- [Linux mwifiex documentation](https://wireless.docs.kernel.org/en/latest/en/users/drivers/mwifiex.html)
- [Clang kernel red-zone and implicit-float handling](https://clang.llvm.org/doxygen/Clang_8cpp_source.html)
- [CUDA 10.2 macOS installation guide](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
- [NVIDIA open kernel module requirements](https://github.com/NVIDIA/open-gpu-kernel-modules)
- [Apple PyTorch platform requirements](https://developer.apple.com/metal/pytorch/)
- [Ubuntu live-session file access](https://ubuntu.com/tutorials/try-ubuntu-before-you-install)
