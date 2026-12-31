# NVIDIA follow-up: graphics patches are not CUDA validation

The supported NVIDIA CUDA stack ends at macOS 10.13. That does not mean every
form of Pascal graphics acceleration on newer macOS is impossible.

OCLP's current source includes a Pascal-targeted NVIDIA Web Driver patch set.
It installs old NVIDIA binaries plus shared non-Metal graphics compatibility
patches, requires a Kernel Debug Kit on Ventura and later, and includes OpenCL
compiler restoration. The maintainer's issue tracks non-Metal support through
Sequoia with known limitations, including dual-GPU graphics switching problems.

This is a concrete research route, but it has not been tested on this Surface
Book 2. Its internal display uses Intel graphics, the NVIDIA device is powered
off/hidden by the normal boot setup, and graphics switching/power management are
separate from binary patch compatibility. The reviewed patch set does not establish
a working CUDA runtime or model-training framework on this machine. Do not label
non-Metal desktop acceleration or OpenCL as CUDA.

Before considering this route:

1. Obtain a verified recovery boot and system-volume rollback, not just an EFI
   backup. These patches replace system components outside EFI.
2. Decompile and understand the GPU power-off ACPI table, then test PCI detection
   in isolation from wireless experiments. Keep a working Intel display path.
3. Review the exact OS-build/KDK/payload combination and Surface-specific power
   behavior. Do not run the patcher's installation or root-patching workflow yet.
4. Independently validate driver attachment, compute API device enumeration,
   memory copies, kernel execution and numerical results before trying training.
5. Any CUDA experiment needs its actual driver/runtime/library versions pinned
   and tested. Current evidence does not show that combination exists here.

Sources:

- [OCLP NVIDIA patch implementation](https://github.com/dortania/OpenCore-Legacy-Patcher/blob/main/opencore_legacy_patcher/sys_patch/patchsets/hardware/graphics/nvidia_webdriver.py)
- [Maintainer non-Metal issue](https://github.com/dortania/OpenCore-Legacy-Patcher/issues/108)
- [NVIDIA CUDA 10.2 macOS guide](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
- [NVIDIA release notes identifying CUDA 10.2 as the last macOS release](https://docs.nvidia.com/cuda/archive/10.2/cuda-toolkit-release-notes/index.html)

No NVIDIA binaries, root patches, ACPI power changes, or CUDA packages have been
installed by this project.

## Surface Orchard: hardware and API checkpoints

The 109-byte enabled SSDT-RMDGPU was disassembled offline using upstream
ACPICA iASL 20241212 (commit 7dae72155bf06b0edda9f3aea713da1d48c1c418).
It defines RMD1._INI, which unconditionally calls the external, zero-argument
method _SB.PCI0.RP05.HGOF. The implementation of HGOF is not in this table.
This proves the call exists, not that removing it will power the GPU correctly
or make it safe to detach the base. The original table remains enabled.

There are two different compatibility targets:

1. **Source-level numerical operations.** The first implementation, in
   [sgemm.hpp](../gpu/sgemm.hpp), accepts host buffers and computes
   C = alpha * op(A) * op(B) + beta * C on an OpenCL GPU. It supports
   column-major leading dimensions, padding and both transpose flags. An
   explicit Intel validation run matched a separate CPU oracle for 32 cases
   including beta=0 with NaN input C. The GTX-only run returned unavailable.
   Host buffers, synchronous readback and a simple kernel make this a reference
   adapter; it is not a drop-in cuBLAS library or a performance claim.
2. **Binary CUDA execution.** This would require a usable device and command
   submission backend, owned per-context device allocations, transfer and
   synchronization semantics, a supported kernel code format, launch/error
   behavior, and user-space libraries for the intended framework. Exporting
   CUDA symbols without these properties would not run CUDA programs.

Keep GPU power experiments on a separate test boot from the radio trial. Before
adding more numerical operations: identify the firmware method implementation,
verify attach and wake with the base connected, preserve Intel display output,
and run the unchanged GTX-only test. There is no CPU or Intel fallback in that
mode. An OpenCL pass on Pascal would still not validate a CUDA kernel.

## Live firmware follow-up

During the successful wireless trial, `tools/read_acpi.m` retrieved 14
checksum-verified AML tables via the public IORegistry property API. They
remain private. A merged disassembly encountered duplicate objects; the
machine's DSDT alone decompiled successfully. The actual RP05.HGOF checks
base/GPU presence, deasserts power and waits for the power-status signal;
RP05.HGON checks presence and enumeration first, requests power, waits for
acknowledgement, and takes a timeout/notification path on failure. These are
firmware operations, not CUDA drivers. Neither method was invoked by this work.

`tools/stage_gpu_visibility.py` prepared a private, offline config derived from
the pre-wireless baseline. It disables only the injected power-off SSDT and
removes the integrated graphics property that suppresses the external GPU.
The candidate added no validator findings. It was not installed or booted;
the normal wireless config deliberately retains both original GPU settings.

## Compute-only migration gates

The isolated visibility configuration is now packaged separately from the
wireless trial. Normal-boot acceptance still stops at PCI enumeration: the
physical GTX 1060 was absent. A loader or compiler change alone cannot advance
that result.

1. With the base attached and Intel still driving the panel, record an actual
   10de:1c20 PCI function on an isolated boot. Establish a repeatable cold boot
   before attempting sleep. Do not detach or suspend during active GPU work.
2. Separate the low-level backend (power lifecycle, memory ownership, transfers,
   bounded submission and completion) from the compute frontend. First target
   transfer/readback and one bounded command, not display ownership. A port of
   NVIDIA's [open Linux kernel modules](https://github.com/NVIDIA/open-gpu-kernel-modules)
   is not an available Pascal backend (Turing and newer). Mesa's [NVK](https://docs.mesa3d.org/drivers/nvk.html)
   covers the Pascal generation, but uses the Linux Nouveau kernel interface.
   Its hardware/compiler work is relevant research; its Vulkan frontend is
   neither a Darwin transport nor a CUDA driver. Legacy non-Metal patches are
   a separate experimental route and require a system-volume rollback.
3. Test context isolation, device allocations, host/device transfers and fenced
   kernel completion before promising a CUDA frontend. The independent probe
   in `gpu/cuda_pascal.py` resolves the exact PCI function to a
   [CUDA driver device](https://docs.nvidia.com/cuda/archive/10.2/cuda-driver-api/group__CUDA__DEVICE.html),
   requires compute capability 6.1, and loads a small
   [PTX](https://docs.nvidia.com/cuda/archive/10.2/parallel-thread-execution/index.html)
   training kernel. It requests 24 gradient updates and compares 32 parameters
   with a CPU reference after every step. CPU is verification only.
   Exit 77 means prerequisites missing, not success. The real PTX path has not
   executed on this system; passing it would be a small compute milestone,
   not PyTorch support or good training throughput.

## Conditional cold-boot power trial

The running Mac exposed an active Intel accelerator, the physical RP05 PCI
bridge at 00:1c.4, and an ACPI hotplug device with HID MSHW0153. The GTX-only
CUDA probe still exited 77 without a GPU command. On this captured firmware,
SHPS revision 1 function 5 receives a **device-presence indication**, not a
generic "enable GPU" command. On insertion it calls the firmware's guarded
HGON, notifies the parent PCI bridge, and returns a one-byte acknowledgement.
The [Linux Surface hotplug driver](https://github.com/linux-surface/surface-hotplug/blob/92b0550e85d0a249ad958e390b8f20c6b400dafa/module/surface_hotplug.c)
likewise supplies the measured presence as an ACPI integer. It also handles
runtime IRQs; the separate Orchard experiment deliberately does not.

The [trial SSDT](../gpu/acpi/SSDT-OGPU.dsl) supplies exactly one cold-boot
insertion notification **only** on Darwin with the expected device and root
port, presence asserted, power-good deasserted, and the function advertised.
Presence and power are sampled again immediately before dispatch. It never
requests removal, overrides latch behavior, forces clocks, directly writes
GPIO, or retries. The firmware still performs the actual hardware operations.
There is no guarantee early boot has installed all the required region
handlers, that hotplug will work, or that detach, sleep, thermals or CUDA work.
Keep the base attached and the machine on AC for this isolated test.

Two different offline checks were performed. The pinned real DSDT and trial
table loaded together for a namespace-only inspection (no physical calls).
The **compiled** trial AML then ran twice in each of 14 synthetic scenarios
in ACPICA 20241212. These cover identity and OS mismatch, missing or changed
presence, pre-existing power, invalid firmware replies, no power-good, wrong
endpoint identity, and one successful request. The successful simulation is
not a hardware result. The optional package was read back and compared against
the original visibility-only folder; exactly the new AML and config entry
differ in the boot payload. No additional OpenCore validator findings; the
existing baseline findings remain. No USB, ESP, NVRAM or system files changed.

Reproduce with the already pinned ACPICA source under `build/`:

```sh
make -C build/acpica-20241212/generate/unix -j2 iasl acpiexec
python3 tools/build_gpu_presence.py private/trial-acpi/0002-DSDT.aml build/gpu-presence-verified
python3 tools/stage_gpu_presence.py private/efi-2026-11-26/EFI \
  private/experiments/gpu-visibility build/gpu-presence-verified \
  build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate private/gpu-power-fallback
```

Both scripts require a new local output folder. The firmware review is pinned
to this DSDT's content hash. Do not transplant the pin or the GPIO selectors
to another model, firmware revision, or macOS configuration.

**Hardware order:** Start with the previously prepared `gpu-visibility` boot
after Kingston recovery readback. If 10de:1c20 is visible, skip this power trial
and investigate the compute backend. If the visibility boot succeeds but the
endpoint is still absent, inspect the bridge and firmware state before choosing
this separate fallback. Never merge the power trial into the normal EFI. Stop
on a failed boot or unstable Intel display; there is no automatic second
attempt. Verify PCI, device-matched execution, and numerical results as
separate checkpoints.

### First boot: identify the device before choosing a power or driver test

The historical Ubuntu boot log from **this machine** enumerated PCI device
10de:1c20 at 0000:02:00.0, behind the 00:1c.4 bridge. Its class was 0x030200
(3D controller), not a VGA display controller. The three memory apertures
reported were 16, 256 and 32 MiB. These are BAR sizes, **not** measured VRAM,
and firmware addresses from Linux must not be reused on macOS. The installed
Windows driver's INF also lists this PCI device with Microsoft subsystem
0024:1414; a driver match in an INF is not evidence of current GPU execution.

On the normal macOS boot, IORegistry reports the Intel RP05 PCI device at
00:1c.4, with an IOPCI2PCIBridge child but no enumerated 10de:1c20 endpoint.
The CUDA probe now searches that physical subtree, never an unrelated adapter.
A matching device with an unusable BDF is reported as **present**; don't use
the power fallback in that case. If the bridge cannot be identified, its
endpoint state is unknown. Only trial-boot evidence can establish which branch
applies next. Even an empty subtree is not proof of electrical power state.

For the legacy NVIDIA route, the running Mac also has neither CUDA.framework
nor its Unix library, and no loaded NVIDIA/CUDA kernel component was found.
The [NVIDIA Mac installation guide](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
identifies a separate CUDA kernel extension and explains that the Unix library
points to the framework. The [OCLP graphics payload](https://github.com/dortania/OpenCore-Legacy-Patcher/blob/main/opencore_legacy_patcher/sys_patch/patchsets/hardware/graphics/nvidia_webdriver.py)
lists Pascal graphics drivers, not that CUDA extension or framework. Do not
install the historical CUDA package into Sequoia to fix an absent PCI device,
or treat a Web Driver graphics attach as a CUDA result. No vendor software was
downloaded or installed for this check.

### Kingston ready for the first hardware boot

The reconnected 62 GB DataTraveler was identified by its USB parent, recovery
helpers, installed Ubuntu volume UUID, backup manifest and rollback pins.
`tools/usb_gpu_visibility.py` verified all 1,042 backup files and copied only
the passive GPU trial to a new `/SB2/gpu-visibility` folder on the stick.
All 380 payload files passed SHA-256 readback. The root `/gpu.cfg` shortcut
chainloads that folder's OpenCore. The existing GRUB configuration still
matched the Ubuntu media checksum. The normal internal EFI, USB default
loader, earlier radio trial, and rollback files were not replaced. The more
invasive power notification is **not** included.

Save work, leave the base attached and the USB inserted, shut down, and use
the Surface Volume Down + Power USB boot. At the Ubuntu GRUB menu press
`c`, enter `configfile /gpu.cfg`, then select the usual macOS volume in
OpenCore without setting a default. Do not choose the Ubuntu installer or
change Secure Boot. If the trial fails, power off, unplug the Kingston, and
start normally. If it boots, confirm the profile and Intel display, then run
`python3 gpu/cuda_pascal.py` to check the GTX behind RP05. A successful USB
readback does not prove a successful trial boot, GPU attachment, or training.

### Passive trial boot: PCI confirmed, compute unavailable

On macOS 15.7.7 (24G720) the passive boot enumerated Intel RP05, its PCI
bridge, and GFX0 at **0000:02:00.0**, NVIDIA 10de:1c20, Microsoft 1414:0024,
revision A1, class 030200. PCIe link status reported 8 GT/s x4. The first three
memory BARs are 16, 256 and 32 MiB; none measures installed VRAM. Intel still
drives the display. The NVIDIA device has a generic framebuffer and power
management, not an NVIDIA compute accelerator. **Skip the presence/power
fallback on this boot.** No new power request or GPU reset is needed.

Use `ioreg -a -l -r -p IOService -n RP05`: without `-l`, a named descendant
without its PCI properties can look like a missing GPU. The GTX-only CUDA
probe now resolves the BDF and exits 77 because no macOS CUDA driver library
is installed. The independent GTX-only OpenCL test also returns unavailable.
No NVIDIA kernel or training step has run.

The [combined lab](NATIVE-WIFI.md#combined-lab) reuses these visibility
settings. It does **not** include the aperture or mapper kext. On the
recorded Microsoft endpoint, `./orchard gpu` reads cached registry
[link status fields](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L531-L544)
and the lengths in the x86 [assigned-addresses tuples](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIBridge.cpp#L4007-L4038).
It does not map or print addresses. A malformed length, missing BAR,
duplicate memory window or ambiguous device is not a match. Exit 77 on
the passive lab boot is expected even if PCI enumeration matches.

### Cached PCI queries

On 24G720, these commands report macOS registry observations only:

```sh
./orchard gpu --help-query-gpu
./orchard gpu --query-gpu=name,pci.bus_id,pcie.link.gen.current,pcie.link.width.current --format=csv
```

This is a small subset of [NVIDIA's CSV query vocabulary](https://docs.nvidia.com/deploy/nvidia-smi/index.html),
not NVIDIA's executable or [NVML](https://developer.nvidia.com/management-library-nvml).
No driver call, PCI configuration access or power request. The unqualified
`./orchard gpu` still reports the trial, including any stop. CSV success
does not remove that stop or indicate that the card is initialized.
Unknown fields such as GPU temperature and memory utilization are errors.
The [query](../tools/check_gpu.py) requires the same Microsoft subsystem,
silicon revision, bridge and endpoint lifetimes in two snapshots. Both
ends must agree on negotiated speed and width. For maximums take the lower
of the two [link capabilities](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L499-L506).
A missing, ambiguous or changing link returns 77 without a partial row.

On the 2026-12-17 stopped test boot, both readings showed PCIe Gen 3 x4
at 00000000:02:00.0. The endpoint advertises x16 but the bridge advertises
x4. These are cached values, not a current bandwidth measurement. No
NVIDIA management executable was found on the command path and the Mac
CUDA framework and driver library were absent from the tested locations.

On December 31, `python3 -B gpu/cuda_pascal.py --preflight --cubin`
reported two independent blockers on plain boot: no stable matching GTX
below RP05, and no CUDA driver library at either supported macOS path.
Previously the endpoint check hid the library result. File inspection
does not load a library or initialize the card; a USB entry that exposes
the PCI device would not by itself supply that driver library.

### OrchardML PCI subset

[OrchardML](../gpu/orchard_ml/OrchardML.c) is an **explicitly linked**
subset of the [NVML 13 C ABI](https://github.com/NVIDIA/nvidia-settings/blob/c6fd6b460a458e24e73c964986cef582670cd5dd/src/nvml.h).
It is not NVIDIA's driver, NVML distribution, `nvidia-smi` or CUDA.
No global installation, library replacement or device open. The
[registry reader](../gpu/orchard_ml/SurfacePCI.c) checks the Surface PCI
path twice for every result. If a device disappears, changes identity or
has inconsistent link status, close all references and initialize again.
Never treat an RP05 link without its endpoint as a GPU.

```sh
python3 -B tools/build_orchard_ml.py
# Optional: test the actual Python binding, without installing a package.
python3 -m pip download --only-binary=:all: --no-deps -d build/orchard-ml nvidia-ml-py==13.620.70
python3 -B tools/build_orchard_ml.py --client build/orchard-ml/nvidia_ml_py-13.620.70-py3-none-any.whl
```

The build pins the header and optional wheel by SHA-256. Use
`--header /path/to/nvml.h` offline. Link PCI clients to
`build/orchard-ml/libOrchardML.dylib` with an explicit loader path. The
count, index, two bus-ID forms, name, PCI identity and current/maximum
link generation and width are supported. Memory and CUDA queries return
unsupported; no BAR length becomes a memory reading. With no device,
normal initialization reports driver not loaded; `NVML_INIT_FLAG_NO_GPUS`
permits an empty enumeration.

On December 21 the [client check](../tests/orchard_ml_live.py) on plain
macOS returned zero, matching the independent registry snapshots. The
[controlled C records](../tests/orchard_ml.c) tested a matching GTX, link
changes, removal, invalid handles and 1,200 concurrent nested sessions
under address/undefined and thread sanitizers. No positive live GTX
reading from this library has been established yet.

### Lost endpoint during a passive boot

**2026-12-15.** The private login record from the binding-12 lab saw the
expected Microsoft endpoint. Later on the **same boot**, the owner
reported that the base remained attached. The RP05 bridge still reported
a cached 8 GT/s x4 link and the Intel accelerator was present, but the
downstream bridge had no PCI child. No system sleeps or wakes were
reported. The endpoint was already absent before this session's Marvell
firmware start. The cause and exact removal time are unknown. No rescan,
power method or GPU operation was attempted.

`./orchard gpu` now compares two live observations and checks the
owner-only login report for the same macOS boot. A complete earlier lab
record can flag a disappearance. New login reports also include a digest
of the two transient IOKit IDs, so a change at the same address can be
detected. These samples do not prove continuous presence between reads.
The log cannot qualify a device. A changed driver result or registry
generation blocks even a nominally successful mapper report.

### Next driver test: identify GP106 through BAR0

[OrchardGP106Identity](../gpu/gp106/OrchardGP106.cpp) is a native x86_64
IOKit diagnostic, **not a compute driver**. It has its own matching category
and requires an explicit one-byte trial property, exact PCI identity, BDF
and revision. If memory decoding is already enabled, the power capability
reports D0 and BAR0 is 16 MiB, it maps only the first 4 KiB read-only,
rechecks the PCI conditions, reads PMC_BOOT_0 once, and releases the mapping.
It exposes no userspace memory access, does not request power or bus mastering,
and does not implement suspend, detach, DMA, clock changes or submission.
The identity field follows [Nouveau's GP106 identification](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c).
Even when all checks pass, an unexpected hardware power loss can make MMIO
unsafe. Keep the base attached on AC and do not suspend during a trial.

Build with `bash scripts/build_gp106.sh` (Apple macOS 15.2 SDK);
run `python3 tools/stage_gp106_identity.py /path/to/built/OrchardGP106Identity.kext`
to prepare or compare the **offline** profile. It preserves the passive
configuration, adds only the opt-in property and build-bounded kext, and
introduces no additional OpenCore validator findings. Host identity tests
passed. All 298 imports appear as global definitions in the installed BootKC;
this is **not** proof of linkability or runtime attachment. Offline auxiliary
collection linking was not completed: kmutil requested the matching 24G720
Kernel Debug Kit, which is not installed. Do not substitute a nearby build.

The 382-file package is **not deployed**. During recovery verification the
Kingston mount returned an I/O error and would not unmount normally after a
volume-name collision. No new trial, repair or forced unmount was attempted
on that USB. Restore a clean read-only mount and verify the recovery manifest,
rollback pins and existing passive trial before publishing any new entry.
After an isolated test, `ioreg -r -d 1 -l -c OrchardGP106Identity` should
report the identity state. Only `GP106-identified` with matching BOOT0 is
a silicon readback; a missing service or any other state is not a pass.
Even a correct GP106 read is not a memory transfer, kernel launch or CUDA.

### Compiled training kernel for the physical acceptance test

Run `python3 -B gpu/cuda_pascal.py --cubin --preflight` for a read-only
check. It compares two IOKit snapshots of the Surface base bridge,
Microsoft subsystem and PCI link, checks the program, and inspects
x86-64 exports of an installed system CUDA library without loading it.
Exit 77 means unavailable. Exit zero on **preflight** is not a GPU result.
On Auto (2026-12-21), the endpoint and cubin matched but the trial owner
was present and no system CUDA library was installed. A separate offline
symbol check found all 16 names in the archived library. It was neither
installed nor executed. Symbols do not supply a compatible kernel driver.

The actual test excludes a trial service or marker even if it is idle.
It binds cleanup functions before initialization, requires a matching
[reverse PCI lookup](https://docs.nvidia.com/cuda/archive/10.2/cuda-driver-api/group__CUDA__MEM.html),
checks the [current context device](https://docs.nvidia.com/cuda/archive/10.2/cuda-driver-api/group__CUDA__CTX.html)
and rechecks the base and GPU lifetimes around context creation, launch
and release. A replacement at the same address is not the same device.
After the last update it also reads back the unchanged target vector.

`python3 gpu/cuda_pascal.py --cubin` now uses the checked-in
[training cubin](../gpu/step.sm61.cubin) built from [our PTX](../gpu/step.ptx).
This **does not need a PTX JIT**, but still requires a CUDA driver capable
of loading the cubin, resolving this PCI endpoint, and executing it. There
is no automatic fallback. Without the flag the test still uses PTX. A
successful run must return all 24 gradient updates from device memory,
with each binary32 coefficient matching. Neither mode has executed on the GTX here.

NVIDIA ptxas 12.4.131 generated 192 bytes of Pascal instructions in a
2,120-byte CUDA ELF. NVIDIA nvdisasm 12.4.127 reports two global loads,
FADD, FFMA by 0.25, one global store, and EXIT. Seven registers, no spills.
Repeated compilations matched SHA-256
`74d28ea9eb0ed125f4d51ded2ada7b880df199a4394f72564a06dcb95494d2d5`.
The loader checks both the source and cubin fingerprints. This binary
contains our kernel, not a redistributed vendor compiler or driver.

The [image reader](../gpu/pascal_step_image.py) and the full
[nvdisasm](https://docs.nvidia.com/cuda/archive/12.4.1/cuda-binary-utilities/index.html)
listing are checked separately. For this specific module the API field is
124, the frame and both minimum-stack entries are zero, and the reported
exit byte offset (144) addresses the actual EXIT instruction. The compiler's
register limit of 255 is distinct from the seven registers used. Both
64-bit parameters, the two workaround attributes (SW2393858 and SW1850030)
and all 16 bytes of NVIDIA relocation information are pinned. There are
no standard ELF REL/RELA sections. This does **not** show that a loader may
ignore the vendor actions. The host launch fixture does not implement them;
the CUDA test passes the **entire** cubin to the driver. Changes to the
compiler, architecture or entry require a fresh review.

**Controlled compiler comparison (2026-12-17).** Add
`--compare-metadata` to either build command below. Only the pinned
training image is eligible for export. The script also builds eight
short-lived controls in a private temporary directory and compares
the instruction streams, declared block shapes, register and CB0
sizes, both flags and the relocation records. It does not load any
program on the GPU. See [ptxas options](https://docs.nvidia.com/cuda/archive/12.4.1/cuda-compiler-driver-nvcc/index.html#opt-level-n-o).

| Control relative to step | Code bytes | Registers | CB0 bytes | Same instructions |
| --- | ---: | ---: | ---: | --- |
| Optimization 0 | 448 | 9 | 336 | No |
| Optimization 1 or 2 (two builds) | 192 | 7 | 336 | Yes |
| Learning rate 0.5 | 192 | 7 | 336 | No |
| Required block 16 x 1 x 1 | 192 | 7 | 336 | Yes |
| Return only | 64 | 2 | 336 | No |
| Return only, no parameters | 64 | 2 | 320 | No |
| One global load | 128 | 6 | 336 | No |

All eight retained the same 16 action bytes and both workaround
flags. Even a parameterless return did so. This does **not**
establish what the actions do. In particular, byte-identical text
did not imply the same required block dimensions. The [regression
test](../tests/test_pascal_kernel.py) changes only REQNTID, confirms
the comparison sees the change and requires the real loader to refuse
that image. The reviewed training block is 32 x 1 x 1.

To reproduce on a host with both pinned tools in PATH:

```sh
python3 tools/build_pascal_kernel.py
```

On this Intel Mac, the assembler and disassembler were run using
[Blink](https://github.com/jart/blink/tree/f006a4fc6f9b8de9272504fdff0dbbe5ce5dc580).
Only the *compiler tools* were emulated. No Linux instance executed a GPU
workload. The local ignored build directory contains a minimal guest root
with `/ptxas`, `/nvdisasm`, the x86-64 GNU loader in `/lib64` and the
Ubuntu libc, libm and libpthread runtime libraries in `/lib/x86_64-linux-gnu`.
The compiler wheel [12.4.131](https://pypi.org/project/nvidia-cuda-nvcc-cu12/12.4.131/)
matched PyPI SHA-256 `e4c9a35435c3b0e36c6397c5696334c9ea6650e524736cbd1c5d345ea099bb04`;
the NVIDIA [12.4.1 component manifest](https://developer.download.nvidia.com/compute/cuda/redist/redistrib_12.4.1.json)
pins the disassembler archive to `44018a76ee5977b603b0a1f3176a8398eaa893008dadf23e82d01733c20b5542`.
To rebuild with these local tools:

```sh
python3 tools/build_pascal_kernel.py --blink build/pascal-tools/blink/o/blink/blink \
  --guest-root build/pascal-tools/root
```

#### Same launch from CUDA 10.2 and 12.4 (2026-12-18)

This Surface ran NVIDIA's 10.2.89 assembler and disassembler under
Blink in interpreter mode with memory checks (`-jm`). Only the compiler
tools ran. The [NVIDIA archive](https://developer.download.nvidia.com/compute/cuda/repos/ubuntu1804/x86_64/)
was verified against its signed package list using the
[repository key](https://developer.nvidia.com/blog/updating-the-cuda-linux-gpg-repository-key).
The two `10.2.89-1_amd64.deb` packages had these SHA-256 digests:

| Package | SHA-256 |
| --- | --- |
| cuda-nvcc-10-2 | `15889be8f16e85eb57133b901c56f55714ddb6124091b0636d866dea741104b7` |
| cuda-nvdisasm-10-2 | `d7bf9b5506ca030b71c6f1e612e4063609d0f8940aa43644d07942bebda647e9` |

To reproduce with those tools already available on the build host,
use an empty private build directory. Run from the project root:

```sh
out=$(mktemp -d build/compare.XXXXXXXX)
ptxas -arch=sm_61 -v -o "$out/step.cubin" gpu/step.ptx
nvdisasm -ndf "$out/step.cubin"
python3 tools/build_pascal_launch.py --archive "$out/step.cubin"
```

Both 10.2 builds produced the same 1,736 bytes. The 10.2 ELF version
field is 102, but this image has no CUDA API attribute. It has a
maximum-stack record and no relocation-action section. Both compilers
still report SW2393858 and SW1850030. This does **not** establish that
the newer relocation records can be ignored or that the workarounds
are applied. The [comparison](../gpu/pascal_step_image.py) requires
both exact inputs, including the unchanged 2,120-byte 12.4.131 file.
The default loader does not accept the older image.

All 192 instruction bytes, the 336-byte constant buffer, both parameter
offsets, register count, exit offset and thread dimensions agreed. The
[separate build](../tools/build_pascal_launch.py) places its files under
`build/pascal-launch-102`. Both 32 KiB fixtures (including all 24
descriptors) had SHA-256
`013f772e014df984ed1ba5635aabc4b46dc582470cbaa8a04891074d904d3b86`.
Flipping one bit at each of the 3,856 input byte positions in turn
rejected every comparison. This is a host result, not a GPU launch.

The [NVIDIA Mac network installer](https://developer.download.nvidia.com/compute/cuda/10.2/Prod/network_installers/cuda_10.2.89_mac_network.dmg)
was inspected read-only, not executed. Its signed application's component
manifest explicitly disables the CUDA driver above macOS 10.13. Its toolkit
is a separate 2.4 GB archive and was not installed. A compiled kernel does
not change this operating-system support boundary.

Read-only inspection of the vendor driver archive matched the checksum in
that signed manifest. The archive contains a separate CUDA kernel bundle
(`com.nvidia.CUDA` 1.1.0) with BSD and libkern KPI dependencies but no IOKit
matching personalities. The framework bundles multiple version-specific
`libcuda_*_mercury.dylib` libraries and a separate PTX JIT. The kext plist
alone does not match a Pascal PCI device. This does not establish which
graphics/user-space combination can run on Sequoia. None of those binaries
was run, installed, or added to Git. See also the [physical panel wake
incident](references/DISPLAY-WAKE.md) before considering another boot trial.

## Preparing the native Pascal training launch

`python3 tools/build_pascal_launch.py` constructs a host-only upload fixture
for the checked-in sm_61 cubin. The first run fetches one checksum-pinned
[NVIDIA Pascal Compute B definition](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/compute/clc1c0qmd.h);
later runs can use the cached header. The fixed-kernel extractor resolves
the ELF symbol and CUDA attributes, not the file offset of the first apparent
instruction. NVIDIA nvdisasm independently reported 192 bytes of code,
seven registers, a 32x1x1 block and a 336-byte CB0. Two 64-bit pointers are
passed at byte offsets 320 and 328. The cubin mode of the CUDA acceptance test
now takes its block geometry from those same attributes.

[StepLaunch.hpp](../gpu/gp106/StepLaunch.hpp) builds a version 2.1 queue
metadata descriptor using NVIDIA's field definitions. Compare the
[Mesa NAK encoder](https://android.googlesource.com/platform/external/mesa3d/+/224e91e39836d3ca31f80df2e0379e55c70574f8/src/nouveau/compiler/nak/qmd.rs).
The 32 KiB fixture, `build/pascal-launch/fenced-training-v2.bin`, uses
**synthetic GPU virtual addresses**; never submit that file to a device.
Pages 0 and 1 hold code and CB0, pages 2 and 3 hold 24 distinct QMDs,
pages 4 and 5 hold weights and labels, and pages 6 and 7 hold pushbuffers
and completion words. Each QMD releases a one-word payload, `runBase+i+1`,
to its own zero-initialized cache line. Invalid addresses, insufficient
capacity and wrapping payload ranges are rejected before writing.

Each nine-word pushbuffer sets the program region, invalidates the scheduler
cache, points PCAS at one aligned QMD, then signals invalidate and schedule.
The [NVIDIA compute methods](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/compute/clc1c0.h)
and [FIFO encoding](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/host/clc06f.h)
are the wire references. This assumes compute class C1C0 **already bound
to subchannel 1**. Tests compare every descriptor and command word and both
FIFO words for each step, including additional layouts at 4 GiB and 1 TiB
boundaries. The tests never ring a device doorbell.

A future hardware runner must allocate fresh context-owned GPU memory,
serialize using the actual mappings, upload once, and make it visible to the
device. Submit **one step at a time**. Wait with a timeout for its exact
payload using the mapping's device-to-CPU synchronization; check channel
faults and stop on timeout or mismatch. Before advancing past each step,
verify all 32 returned weights as in `gpu/cuda_pascal.py`. Do not reupload
weights, mark a completion from the CPU, or reuse backing until the channel
has quiesced. A host fixture or completion word alone is not GPU training.

The installed Ubuntu volume contains all twelve GP106 GR firmware filenames
listed by [Nouveau's Pascal GR implementation](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gp104.c).
File presence is not firmware authentication or a running context. None was
copied or sent to the card. Before hardware submission, confirm physical
register access; bring up authenticated graphics firmware, GPU VM and a
compute channel; check cubin driver metadata/workarounds (including
`.nv.rel.action`), program-region setup, visibility and completion. Do not
load an unvalidated descriptor into the Intel display or normal boot path.

### Training memory on macOS

`bash scripts/build_gp106.sh memory` compiles [TrainingMemory.cpp](../gpu/gp106/TrainingMemory.cpp)
for the x86_64 macOS 15.2 kernel SDK and runs the host page-table checks.
It does not build a loadable personality. The kernel component prepares one
52 KiB IOKit buffer through a caller-supplied device mapper, taking each bus
address from a prepared 47-bit IODMACommand. It never translates a CPU pointer
into a bus address. [Apple's DMA implementation](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IODMACommand.cpp)
is the reference for buffer preparation, synchronization and teardown.

[TrainingVM.hpp](../gpu/gp106/TrainingVM.hpp) builds the five-level Pascal v2
tree for a fixed VA in a **new** private address space. GP106 selects the
[GP100 MMU](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/gp100.c);
the [page-walk format](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c)
distinguishes GPU VAs from the DMA addresses stored in directory and leaf
entries. Only eight payload pages are GPU-mapped. Code, CB0, labels and
pushbuffers are read-only; the descriptors, weights and completion page are
writable. The five translation pages are not themselves mapped as payload.
The host test checks every directory/leaf slot with discontinuous high DMA
addresses and rejects aliasing, misalignment and overflow before writing.

The one-time outbound sync happens after the real IOVAs are encoded. Readback
syncs inbound, checks the exact per-step release, then syncs again before
reading weights in case a bounce-buffer copy passed the weights before the
release arrived. A future channel owner must submit one step at a time, check
faults and numerical results, and stop/unbind the channel and invalidate its
translations before destroying this allocation. Nothing installs this tree,
enables PCI bus mastering or exposes a physical address to user space.

### Training readback checks (2026-12-12)

The [kernel reader](../gpu/gp106/TrainingMemory.cpp) rejects skipped and repeated
steps. It checks for a release in a future slot, resynchronizes after the
current release, then verifies the 32 weights and all 24 completion slots
before returning any new data. A missing release is retryable under the
caller's timeout; corruption or a synchronization error invalidates the run.
A preparation failure also reports a separate teardown result, so a failed
unmap is not hidden behind the original error.

The host generates the reference bits for the fixed, hash-checked
[PTX](../gpu/step.ptx) using its separate rounded subtraction and
[fused multiply-add](https://docs.nvidia.com/cuda/archive/10.2/parallel-thread-execution/index.html#floating-point-instructions-fma).
The kernel uses integer comparisons only. These values are not part of the
mapped GPU image. The CUDA API test copies device weights back after each
launch and uses the same reference. There is no CPU training fallback.

`bash scripts/build_gp106.sh mapper` also builds the production memory
source against [simulated IOKit calls](../tests/gp106_dma_fixture.hpp) for a
[host-only test](../tests/gp106_training_memory.cpp). The independent C++
float/FMA sequence matched all 768 values. Single-bit corruptions in each
result, altered completion slots, failed synchronization, and map failures
at each of 13 pages with simultaneous teardown errors were rejected. The
fixture passed AddressSanitizer and UndefinedBehaviorSanitizer. The x86_64
kernel build uses the real headers, not the fixture. On 24G720 all 313 imports
of the rebuilt trial resolved to its declared libraries. It was not installed
or loaded. The actual cubin acceptance test stopped at exit 77: no enumerated
GTX. There is still no running GPU context or compute submission here.

On normal macOS the running boot arguments included `dart=0`, and IORegistry
returned **zero registered IOMapper services**. A direct read of AppleACPIPlatformExpert's
`ACPI Tables` property returned a length- and checksum-valid DMAR with two
remapping units on PCI segment zero, one marked include-all. Firmware describing
a remapper is **not** proof that macOS enabled it or isolated the GTX. The
private aperture profile also has `dart=0` and `DisableIoMapper=true`; leave
that register-only test alone. For a later DMA trial, qualify the endpoint's
mapper and Intel-panel recovery in a separate profile before attempting any
GPU memory traffic. Do not change these settings on normal boot.

### Serialized training controller (host tested only)

[TrainingRun](../gpu/gp106/TrainingRun.cpp) advances one event at a time on
a single sleepable worker. A [channel owner](../gpu/gp106/TrainingRun.hpp)
must outlive the run and reserve fresh, unpublished backing exclusively.
The controller checks the image before binding, rejects early completions,
submits at most one FIFO entry, and cannot advance until the reader verifies
the exact token and all 32 weight bits. A step expires at 150 ms or 2,048
pending polls; the overall deadline is five seconds. These are software
limits evaluated on calls, not a hardware watchdog. A real channel still
needs bounded methods, fault reporting and independently scheduled timeouts.

Even a failed bind or submission requires a confirmed stop, unbind and
translation invalidation before releasing memory. Failure to prove this, or
abandoning the owner mid-run, requires the channel to retain itself and its
backing for separate recovery. The result and cleanup status are independent;
verified weights with a failed cleanup do not count as a pass.

`bash scripts/build_gp106.sh memory` compiles the real x86_64 kernel objects
and runs a **simulated** channel. The host test passed under ASan and UBSan,
including second-owner rejection, stale and late results, timer wrap, frozen
clock, cancellation, channel faults, failed stops and lost ownership. Only
the test fixture writes completion tokens from the CPU. No hardware channel
implements this interface yet. The runner is not linked into the mapper
trial; its rebuilt kext compared byte-for-byte equal to the reviewed bundle.
No firmware, context or training workload was submitted to the GPU.

### GP106 command channel layout

The offline [channel builder](../gpu/gp106/ChannelImage.cpp) adds a
separate 14th, read-only host page for a 256-entry GPFIFO and an initial
`SET_OBJECT` for C1C0. It references all 24 existing nine-word step
pushbuffers but leaves USERD GET and PUT zero. No entry is submitted.
The original 13-page mapper test has not been changed or given queue access.
The new objects are not linked to any loadable personality.

GP106 selects the [GP100 FIFO](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gp100.c#L110-L132).
The [instance](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L82-L119)
and USERD pool are modeled with distinct, bounded synthetic VRAM offsets.
The queue has a GPU virtual address; the [v2 page directory](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c#L568-L577)
and leaves use explicitly owned, coherent host IOVAs. The group and channel
are two distinct runlist entries. The simulation assumes a single device,
no fault replay and an unprivileged channel; it does not discover real
channel IDs, engines or allocation availability.

```sh
bash scripts/build_gp106.sh memory
python3 tools/check_gp106_channel.py "$LINUX_6_12/drivers/gpu/drm/nouveau" "$NVIDIA_OPEN_GPU_DOC"
```

The second command needs [open-gpu-doc at 9fdf5c4](https://github.com/NVIDIA/open-gpu-doc/tree/9fdf5c4062007929d9f4e6cbad9c9771fe61b880)
and Linux v6.12 locally. It verifies five source and three header hashes
before compiling the original memory writers against in-process arrays.
The [reference fixture](../tests/gp106_channel_reference.c) compares all
bytes of the instance, USERD, group, channel and queue with the independent
implementation. ASan and UBSan passed 16 placements, 38 invalid inputs and
144 targeted reference mismatches on 24G720.

The [address walker](../gpu/gp106/ChannelTrace.cpp) checks the starting
state and each chain from the channel to the FIFO, pushbuffer, QMD, code,
CB0, weights, labels and release word. It follows only owned pages, checks
write permissions, and rejected 3,968 injected faults and all 16 input swaps.
This is not a complete content verifier or instruction emulator. It does not
simulate successful GPU arithmetic.

The [GR context pointer](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L134-L174)
is deliberately zero. The static image is **not runnable**: verified
device isolation, real allocation, GR initialization and context generation,
binding, synchronization, scheduling, completion and recovery still require
a qualified backend. On the current camera boot `./orchard gpu` found no
GP106 PCI endpoint or IOMapper, with `dart=0` still active.

### GR context patch list

The [context serializer](../gpu/gp106/GrContext.cpp) is built as a separate
macOS kernel object, not linked into a driver. GP106 selects
[GP104 GR](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gp104.c),
whose [context descriptor](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgp104.c)
uses the GP100 page pool, GM107 bundle and GP102 attribute layout. Do not
use GP100's attribute size formula or infer topology from the PCI ID.
The local counts and masks must agree and no TPC can belong to two PPCs.
Attribute capacity reserves all partition slots at the peak width while
offsets advance only for populated slots. The output is a **memory image**,
not a list of operations to issue directly to a device.

The external-firmware [binding routine](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L317-L353)
needs a device-generated context template, the FECS-discovered size and a
separate patch page. The serializer rejects missing, short, uniformly erased
or overlapping input and changes only nine words of its private copy. It
does not establish firmware provenance or generate the golden context.
It rejects VA overlap with the training leaf, misalignment and addresses
outside the chosen 40-bit VA range. Actual engine measurements, VRAM and
privileged GPU page mappings are not supplied by this routine.

```sh
bash scripts/build_gp106.sh memory
python3 tools/check_gp106_context.py "$LINUX_6_12/drivers/gpu/drm/nouveau"
```

The [reference checker](../tools/check_gp106_context.py) hashes nine GR and
device sources, four FIFO/MMU sources, the NVIDIA QMD header and the
pinned training image before comparing
the original functions in a memory-only [C fixture](../tests/gp106_gr_reference.c).
See [attribution](../gpu/gp106/NOTICE). On 24G720 all 6,138 **synthetic**
layouts matched the reference capacity, complete patch page and every
context byte. ASan and UBSan checks also rejected 4,154 malformed inputs
including a bit flip in each of the 4,096 patch bytes. The kernel object
imported stack protection only. The loadable memory-test bundle compared
identically with the previous build. No BAR access, GPU execution or CUDA
training is implied by any of these results.

### Privileged GR workspace

The [workspace serializer](../gpu/gp106/GrWorkspace.cpp) now prepares two
**alternative** channel pages and a separate CPU mirror of a hypothetical
contiguous framebuffer reservation. The baseline training image, its coherent
host mappings and the empty submission counters remain unchanged. The new
instance uses the [GR channel pointer format](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L134-L186).
The alternative PD0 uses only low-numbered, previously empty entries of
the same address space. [Pascal VRAM mappings](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c)
use the small-page half and privileged linear leaves. No leaf points to
its own table. The context, pool, bundle, attribute buffer and patch page
are distinct. The reservation cannot overlap the modeled USERD pool or
the channel instance. The [two-phase allocator](#framebuffer-placement)
subdivides a grant; it cannot establish ownership of physical VRAM.

The same commands above build [workspace tests](../tests/gp106_workspace.cpp)
and compare the alternative instance, directory and leaf bytes with the
pinned Linux routines. Five synthetic placements included the 4 GiB physical
boundary and a four-byte increase that needed a second page table. ASan and
UBSan passed with 2,726 rejected cases across layouts using one, two and
fourteen tables. The checker validates a frozen image, not a live DMA
mapping or all instruction semantics. The test does not generate an
authenticated context on the GTX, upload data, schedule the FIFO or
measure computation. The memory-only driver remained byte-identical.

### Framebuffer placement

[FrameArena](../gpu/gp106/FrameArena.cpp) accepts two independent,
ordered BOOT0 and size-word samples from the same powered generation.
This is an offline input contract; **the current driver reads neither
the size word nor any framebuffer data**. The decoder follows the
[GP106 selection](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2098-L2107)
and [GP102 size calculation](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/fb/gp102.c#L41-L52),
including the optional 15/16 addressable limit. It accepts only the
nominal 6 GiB profile corresponding to the [15-inch GTX 1060 model](https://support.microsoft.com/en-us/surface/models/surface-book-2-specs-and-features)
and rejects unreviewed bits. This is not a measurement of this card.

The first 256 KiB and last 1 MiB are [excluded](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/fb/ramgp102.c#L10-L26).
These exclusions are not a free list. A device owner must still supply
an exclusive, pinned grant excluding other reservations and protected
memory. The first allocation aligns the two firmware banks. Only after
getting the FECS sizes and verifying the routing samples does the allocator
place a channel instance, USERD pool, runlist page, generation scratch
space, graphics workspace and private first-context tables.
A changed grant, invalid transition or short
range closes the allocator. No mapping or hardware access is performed.

The [frame test](../tests/gp106_frame.inc) checks all 2,048 combinations
of magnitude, scale and reduction, an exact fit and one page short. Eight
simulated FECS runs include a placement spanning 4 GiB. The simulated
protected-region readback must match the calculated banks. The resulting
workspace and USERD locations feed the queue tests. Run the `memory`
build and the Nouveau context comparison above. That comparison checks
the pinned context and FECS behavior, not a physical memory reservation.

### First context address space

The [initial mapping](../gpu/gp106/FirstSpace.cpp) models the interval
between getting the FECS sizes and saving the first graphics context.
At this point the final channel cannot exist: it needs the saved image.
An independent VRAM root has two branches. One covers scratch, including
the reserved 512 KiB prefix. The other covers only the pool, bundle and
attribute buffers used by the bound program. There is no patch page,
final context, host mapping, RAMFC, queue or self-mapping in this image.
The backing mirror stays on the host, outside the kernel stack.

The [reference fixture](../tests/gp106_gr_reference.c) runs the pinned
[instance setup](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgf100.c#L342-L362),
[Pascal flags](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c#L569-L577)
and [descriptor encoders](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c#L219-L247)
on synthetic inputs. All instance and table bytes matched in the eight
FECS cases, including the maximum context and a partial page. The walker
checks each target and rejects extra entries, altered permissions, stale
grants, changed bindings and a channel already carrying a saved image.
This validates a proposed layout, not the lifetime of a live binding.
Allocation, zeroing on device, cache invalidation, a completed save and
retirement before switching roots still require a hardware owner. No
driver is installed and no GPU command is issued by these tests.

### Read-only capacity experiment

The [probe](../gpu/gp106/FrameProbe.hpp) and [IOKit adapter](../gpu/gp106/FrameProbe.cpp)
are not linked into the two-step qualification driver. Only the
[separate candidate](#three-stage-capacity-experiment) links the size
reader. No boot action calls it. A caller must have independently qualified
the GPU and device mapper, retained the provider chain and serialized
the power generation, BAR and exclusive ownership. The adapter cannot
open the device, enable decode, power it up or start DMA. It requires the
device already in D0, memory decode on and every other command bit off
except optional INTx disable. The existing qualification driver **restores**
decode, so completing that trial does not give this adapter a usable lease.

The only mappings requested are two distinct 4 KiB, uncached, read-only
pages of the recorded 16 MiB BAR0. Check the map options and [physical
addresses](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOMemoryDescriptor.cpp#L4760-L4764),
the provider, mapper, PCI command and epoch. BOOT0 must match 0x136000a1
before requesting the second page, between the two PFB reads at 0x100ce0
and again afterward. Both mappings must be released, the samples must
agree and a final state check must pass. A failure consumes the probe.
These observations cannot replace an owner lock or make a PCI hot removal
safe during a load. No framebuffer bytes are mapped.

The `memory` build uses [simulated pages](../tests/gp106_probe.inc) for
the FECS and queue tests. ASan and UBSan passed 65,536 PCI commands,
162 mid-read state changes and 192 register changes. A [second test](../tests/gp106_probe.cpp)
compiled the adapter against a substitute PCI provider with no write
interface and rejected 42 cases, including failure of either unmap and
loss of the mapper at each checkpoint.

On 2026-12-15 the adapter was updated to use the same physical address
space as [the revised BAR0 test](#first-compute-boot). Use
`getPhysicalSegment` with `kIOMemoryMapperNone` only for the CPU view
of the descriptor and the individual register pages. Compare the entire
64-bit address and require the segment to cover exactly the descriptor
or page. Do not use this flag for DMA. The kernel object dropped both
`getPhysicalAddress` imports without adding any imports. The simulated
owner rejected short and long segments, high address bits and disagreement
between a page and its reported length. No qualification binary was
replaced. Neither a hardware size read nor GPU execution has occurred.

### Read-only processing cluster experiment

**Host tests and an unlinked object only.** The same [adapter](../gpu/gp106/FrameProbe.cpp)
now supports a separate one-shot topology reader. PCI D0 and accessible
BARs are not enough. [Nouveau's initialization](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L1860-L1898)
uses power-management coordination before these reads. A future owner
must independently establish that GR is powered, out of reset and
quiesced, retain that state across both samples and retire its generation
before a transition. The current macOS driver does not do this. Neither
an integer generation nor a successful PCI probe can establish it.

This experiment intentionally accepts only a [two-cluster GP106 layout](https://www.tomshardware.com/reviews/nvidia-geforce-gtx-1060-pascal%2C4679.html)
with five TPCs per cluster. This is a test constraint, **not** a
measurement of the Surface GPU. Two identical reads must agree on
the cluster word, each TPC count and all three PPC masks per cluster.
The cluster count is checked before mapping any cluster page. The
six distinct read-only 4 KiB pages contain BOOT0, the global count and
two pages for each cluster. No offsets are supplied by an application.
The adapter checks BOOT0 before, between and after the samples and
releases all mappings before committing a validated distribution.

The capacity and topology pairs share a generation and each pair has
consecutive nonzero serial numbers. The [arena](../gpu/gp106/FrameArena.cpp)
rejects reordered, overlapping and exhausted serials even for an otherwise
valid topology. This does not authorize framebuffer allocations.

The [simulated owner](../tests/gp106_engine_fixture.hpp) exercises the
same measurement code as the unlinked x86-64 object. The memory test
rejected 108 changes of mapper or owner generation and 66 mapping or
cleanup faults, tested all 32 cluster counts, changed each of ten
registers between observations and rejected overlapping masks. The
output then fed the FECS, workspace, queue and USERD fixtures. The
clean memory build and pinned context comparison passed with eight
context cases, 32 x 24 steps per queue path and 139 + 36 rejected faults.
The separate distribution comparison also passed. The two local
references resolved in the other objects and all 16 external OS symbols
of the earlier adapter had definitions in the recorded 24G720 collection.
The revised adapter uses 14 of those symbols. No probe was loaded.
The subsequent live read-only PCI audit still found the GTX at 8 GT/s
x4 with a dart override, zero mapper services and no training mapping.
No GR registers were read on the Surface and CUDA remains unverified.

### GP106 work distribution

The [routing serializer](../gpu/gp106/GrDistribution.cpp) now gates both
composition and readback of the training workspace. The hardware owner
must provide consecutive, identical, complete topology records from the
expected device generation and the recorded GP106 revision. There is no
register reader or writer in this module. Two identical arrays do **not**
authenticate their source, or prove the engine is quiescent.

The [GP104-family selector](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gp104.c#L28-L55)
uses [cluster and partition counts](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L2008-L2032).
Keep the physical partition masks for the distribution skip table, even
when logical processing-unit IDs are contiguous. The [inverse table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgp100.c#L106-L124)
has a six-cluster stride for local ID four, not a stride based on the
number of clusters seen. The [tile selector](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gm200.c#L137-L181)
also has three special cases. Reject layouts with a negative running
accumulator or a rotation that cannot assign exactly the observed count
to each cluster. No silent redistribution. This is deliberately a subset
of synthetic GP104-family inputs, not a claim about physical GP106 fuses.

```sh
bash scripts/build_gp106.sh memory
python3 tools/check_gp106_distribution.py "$LINUX_6_12/drivers/gpu/drm/nouveau"
python3 tools/check_gp106_context.py "$LINUX_6_12/drivers/gpu/drm/nouveau"
```

The [comparison fixture](../tests/gp106_distribution_reference.c) runs
the pinned Linux v6.12 functions with in-memory inputs and outputs only.
All 19,530 count combinations were checked. The 2,302 accepted layouts
matched every output field. For 17,228 others the reference tile histogram
or length did not agree with the input counts. All 1,023 nonempty
single-cluster physical mask assignments matched. Another 10,994 damaged
or stale records failed. The workspace fixture now rejects 2,741 fault
cases. The new x86_64 object compiled under a 2 KiB frame warning limit
and is not linked into the mapper trial. Neither a physical topology nor
an authenticated context has been obtained. No change to the display,
firmware, PCI configuration, EFI or CUDA runtime.

### GP106 graphics initialization tables

The native [GR table decoder](../gpu/gp106/GrTable.hpp) reads the four
software initialization tables without MMIO. It keeps context registers,
non-context registers, bundle tokens and class methods distinct. Context
records retain their middle index word; method records yield a class and a
byte offset within that class, not a PCI address. See Nouveau's
[GP106 engine selection](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2207),
[GR firmware selection](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gp104.c#L78-L95)
and [table conversion](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gk20a.c#L27-L145).

From macOS, with the installed Ubuntu filesystem mounted:

```sh
python3 tools/check_gp106_tables.py /Volumes/Ubuntu/lib/firmware/nvidia/gp106/gr
```

The four GP106 paths resolve to packaged GP102 files. On this installation
all four matched the package's recorded MD5; the checker independently pins
the exact observed SHA-256 bytes. No firmware is included in the repo.
All 312 non-context, 518 context, 960 bundle, and 1,536 method records matched
an independent little-endian decode. Of the method records, eight belong to
compute class `0xc1c0`. The checks also cover truncated input, unaligned buffers,
out-of-bounds indexing and invalid class encoding.

The decoder has no hardware writer. These checks do not establish register
access, vendor firmware authentication, a configured compute channel, or CUDA
execution. They are not a reason to enable the driver on normal boot.

#### From tables to ordered operations

[GrProgram](../gpu/gp106/GrProgram.cpp) encodes the four reviewed files
as a caller-owned, off-stack transcript. It never maps a BAR, polls
hardware or accepts a register command from a client. Table sizes and
structure are not signatures: use immutable, independently pinned files.
The [checker](../tools/check_gp106_tables.py) verifies all four complete
hashes before it invokes the optional comparison. Supply the path to the
already mounted installation. The repository contains no NVIDIA tables.

```sh
bash scripts/build_gp106.sh firmware
python3 tools/check_gp106_tables.py "$FIRMWARE/nvidia/gp106/gr" --nouveau "$LINUX_6_12/drivers/gpu/drm/nouveau"
```

The [comparison](../tests/gp106_program_reference.c) compiles the Linux
v6.12 [pack converters](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gk20a.c#L30-L153)
and [three GR loops](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L1077-L1157)
with local C callbacks. It records each status read as a wait for the
busy bit to clear, with a simulated immediate success. The GP104-family
[context path](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgf100.c#L1342-L1431)
includes one empty VEID pass. The method data latch spans three class
groups. Retain the original ordering, including all eight compute methods.

On the installed firmware files all 4,740 positions agreed: 3,776 stores,
960 waits and four additional idle checks. [Host tests](../tests/gp106_program.cpp)
rejected 29 input faults and 18,960 single-field mutations under ASan and
UBSan. The macOS kernel object had no unresolved symbols. **Not a startup
script.** Engine setup, context binding, dynamic routing, restoration of
saved state and synchronization must intervene between phases. Neither a
working engine nor an NVIDIA training launch follows from this comparison.

#### First context operation order

[GrBound](../gpu/gp106/GrBound.cpp) consumes the validated transcript,
two matching routing samples and the exact patch page computed for
the workspace. It only accepts the two-GPC, five-TPC-per-GPC profile.
The [first context](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L440-L479)
is built before the per-channel patch allocation. Thus while bound the
same address-value pairs are operations in the context sequence, not
entries already applied by the firmware. Keep masked operations distinct
from full-word stores, sample the timeout after the context table and
restore it before the method loop. An all-ones timeout is rejected.

The same `--nouveau` comparison also executes the
[original main routine](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgf100.c#L1342-L1431)
in a [separate C test environment](../tests/gp106_bound_reference.inc),
using its direct-write workspace callbacks and the independent topology
test for the routing phase. Across 243 synthetic layouts the ordered
1,114,755 operations matched; 1,701 changed inputs stopped the iterator.
The macOS object has only five local references. Advancing an iterator
does not mean the chip accepted a store, an idle condition completed, a
timeout was restored or a context was saved. The MC gate is a symbolic
owner operation, not a register. No live transport is linked.

#### Executing the bound sequence on mapped windows

The [bound worker](../gpu/gp106/BoundWindow.hpp) now runs the iterator
between the FECS bind and save methods in the unlinked object. It needs
22 distinct pages: two read-only status views, ten GR pages and five
per GPC. No offsets are accepted from a caller. Before the first store,
check the original TOP identity and channel capacity, MC enable mask,
scratch header, table plan and two-GPC placement. The owner must pin
the inputs, authenticate the complete files and retain exclusive GR
ownership throughout. Allocate the worker off-stack: it owns a 75,840-byte
snapshot of the program. Validate the snapshot against the tables, execute
only from that copy and require an unchanged source before FECS save.
Revalidating only after the last store was too late: a host test changed
the 65th store after the first batch began and reproduced a changed
write before the old check rejected the context. This is not an
interface for supplying tables.

The [GP106 chipset](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2207)
selects [gp100_mc](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/gp100.c#L85-L101).
It leaves [unk260](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/base.c#L28-L33)
unset. Keep both ordering points, but do not write MC 0x260.
Each [idle check](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L1049-L1075)
reads GR status, MC, the selected FIFO engine and GR busy in order.
Loss of power or a FIFO fault aborts. A pending wait yields without
replaying a store. At most 32 operations run per turn, with a total
4,096 delayed-poll limit and the original two-second FECS deadline.

The reviewed context table writes `0x1800` to `0x404154`. Sample
the actual timeout after the table and first idle; confirm the clear and
restore the observed value before method initialization. If a command
or readback fails, isolate the controller. Do not assume a failed
transaction left a usable board or attempt further unowned writes.

```sh
bash scripts/build_gp106.sh bound-window
python3 -B tools/gp106_imports.py bound-window "$BOUND_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" \
  --bound "$NVGPU/include/nvgpu/hw/gp106"
```

Use the printed path to `BoundWindowTrace.o`. In addition to the graphics
comparison inputs, provide v6.12 `nvkm/engine/device/base.c`,
`nvkm/subdev/mc/{base,gp100}.c` and all four reviewed software tables
in the installed firmware's `gr` directory. The [host fixture](../tests/gp106_bound_window.inc)
observed 3,624 stores in 4,625 register operations, including the eight
compute method records. It exercised 221 interruptions, 26 other failures,
delayed replies and a changed timeout. It passed the resulting saved image
and the pinned mappings to the training-channel builder, walked the
completed image and rejected a changed mapping, an alias, a moved
reservation and damage to the instance, first page table or context.
These are not compute launches. No live mappings or board owner are
supplied by this target.

### Offline GP106 firmware layout (2026-12-12)

```sh
python3 tools/surface_orchard.py --check-gpu-firmware /Volumes/Ubuntu/lib/firmware/nvidia/gp106
```

This optional step reads an already mounted installation, never a GPU.
The [host checker](../tools/check_gp106_firmware.py) pins 15 complete SHA-256
hashes and passes the same bounded buffers to a [native metadata decoder](../gpu/gp106/Firmware.hpp).
On this machine all 15 files also matched Ubuntu's local package checksums.
Both GR bootloaders resolve through GP102 to GM200, but the data and
signatures are GP106-specific. Do not substitute a whole GP102 directory.
Nothing is copied into the repository or a boot profile.

The GP106 uses [GP102 ACR and SEC2](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2207).
[SEC2 revision 1 takes priority](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L283-L310);
the checker rejects revision 0 and mixed sets. Do not size the payload from
the descriptor's 25,344-byte field: the 402-byte loader rounds to 512 and
the application occupies 109,056 bytes. See the
[descriptor conversion](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/lsfw.c#L120-L138)
and [separate GR sections](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/lsfw.c#L270-L313).
Only the loader code from the GR wrapper is counted; the separate instruction
and data files are rounded independently.

For the fixed order below, the two decoders agreed on these relative byte
offsets following the [GP102 layout rules](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gp102.c#L119-L159):

| Component | Header | Image | Loader data |
| --- | ---: | ---: | ---: |
| SEC2 | 768 | 4096 | 113664 |
| FECS | 113920 | 114688 | 138240 |
| GPCCS | 138496 | 139264 | 154880 |

155,136 bytes used; 262,144 bytes per bank, 524,288 with the shadow.
The checker also rejects truncated inputs, swapped components and overflows.
These are planning offsets, **not** VRAM addresses or a complete WPR.
Matching package bytes is not GPU signature authentication. No GPU allocation,
power, PCI command, firmware execution, DMA, NVIDIA driver or CUDA is involved.

### GP106 relative firmware bank

`bash scripts/build_gp106.sh firmware` builds a separate x86_64 kernel
object and runs host layout tests. No kext is installed or loaded. The
[builder](../gpu/gp106/FirmwareBank.cpp) takes already checked components
and a disjoint caller-owned buffer. It prepares one zero-padded 256 KiB bank
in ordinary host memory. The ACR load and unload files are checked separately,
not concatenated into the bank. No flash, physical addresses, device memory
or GPU operation. The result is **not** a bootable or authenticated image.

The [GP102 builder](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gp102.c#L58-L108)
uses the original 192-byte signatures with
[version-one header fields](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/include/nvfw/acr.h#L18-L34).
SEC2 is the bootstrap owner. Its [revision 1 loader record](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L241-L277)
uses the application base, entry point 1,280 and resident lengths
8,624 and 21,620. For the two graphics controllers, [GP104 selects the GM200 loaders](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gp104.c#L85-L88).
The [two packed layouts](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/include/nvfw/flcn.h)
are not interchangeable. The C++ builder avoids unaligned pointer casts.
It does not authenticate signatures, alter them, or set validation-success status.

The firmware check above compared the C++ bank with a separate Python
encoder, including all headers, payloads, padding and relative loader fields.
All 262,144 bytes matched on the pinned set (SHA-256
`bb45e931d276221267d0c1cd9c6654e573bb8763cc0108be4497e896f662b815`).
Only offsets and counts are printed. The sanitizer run rejected truncation,
overlap, swapped inputs and changed comparison bytes. Offline tests use
synthetic data. A real driver still needs owned, isolated GPU memory,
validated hardware addresses, the card's authentication and startup protocol, a
working graphics context and verified computation. Do not submit this bank.

### Revision correction and placement

**Retire the earlier layout** whose digest begins `78d09c28`. The two
original encoders matched each other but both used the revision 0
`loader_config_v1`. GP106's `sec2/*-1.bin` family selects
[`gp102_sec2_acr_1`](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L301-L307).
It requires the [84-byte packed v2 record](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/include/nvfw/flcn.h#L79-L93),
with non-secure code offset 1,280, not a third overlay address.

For an independent check, use an unmodified Linux v6.12 source tree and
the exact hash-matched GP106 firmware directory, both read-only:

```sh
python3 tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106"
python3 tools/check_gp106_firmware.py "$GP106"
bash scripts/build_gp106.sh firmware
```

The [reference tool](../tools/check_gp106_loaders.py) now pins twelve source
hashes before compiling only the descriptor and loader arithmetic with
an in-memory backend. The three relative and three relocated 256-byte
records matched, and flipping a byte in each made its comparison fail.
The new C++ placement path follows the [two-bank ordering](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gp102.c#L116-L131):
address the second bank, not the shadow. Check alignment, both extents
and the 32-bit end field in 256-byte units before touching output.
All four synthetic placements matched the entire reference bank;
seven invalid intervals left output untouched. ASan/UBSan also passed
on the verified 15-file set. No measured VRAM extent, device allocation,
firmware upload, authentication or CUDA work is implied.

### High-security image preparation

The same three commands above cover the two ACR programs separately from
the low-security bank. [GP102's selection](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gp102.c#L190-L241)
uses SEC2 for load and PMU for unload. In the
[staging code](../gpu/gp106/FirmwareBank.cpp) the two page ranges are
independent GPU **virtual** addresses within a conservative 40-bit limit.
Only the load image carries the physical region description, including
the shadow start and the exclusive end. The
[packed loader records](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gm200.c#L225-L242)
are 76 bytes each. The 512-byte boot programs are not part of the WPR.

For the reviewed files the [Falcon parser](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/fw.c#L213-L298)
uses indirect signature offsets. Only the supplied production record is
copied into the previously empty slot of a temporary image. There is no
debug selection, signature generation, device access or firmware export.
As with the relative bank, use only the digest-checked file set; the
native layout checks alone do not identify or authenticate arbitrary input.

The [memory-only reference](../tools/gp106_hs_reference.c) runs the
original pinned routines for parsing, signature placement and both
descriptors, without hardware operations. Under ASan/UBSan the
[native test](../tests/gp106_firmware.cpp) matched all 25,760 bytes for
each of 16 combinations of virtual and physical placement, including
4 GiB crossings, padding and both start tags. Another 200 invalid inputs
were rejected with the output unchanged. No controller has run these
programs. GPU authentication, protected-region readback and the ability
to unload safely remain unverified.

### SEC2 graphics startup exchange

The [nonblocking exchange](../gpu/gp106/Sec2Exchange.cpp) decodes observations
from a prospective single-owner transport, never MMIO. The load mailbox has
to report the expected halt and result. The
[protected-region readback](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gm200.c#L53-L62)
has a different upper-bound representation from the prepared descriptor.
Both converted bounds must match the exact two-bank placement.

Two published decoders disagree on bits 4 through 7 of each word.
Nouveau ignores the low byte, while the pinned
[nvdriver readback](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/mmu/vram.rs#L739-L775)
retains those bits as part of the page number. With our 256 KiB aligned
banks, both must agree. A possible 4 to 60 KiB discrepancy on either
boundary stops startup before queue access. This does not decide which
interpretation the Surface hardware uses.

This first profile accepts only index zero on each queue, a supplied
bounded memory window, an initially empty pair and one producer. It
parses the [GP102 SEC2 initial message](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L123-L153)
and prepares a FECS request, then GPCCS. Command publication and reply
consumption each need separate confirmation. Missing acknowledgments,
stale generations, sequence or controller mismatches and timeouts fail
the exchange. The caller must provide monotonic time, fresh device
generations and a drained queue; four-bit sequence numbers alone cannot
rule out reuse. No polling loop is run in the driver.

```sh
bash scripts/build_gp106.sh firmware
python3 tools/check_gp106_sec2.py "$LINUX/drivers/gpu/drm/nouveau"
```

The [reference test](../tools/check_gp106_sec2.py) pins seven source
files and exercises the original queue arithmetic with synthetic counters.
It passed 87,517 aligned cursor pairs and 33,280 two-command exchanges
under ASan/UBSan. The [fixture](../tests/gp106_sec2.cpp) also rejects
96 altered replies and 16 inconsistent sequences. The firmware build
produces separate x86_64 objects, **not** a live transport. The physical
queue geometry, actual boot replies, authentication and GPU operation
remain unknown. These checks do not qualify an unattended boot.

For the second decoder, use Rust and a local checkout of nvdriver at
`e4159100d7148f62c53b6d48fc6e8174446b7f57`:

```sh
python3 -B tools/check_gp106_sec2.py "$LINUX/drivers/gpu/drm/nouveau" --transport --nvdriver "$NVDRIVER"
```

The checker verifies the source hash before compiling the upstream
probe with a [memory-only adapter](../tests/gp106_region.rs). Across
all 65,536 pairs of low bytes at three placements, 768 pairs produced
matching bounds and 195,840 ambiguous pairs were rejected. This is an
exhaustive input grid, not a measured hardware failure rate.

### SEC2 queue transport

The [transport](../gpu/gp106/Sec2Transport.cpp) connects the exchange to a
private, typed port after authenticated firmware startup. **Host tests and
an unlinked kernel object only.** Nothing here can obtain an authenticated
lease, load firmware, reset SEC2, change interrupt handling or start a
hardware test. No change to the installed driver or the Kingston menu.

The board owner must retain the exact firmware, region, port, interrupt
and power ownership through every operation. The two independently
approved queue ranges must match the init record before acknowledging
it. Port zero uses the [GP102 controller layout](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L197-L216).
Addresses in the [external window](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/base.c#L119-L139)
are relative to its base, while cursors remain absolute. Only commands
and the optional rewind marker can be written to the command queue.
Read back both before publishing. Read each message twice, check the
cursors, then acknowledge and confirm only the expected tail.

One worker step per event. Fast responses and an advance of either
controller-owned cursor first are allowed. A disappearing reply,
regressing cursor, lost lease, expired operation or uncertain write
isolates the exchange. No automatic retry, reset or release of a possibly
live reservation. There are at most 512 steps including idle polls.
Only a fresh [FECS session](../gpu/gp106/FecsExchange.hpp) with a
cleared mailbox can take the completed exchange, once, after two final
empty snapshots on the same generation.

```sh
bash scripts/build_gp106.sh firmware
python3 -B tools/check_gp106_sec2.py --transport "$LINUX/drivers/gpu/drm/nouveau"
# Also exercise the FECS handoff with the training headers:
bash scripts/build_gp106.sh memory
```

The [host controller model](../tests/gp106_transport.cpp) exercised 8,140
combinations of aligned offsets, sizes, memory windows and descriptor
order. The [reference fixture](../tests/gp106_transport_reference.c)
compares 119,240 data bursts from those runs to the pinned v6.12
[DMEM](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/gm200.c#L40-L95)
and [EMEM](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/gp102.c#L24-L64)
operations. It uses the seven exchange files plus three Falcon sources,
without copying upstream code into the repository. ASan and UBSan passed
4,292 injected failures before the handoff and 4,580 with the handoff
included. These are not measurements of device latency, memory placement
or hardware execution. No NVIDIA compute result.

#### Closing during a callback

The first [queue implementation](../gpu/gp106/Sec2Transport.cpp)
could return success from `begin` after a synchronous cancellation.
Cancelling in the next ownership callback led to **11 more callbacks**
in the host reproduction. With the serialized turn guard, the same two
tests returned failure and issued **zero** further callbacks. Reject a
second worker turn even if it arrives synchronously on the same thread.
A successful low-level return cannot restore a closed queue. This
guard does not replace the worker's cross-thread exclusion.

### Separate firmware address space

[AcrSpace](../gpu/gp106/AcrSpace.cpp) gives the two high-security
images their own address space. This follows the Linux v6.12
[instance and VMM split](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/base.c#L301-L330),
[Falcon mapping](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/fw.c#L122-L148) and
[host backing](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/core/firmware.c#L236-L255).
The graphics context must not reuse this root. Reserve six 4 KiB
pages at the top of an **already owned** VRAM grant for the instance
and five tables, before placing the two firmware banks, graphics
workspace or temporary mappings. The capacity sample alone cannot
grant ownership.

The 40-bit virtual window maps only five load pages at `0x5c60005000`
and one unload page at `0x5c60011000`. All six device addresses must
be distinct, aligned and below 47 bits. Privileged, read-only,
coherent host leaves (`0x6d`) use explicit
[GP100 permissions](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mmu/vmmgp100.c#L419-L482),
not the implicit Linux defaults (`0x0d`). The format matches the
reference with those permissions requested; whether the controller
accepts them here is untested. No writable fallback.

Require two full table observations in independent buffers, including
every unmapped slot, then a separately authenticated SEC2 lease for the
same generation, ticket and bank. The domain cookie belongs to the
owner, not an IORegistry ID. Address comparisons cannot prove the pages
remain pinned. Retain the mapping through confirmed unload or board
quiescence. After FECS sizing, reject FIFO or training addresses that
overlap either image or change under the same graphics placement.

```sh
nouveau="$LINUX/drivers/gpu/drm/nouveau"
python3 -B tools/check_gp106_context.py "$nouveau" --slow-host
python3 -B tools/check_gp106_loaders.py "$nouveau" "$GP106_FIRMWARE" --mapped
```

The [host fixture](../tests/gp106_acr.inc) checked 256 layouts, 3,072
individual descriptor mutations, 128 refusals and six FECS placements.
The [firmware comparison](../tests/gp106_mapped_firmware.inc) also
walked the instance and page tables from the reference boot descriptors
and compared all 24 translated pages at four placements, using the
pinned GP106 firmware supplied locally. No firmware in Git. No MMIO,
controller authentication, installed driver change or GPU execution.

### Preparing pinned firmware pages

**24G720, separate kernel object and host tests.** The
[IOKit preflight](../gpu/gp106/AcrMemory.cpp) uses one previously
qualified device, the exact private mapper and a fixed training tag.
It cannot open a provider, change the PCI command, map a register or
submit to SEC2. It does not run on `go.cfg` or the normal boot.

The [queue owner](../gpu/gp106/QueueBacking.cpp) can reserve its thirteen
training pages and FIFO *before* a saved graphics template exists.
It cannot provide a runnable channel at that point. Keep those commands
live alongside the six-page firmware command. The two virtual images
remain separated by unmapped pages. Require twenty different aligned
device pages and twenty different underlying pages. Compare both ends
of each [mapper translation](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IOMapper.h#L124)
with the original [physical segment](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IOMemoryDescriptor.h#L351-L384)
using `kIOMemoryMapperNone`. Do not admit temporary bounce buffers.

Check the generation, open PCI owner, BAR identity, command, D0 state
and retained mapper around each walk. Use only immutable, previously
hash-qualified input. Build the six pages from the checked image
descriptors. [Synchronize](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IODMACommand.h#L321-L336)
out and in, check every byte against the private reference, walk the
tables again and refuse a second attempt on a failed owner. Finish and
detach each prepared command; report a cleanup failure separately.
Release here is valid **only before publication**. No code in this
object publishes the root or starts a controller. A live owner would
also need to retain these pages across the whole exchange and verify
unload or board quiescence before releasing anything.

```sh
bash scripts/build_gp106.sh acr-memory
# Use the AcrPreflight.o path printed by this build:
python3 -B tools/gp106_imports.py acr-memory "$ACR_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" --dma
```

The [DMA fixture](../tests/gp106_acr_dma.inc) used the reviewed firmware
and actual C++ preflight with **simulated** PCI and IOKit objects.
311 preparations: 16 complete comparisons, 124 refused preparations,
162 lost reservations and nine cleanup faults. The 23 owner checks
were interrupted one at a time. The x86-64 object linked against 21
resolved boot-library imports, including three read-only PCI helpers.
These checks do not measure a Surface DMA translation, test the earlier
mapper failure or demonstrate a GPU-produced result.

### GP106 Falcon startup

**Unlinked controller, no hardware access.** The
[bootstrap worker](../gpu/gp106/FalconBoot.cpp) consumes a separate
confirmed firmware address space. A hardware owner must first verify
board readiness, pin all immutable production images and mappings,
own the protected banks and prove reset and interrupt ownership.
There is no board adapter for these actions in this build. Never
publish the disposable DMA preflight's root. The test uses no
unsigned substitute or change to firmware authentication.

- Bind the instance in VRAM. The [SEC2 table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/gp102.c#L197-L216)
  requires a bind interrupt. The [PMU table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/pmu/gp102.c#L26-L40)
  uses the same status register without that requirement and a
  [different binding routine](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/pmu/gm200.c#L32-L43).
  Check both context transitions independently.
- Compare controller size and production mode, load two top-aligned
  [instruction blocks](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/gm200.c#L97-L140)
  with virtual tags and the 76-byte DMEM descriptor. Verify the
  [mailbox sentinel](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/gm200.c#L218-L302)
  before launch. Bound each bind to 10 ms and halt to two seconds.
  Require the [unit-specific result](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gp102.c#L190-L243),
  stable halted state and confirmed interrupt clearance.
- Verify both protected-region bounds twice before permitting
  [SEC2 service](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/sec2/base.c#L74-L92).
  The [start alias](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/v1.c#L93-L101)
  depends on control bit six. Events must have a live owner before
  startup. Unknown queue bounds or loss of the original lease block
  the handoff. The PMU unload path needs a newer reset and independent
  quiescence. Never retry an uncertain operation or free on timeout.

```sh
bash scripts/build_gp106.sh falcon-boot
# Use the printed path to FalconBootTrace.o:
python3 -B tools/gp106_imports.py falcon-boot "$FALCON_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" --controller
python3 -B tools/check_gp106_sec2.py "$LINUX/drivers/gpu/drm/nouveau" --transport
```

The [host comparison](../tests/gp106_falcon_boot.inc) uses the
digest-checked GP106 files and separately generated reference images.
The [C oracle](../tools/gp106_boot_reference.c) calls pinned Linux
v6.12 routines against a register array, with the successful state
changes supplied by the test. It matched 23,580 ordered register/value
pairs. All five unresolved symbols in the x86-64 kernel object matched
the pinned memory and stack helpers in `com.apple.kpi.libkern`. The
worker also stopped at 5,232 interrupted access points,
including stale returns after cancellation and synchronous reentry.
These counts describe program behavior, not real interrupt delivery,
firmware acceptance or a running GPU. The earlier [physical memory
test](#physical-v2-on-the-surface) and [later failure on a different
boot](FUSION.md#all-devices) were separate from this comparison.

### GP106 controller windows

The [window adapter](../gpu/gp106/FalconWindow.hpp) connects the
startup worker and SEC2 queues to the same per-card owner. This is
an unlinked object. It has no PCI provider, user client, reset owner,
interrupt handler or right to a physical address. The owner must
independently authenticate the firmware, pin the mappings and confirm
quiescence before an unload. Memory fences alone cannot flush a PCI
write or establish ownership.

The [routing check](../gpu/gp106/FalconRoute.hpp) requires two matching
engine tables and a single SEC2 instance zero. Nouveau takes its address
from [TOP](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/gk104.c#L38-L96) through the
[Falcon constructor](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/base.c#L255-L277).
Require agreement with the GP106
[controller selection](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/flcn_gp106.c#L57-L72) and
[base addresses](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/falcon.h#L40-L41):
PSEC at `0x87000` and PPWR at `0x10a000`. Keep the reset, interrupt
and fault IDs separate and exclude other active users in each domain.
The [protected region selector](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/acr/gm200.c#L53-L62)
is in a different page. Under exclusive ownership, save just the original
index, select and verify the two limits, then restore and verify the index
before returning a result. Do not echo a register payload. Loss of the
mapping, a stale selector or a failed read stops the worker without a
blind cleanup write. The owner must retain the isolated mapping.
The PMU unload may not reuse either mapping.

```sh
bash scripts/build_gp106.sh falcon-window
python3 -B tools/gp106_imports.py falcon-window "$WINDOW_OBJECT"
python3 -B tools/check_gp106_route.py "$LINUX/drivers/gpu/drm/nouveau" \
  --gp106-headers "$NVGPU/include/nvgpu/hw/gp106" --falcon
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" --windows
```

Here `WINDOW_OBJECT` is the printed path to `FalconWindowTrace.o`, and
`NVGPU` is the pinned checkout's `drivers/gpu/nvgpu` directory.
The [route fixture](../tests/gp106_route.cpp) accepted 30,752 distinct
domain combinations, checked every possible page field and compared
[42 register addresses](../tests/gp106_falcon_registers.cpp) against
the GP106 headers. The [RAM fixture](../tests/gp106_falcon_window.inc)
exercised the volatile path through initial binding. The separate
register model covered all 16 initial selector values and injected
missing or stale responses. It counted 1,236 operations and 12,330 interruptions,
including both queue layouts, the FECS handoff and a subsequent
PMU unload. These are not counts of actual GPU transactions.

One regression let an unload older than the last SEC2 queue operation
reach the mapper. Authentication ended before the queue work, so the
bootstrap engine's last timestamp was insufficient. The window now
enforces the later timestamp before acquiring the next view. Neither
the RAM model nor the header comparison measures the Surface's live
engine table. No controller was started on the card.

### Graphics controller windows

The unlinked [controller](../gpu/gp106/GraphicsWindow.hpp) consumes the
two authenticated SEC2 receipts once and reuses the same owner, clock,
firmware and pinned backing. It requires disjoint, exact FECS and GPCCS
pages, an idle pair and an empty mailbox. The worker checks the hold
before and after each word and starts GPCCS first. No generic register
access, firmware or PCI provider is exported by this object.

The [reference fixture](../tools/gp106_graphics_reference.c) uses the
pinned Linux v6.12 [startup](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L1750-L1813),
[CPU selection](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/falcon/v1.c#L93-L101)
and [bind, save and detach](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgf100.c#L1486-L1554)
operations. It compares the GP106
[register definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_gr_gp106.h)
from the same NVGPU checkout. The GPCCS alias path comes from the v1
function, not an assumption that both headers name an alias.

```sh
bash scripts/build_gp106.sh graphics-window
python3 -B tools/gp106_imports.py graphics-window "$GRAPHICS_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" \
  --graphics "$NVGPU/include/nvgpu/hw/gp106"
```

Use the printed path to `GraphicsWindowTrace.o` for `GRAPHICS_OBJECT`.
The [RAM test](../tests/gp106_graphics_window.inc) compared 24 writes
on each of four start combinations, covering 232 reads and writes,
3,104 interrupted calls and 41 additional refusals. None went to PCI.
The channel is withheld during capture. Before binding, two independent
instance and page table copies must pass the first-space walker. The
current instance is checked before and after generation and before
invalidating it. The saved template still needs matching disjoint
copies and a cleared instance pointer. Any uncertain outcome isolates
the owner rather than retrying a launch or unloading under a live engine.
The board must still provide powered mappings, MC and interrupt control,
hardware context generation, cache visibility, real readbacks and a
quiescence guarantee. A successful host comparison is not a GPU launch.

### FECS context handoff

The [host exchange](../gpu/gp106/FecsExchange.cpp) connects the two SEC2
acknowledgments to the GR workspace. It consumes one completed boot
exchange, including the original firmware reservation, within one second
on the same generation. The owner would still have to perform and confirm
the [actual controller startup](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L1750-L1813).
The host tag is not a hardware sequence number. It cannot establish that
an untagged observation came from this GPU or this request.

The watchdog request does not expect a reply. Three size queries must
complete before binding. Only the main context is consumed; depth-culling
and performance-monitor sizes are recorded separately. This experiment
caps every reply at 16 MiB, requires word alignment, and refuses a main
image shorter than a page. The [bind and save replies](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/gf100.c#L814-L849)
use different bit pairs, with failure taking priority. Acknowledging
publication requires the preceding masked clear. Each phase has a two
second limit; repeated empty polls do not extend it.

The [temporary context pointer](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgf100.c#L1433-L1556)
skips 512 KiB of scratch space. The fixture keeps this in a different
virtual directory branch and checks the framebuffer ranges for both
firmware banks, instance, USERD, scratch and workspace. After save it
requires a cleared pointer and two disjoint, matching reads before
providing a borrowed template to the same channel. The owner must keep
those buffers immutable through inspection. Matching reads do not prove
that firmware generated a valid image.

```sh
bash scripts/build_gp106.sh firmware
bash scripts/build_gp106.sh memory
python3 tools/check_gp106_context.py "$LINUX_6_12/drivers/gpu/drm/nouveau"
```

The [reference test](../tests/gp106_fecs_reference.c) executes the pinned
v6.12 mailbox functions and the selected pointer and method sequences
on host arrays. All six requests and both halves of the pointer matched.
The [fixture](../tests/gp106_fecs.cpp) checked 512 status combinations,
rejected 5,344 faults and carried eight simulated captures through the
channel walker, including the 40-bit VA ceiling and a partial final page.
ASan and UBSan passed. The x86_64 kernel object imports four local
validation or handoff functions only; the mapper kext stayed byte-identical.
There is **no hardware transport** here. Reset, real allocation and mapping,
initial graphics state generation, synchronization, recovery and a real
GPU launch remain unverified. No command was issued to the Surface.

### Carrying the original mappings into the queue

The graphics context must describe the same pages the scheduler will
actually use. Allocating a second set after context save would invalidate
that guarantee. [QueueWindow](../gpu/gp106/QueueWindow.hpp) reserves the
thirteen training pages and FIFO before starting the firmware exchange.
It keeps the original six firmware pages. At each ownership change it
walks the DMA descriptors and checks the start and end of each translation
against the CPU physical segments. Distinct IOVAs alone are insufficient.
The system mapper, retained device mapper, generation and firmware mapping
must stay the same. The board provider must hold those resources, keep the
image immutable and serialize the callbacks. Allocate the owner off stack.

An early test reproduced a PMU unload between saving the FECS context
and retiring the compute queue. The graphics phase now passes its unload
veto to the training phase before the next callback. Only one consumer may
take the queue. A successful handoff does not permit unloading. The
consumer must first finish or safely unbind its channel and release both
buffers. The owner then rechecks the remaining six firmware pages before
allowing the separate unload request. A failed handoff or uncertain
quiescence requires isolation, not an automatic unload or another launch.

```sh
bash scripts/build_gp106.sh queue-window
python3 -B tools/gp106_imports.py queue-window "$QUEUE_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" \
  --queue "$NVGPU/include/nvgpu/hw/gp106"
```

Use the printed path to `QueueWindowTrace.o` for `QUEUE_OBJECT`.
On 24G720 the object matched 15 imports, none from IOPCIFamily.
The [host fixture](../tests/gp106_queue_window.inc) used the installed
GP106 firmware records and simulated hardware. It passed one complete
reservation through release and 61 negative cases, including a changed
system mapper, DMA aliases, a nested unload and failed detach. This does
not supply a live board provider, submit a queue or execute a CUDA kernel.

### Scheduling the saved queue

[TrainingWindow](../gpu/gp106/TrainingWindow.hpp) constructs the runlist,
USERD port, channel and training run in the same off-stack owner only
after a successful queue handoff. No code, work sizes or GPU addresses
are accepted from callers. The mapping owner and FIFO owner must remain
exclusive throughout, including during a fault. Drive one turn per
notification or timed poll. A successful turn is not a successful run.

The worker rechecks the original controller and translations around
each turn. Once the channel releases its pages it must never try to
translate those fourteen pages again. A healthy cancellation can
retire without passing. On uncertain ownership, isolate the channel
and retain both buffers. Only independently confirmed reset can free
them. A reset does not allow an unload on the old firmware generation.

```sh
bash scripts/build_gp106.sh training-window
python3 -B tools/gp106_imports.py training-window "$TRAINING_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" \
  --training "$NVGPU/include/nvgpu/hw/gp106"
```

Use the printed path to `TrainingWindowTrace.o` for `TRAINING_OBJECT`.
The object matched 15 kernel imports on 24G720. The [host test](../tests/gp106_training_window.inc)
uses the same register fixture as the separate scheduler tests. It
carried the original queue through seven FIFO writes and 24 simulated
training responses, testing both completion orders. Thirteen other runs
covered cancellation, delay, mappings, firmware, bad results, a changed
cursor and failed release. **The host calculated the test responses.**
The object does not start a device, install a kext or provide CUDA.

### Transferring the saved context

The isolated [upload build](../gpu/gp106/UploadWindow.inc) adds one
required step between `compose` and `TrainingWindow::begin`. Call
`upload` once per worker turn until it returns `ready`. A pending
transfer cannot deliver a queue. On refusal keep the whole owner
alive and isolate the board. Do not reuse or destroy a partial transfer
until the board owner has independently confirmed reset.

The queue derives every destination from the original grant. It checks
the cleared FECS instance, stopped channel, idle scheduler, empty list
and selected 512-byte USERD block, leaving neighboring channels alone.
It writes at most eight workspace pages in a turn through the
[Pascal BAR0 aperture](../gpu/gp106/Pramin.hpp), then publishes the
16-byte list and the final instance with the new root and saved context.
Only after the writes and a visibility barrier does it compare **all**
workspace and instance bytes, list padding and USERD again. The selector
must return to zero and the board must complete translation invalidation
before handoff. Posted-write drains, cache visibility, fault monitoring,
quiescence and invalidation require real board support. CPU fences alone
do not provide these operations.

```sh
bash scripts/build_gp106.sh upload-window
python3 -B tools/gp106_imports.py upload-window "$UPLOAD_OBJECT"
python3 -B tools/check_gp106_loaders.py "$LINUX/drivers/gpu/drm/nouveau" "$GP106_FIRMWARE" \
  --upload "$NVGPU/include/nvgpu/hw/gp106"
```

Use the path to `UploadWindowTrace.o` printed by the build. The
[test](../tests/gp106_upload_window.inc) used a RAM aperture, not
physical VRAM. It compared a 2,351,104-byte workspace and the complete
guarded allocation after ten selector changes in 147 turns. The
scheduler consumed the list read back from that allocation and completed
24 **host-generated** responses. All 34 injected faults prevented
submission. No upload object is part of a boot driver; this does not
demonstrate NVIDIA execution, CUDA or an actual transfer to the card.

### GP106 upload barriers

**December 30, 2026. Isolated object, not an installed kext.**
The [synchronized worker](../gpu/gp106/UploadWindow.inc) takes over
the MMIO part of the three upload barriers. It uses a separate
uncached page at BAR0 + 0x70000, not a second mapping of the SEC2
owner's existing FB page. The owner still has to guarantee exclusive
access, the actual mappings, power, reset, fault monitoring and
independent completion. Its final callback acknowledges completion;
it must not issue the operations twice.

- Drain before changing the PRAMIN selector. For visibility, drain,
  write back dirty lines, then invalidate system lines, in that order.
  [GP106 uses the GK20A paths](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L585-L587).
  [Dirty writeback alone](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/mm_gk20a.c#L420-L595)
  can leave clean lines cached.
- After the final comparison, with selector zero and the channel still
  stopped, invalidate all virtual addresses **for this directory only**.
  [GP106 selects GM20B](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L427).
  The [invalidate command](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/fb/fb_gm20b.c#L71-L140)
  encodes only a [28-bit page number](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fb_gp106.h).
  Check for a nonzero aligned system root below 1 TiB and the exact
  instance entry before obtaining the upload views. Do not truncate
  a 47-bit training IOVA or fall back to global invalidation.
- The [worker](../gpu/gp106/UploadBarrier.hpp) also checks initial
  idle state, both FIFO indications, elapsed time, selector and lease.
  A lost owner, unknown status, timeout or partial write stops the
  transfer, even if the corresponding reference routine only warns.

```sh
bash scripts/build_gp106.sh sync-window
python3 -B tools/gp106_imports.py sync-window "$SYNC_OBJECT"
python3 -B tools/check_gp106_barrier.py "$NVGPU"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --sync "$GP106_HEADERS"
```

Use the pinned OE4T `drivers/gpu/nvgpu` tree and its GP106 headers,
Linux v6.12 Nouveau and the same private firmware as the upload build.
The [host check](../tools/check_gp106_barrier.py) compiles only checked
reference functions in a temporary directory. ASan/UBSan and TSan
each matched 196 ordered register and delay traces, with three extra
initial idle reads in our worker. Checked 512 FIFO states, 56 valid
roots, 48 interruptions and five timeouts. The full host exercise
compared 2,351,104 workspace bytes, refused 55 fault cases and used
24 host responses. Two x86_64 objects matched with 16 imports. The
older upload build reproduced its 15-import object exactly. These
tests do not access VRAM, start a channel or establish CUDA support.

### Scheduler mapping handoff

The isolated `ports-window` object extends the synchronized upload.
A valid-looking second mapping is not necessarily the same one the
uploader checked. The [handoff](../gpu/gp106/TrainingPins.hpp) retains
the mapped selector, FIFO register pages, VRAM aperture, channel, route,
grant and task-list bytes. It requires USERD and the task list in the
same aperture window; the scheduler cannot switch away from live USERD.
Before binding and again before inserting the list, it compares all
4,096 bytes through the retained aperture, including zero padding.
The physical board owner must still keep those mappings and power valid.

```sh
bash scripts/build_gp106.sh ports-window
python3 -B tools/gp106_imports.py ports-window "$PORTS_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --ports "$GP106_HEADERS"
```

The host fixture now uses one changing aperture from upload to
retirement. It completed 24 **host** responses, refused 55 upload
faults, and rejected nine scheduler substitutions before a FIFO write.
These include a changed list entry, a changed padding byte, swapped
mappings, a replacement ticket, and a different valid route. The
relocatable object is not linked into either normal boot or Wave.
It supplies neither a CUDA runtime nor a working `nvidia-smi`.

### Checking a running channel

The separate `resident-window` build checks the engine after the runlist
is installed. A GPU can fetch a command before faulting. Even a matching
response in RAM is not enough to release its buffers. This distinction
also appears in Pectin's [job outcomes](https://github.com/Cosmo/pectin/blob/3fe0705be7b96dc822ed074476ec808b1b0c9222/drivers/gpu/completion.hpp)
and [buffer lifetime](https://github.com/Cosmo/pectin/blob/3fe0705be7b96dc822ed074476ec808b1b0c9222/drivers/gpu/buffer_use.hpp).
The OnePlus [fence wait](https://github.com/yzddmr6/onepluspad-2pro-macos/blob/7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0/drivers/soc/gpu/Sm8750Gpu/adreno830/A830Fence.cpp)
rechecks progress before sleeping. Neither V3D nor Adreno register values
apply here.

The [GP106 PFIFO definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fifo_gp106.h#L419-L505)
distinguish engine busy (bit 31) from context switch (bit 15). Wait for
both during context construction. During execution, [check the valid
channel or group IDs](../gpu/gp106/Resident.hpp) for each context state,
the bound instance, graphics power, preemption, runlist, FECS context,
PFIFO, GR, PBDMA and MMU faults through the original mappings. A runlist
notification alone is not a fault. The worker doesn't acknowledge any
interrupt. On failure, stop submitting and retain the allocation until
independent reset confirmation. A reset is never a passing result.

```sh
bash scripts/build_gp106.sh resident-window
python3 -B tools/gp106_imports.py resident-window "$RESIDENT_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --resident "$GP106_HEADERS"
```

Both macOS object builds matched, including 16 boot imports. The
[host test](../tests/gp106_training_window.inc) injects 14 faults after a
fetch and a valid reply, verifies no second submission or early release,
and exercises a successful 24-step sequence in RAM. The original
`ports-window` object still matches its earlier digest. No new MMIO,
GPU power-up, kernel launch or CUDA result on the physical Surface.

### Device-owned scheduler ports

The isolated `device-window` target no longer accepts an externally
implemented USERD provider or scheduler. The [two ports](../gpu/gp106/QueuePorts.inc)
share one retained upload aperture, grant, DMA mapping and hardware clock
sample source. The owner takes a full 4096-byte runlist snapshot between
two stopped observations. The FIFO checks it separately against the live
aperture before binding and submitting. A channel number, a run-queue
index and a [physical PBDMA](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fifo_gp106.h#L507-L569)
are different: observe only the PBDMAs assigned to the graphics runlist
in the pinned routing records. Check the [channel control](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_ccsr_gp106.h#L91-L161)
and read back power, faults and context ownership before trusting progress.

Device reads drain posted writes. They do not replace the GPU cache
operations before publishing a PUT or the per-directory invalidation
after unbinding. Confirm idle again before committing the runlist count.
An ambiguous submission keeps its backing until a separate reset is
confirmed. No reset or firmware reload is attempted by the scheduler.

```sh
bash scripts/build_gp106.sh device-window
python3 -B tools/gp106_imports.py device-window "$DEVICE_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --device "$GP106_HEADERS"
```

Two independent object builds matched. The earlier resident object kept
its digest. The [device fixture](../tests/gp106_device_window.inc) handled
55 rejected uploads, a 24-step host response sequence and 27 additional
cases including a busy engine between the base and count words. These
tests emulate device responses, not computation on a GTX. A trusted board
owner, physically reserved VRAM, working boot firmware and a hardware
submission are still required. No installed driver or EFI change.

### Card-owned PCI windows

The [card-window object](../gpu/gp106/CardWindow.cpp) provides the BAR
views for the controller boot, initial GR context and device-owned queue.
It requires a previously enabled, exclusively held device. It does not
switch on the base, change PCI command bits, reserve VRAM or choose a ROM.
The owner checks the device identity, memory descriptor, mapper and pinned
mapping set before handing off each phase. None of the 32 offsets are
parameters from a client. There is one shared PRAMIN window. DMA backing
must not cover BAR0, including when the IOMMU assigned a different IOVA.
Mapping loss during use is sticky; teardown after exposure requires a
separate confirmation that the board is quiescent.

```sh
bash scripts/build_gp106.sh card-window
python3 -B tools/gp106_imports.py card-window "$CARD_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --card "$GP106_HEADERS"
```

Two builds matched and the 24 object imports matched the boot collection.
The [host fixture](../tests/gp106_card_window.inc) rejected 412 mapping or
lifetime errors and 20 DMA page overlaps. With emulated register and
completion responses it exercised the handoff through 24 training steps,
unbind and unload. This is not evidence of GPU execution. The
[owner contract](../gpu/gp106/CardWindow.hpp) still needs real exclusive
power and memory leases, trusted firmware and board state, live controller
and GR observations, interrupt handling and recovery. The object is not
in any boot profile.

### First context through the card aperture

#### Pinned graphics records

The separate `record-window` build removes the synthetic context-record
callback. Before mapping BAR pages, the [card owner](../gpu/gp106/RecordWindow.inc)
copies two retained TOP/PFIFO snapshots and the four complete graphics
tables into its own storage. It validates their route generation, ordinal,
controller, capacity and graphics queue assignment, and checks each table's
SHA-256 against the existing reference pins. The operation plan is derived
from those same bytes. Before FECS graphics setup it checks the installed
instance and verifies the routing, file digests and plan again. The input
storage belongs to the board owner through `open()`; this does not add a
user-client API or acquire engine ownership.

```sh
bash scripts/build_gp106.sh record-window
python3 -B tools/gp106_imports.py record-window "$RECORD_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --record "$GP106_HEADERS"
```

The address/undefined-behavior tests refused 12 invalid sources before any
register mapping, including a changed word in each table. Mutating the
original snapshots and table bytes after `open()` did not change the job.
The existing context and queue checks then ran on the retained bytes,
including 24 simulated training responses. The relocatable object has
27 imports, checked against the installed boot collection. No new kext,
board firmware, physical GPU execution, CUDA or `nvidia-smi` was tested.

In the record build, both MC ordering points and the intermediate GR
idle checks also require an unassigned PFIFO engine before the first
runlist submission. The [upstream quiet check](https://github.com/nvdriver/nvdriver/blob/b5f70323c0a9e79f4d9350b2e6538e86e480636c/src/nvidia/src/gpu/gp100_gr_init.rs)
tests graphics activity; quiet alone cannot establish exclusive use.
The host fixture rejects a current channel (including channel zero),
a reserved state, a group appearing after stores and a channel appearing
after timeout restoration. This is a sampled refusal check, not a lock
or evidence that a foreign channel caused any physical display fault.

A CPU mapping can remain after PCI memory decoding changes. The updated
record build pins the power-management capability offset and checks the
provider open, D0, exact PCI Command and BAR0 against the retained lease
before reading the GPU identity again. It does not turn the device back
on, rewrite PCI Command or claim an unmap is safe. Eight host fixtures
revoked the PCI state after opening and made BAR0 inaccessible; all
refused without reading BAR0 and retained their mappings until the
fixture supplied independent quiescence evidence. This checks refusal
behavior, not the physical panel during a power event.

#### Instance aperture

The separate `instance-window` object replaces the first-context
memory callbacks in `CardOwner` with operations on its retained
PCI mappings. A previously verified firmware boot, live board owner and
exclusive VRAM grant are still prerequisites; this build provides none
of them. Do not add it to an OpenCore payload or call it on a live card
from the capture, capacity or status drivers.

The context sequence follows the distinction in
[Nouveau's first context](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/gr/ctxgf100.c#L1433-L1553)
between the initial scratch header and the context saved at offset
0x80000. The [card code](../gpu/gp106/InstanceWindow.inc) writes the
temporary tree before exposing the instance, then compares two reads
before FECS bind. Invalidate only its video-memory PDB
([GP106 aperture encodings](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fb_gp106.h)).
The training driver's later host-memory PDB still uses the system
aperture. The first owner checks the context, channel slot, selector,
device and monotonically increasing time around each transfer. After a
WFI save and FECS detach, read the saved context twice with a visibility
barrier, then clear and read back the instance pointer.

The [Pectin submission path](https://github.com/Cosmo/pectin/blob/3fe0705be7b96dc822ed074476ec808b1b0c9222/drivers/gpu/submission.hpp)
is a useful precedent for retaining buffer ownership through completion
and recovery. Its Adreno registers and firmware are not applicable to
GP106. Here a changed owner or failed read invalidates the entire
session. BAR mappings cannot be released until the board owner
independently establishes quiescence.

```sh
bash scripts/build_gp106.sh instance-window
python3 -B tools/gp106_imports.py instance-window "$INSTANCE_OBJECT"
python3 -B tools/check_gp106_loaders.py "$NOUVEAU" "$GP106_FIRMWARE" --instance "$GP106_HEADERS"
```

On 24G720 two builds matched. The address and undefined-behavior
sanitizers checked 24 interrupted first-context jobs, in addition to the
existing 412 mapping and lifetime refusals. The valid RAM model preserved
surrounding memory through two VRAM PDB invalidations and the 65,536-byte
save, then used that same memory in 24 synthetic training steps and
retired the queue. No physical GPU command had completed. The remaining
requirements include independently trusted board firmware, physical
VRAM and engine ownership, controller and interrupt handling, and an
executing GPU workload. CUDA and NVML are not available.

The first-context worker now also compares the temporary VRAM page tables
with the mirror after header setup, before returning the binding, and on both
sides of context-pointer removal. A matching instance pointer and two equal
context-image reads are insufficient if the address translations changed.
It reads the owned table range, not addresses taken from potentially stale
entries. The host fixture rejected five additional changes to directory,
leaf and unused entries at different phases (29 interrupted jobs total).
The unchanged case saved 65,536 bytes and continued through all 24 training
responses in the model. This did not run code on the GTX or change its
boot driver.

#### Read only the saved context

On December 31 the isolated `instance-window` build stopped copying the
512 KiB dummy prefix during the first post-save read. The prefix still
exists in VRAM. The header is initialized and checked before generation,
and both saved-image reads now start at the exact reserved offset
(`scratch.offset + 0x80000`). The [session](../gpu/gp106/FecsExchange.cpp)
checks that address against its original allocation, not the current
instance pointer. It requires two non-overlapping host views of exactly
the reported size. The barrier between reads, all page-table comparisons,
the cleared-pointer readback and the second invalidation remain mandatory.

For a 65,536-byte image this changes context-data reads from 655,360
to 131,072 bytes, avoiding 131,072 32-bit aperture reads and a 524,288-byte
host allocation overhead. This is a size calculation, not measured GPU
latency. The RAM fixture rejected eight additional readback faults
(53 graphics cases total) and 29 interrupted card jobs. It retained the
24-step queue test. Two object builds matched SHA-256
`beea9e3c1779a6dae4666858a3d45c77fb66e5eb1464fc34d2961997928201bf`
and the same 24 import providers. The preceding `card-window` build kept
its original digest. **No live card command, CUDA or NVML result.**

### Training queue backing

[QueueBacking](../gpu/gp106/QueueBacking.cpp) connects the saved-context
fixture to the existing training allocation and a separate 4 KiB GPFIFO.
It accepts no supplied bus addresses. Both DMA commands use the same
caller-supplied mapper. The second [segment walk and synchronization](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IODMACommand.h)
must reproduce the original root and image. Only the small-page table
containing the read-only queue entry and the directory pointing to the GR
workspace change. The VRAM image remains a CPU mirror. Neither USERD
cursor advances.

The owner must check the complete 13-page image before binding and verify
the FIFO against its private copy before binding and before each submission.
Failure invalidates the root. As with the original allocation, release is
only for unpublished or demonstrably quiesced work. A failed cleanup blocks
reuse. A hardware channel would have to quarantine **both** allocations
together if an unbind could not be proven.

Run the same `memory` build and context reference commands above. The
[test channel](../tests/gp106_queue.cpp) supplies the mapper, execution
and completion signals, including independent host/device buffers. It is
not a CUDA backend. The object is not linked into the mapper kext.

On 24G720, ASan and UBSan passed four buffering combinations for each
of eight simulated FECS captures (32 runs of 24 steps), plus 86 failures
including aliasing, changed IOVAs, corrupted pages and failed teardown.
The context comparison matched 6,138 layouts, including placements at
the top of the 40-bit VA space. The x86_64 queue object used eight
external symbols already imported by the mapper. The separately rebuilt
mapper bundle remained byte-identical. No GPU access, VRAM upload,
physical device mapping, hardware queue submission or CUDA execution.

### Pascal queue control

[QueueControl](../gpu/gp106/QueueControl.cpp) now implements the training
channel over a narrow device interface. The [mapped port](#pascal-userd-port)
now implements cursor access, but only the test provides an engine owner.
A real owner must retain the entire allocation through
shutdown, validate the device generation and VRAM reservation, implement
device ordering and recover from faults. No PCI access or kernel entry
point is present in this control object.

The first publication advances PUT from zero to two so the GPU sees
the compute-class bind before step 0. Subsequent publications advance
one entry at a time, up to slot 25 without reuse. The claimed queue
must still contain the verified launch for the current step. A stable
PUT/GET/PUT observation checks the [Pascal C06F control fields](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/host/clc06f.h#L47-L63).
The [Nouveau publication path](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nouveau_dma.c#L69-L111)
orders and drains writes before publishing. A CPU fence alone does not
implement that device contract. Advancing GET is not a completion:
the runner still checks every release and all 32 coefficient bit patterns.

The controller rejects stale owners, backwards or torn control words,
out-of-order entries and ambiguous publication without retry. A failed
stop or abandoned run quarantines both allocations. The owner must keep
the controller, device and backing alive until independent reset is
confirmed. Neither a successful calculation with a failed unmap nor
an unproven stop counts as success.

Run the `memory` build and [channel comparison](#gp106-command-channel-layout).
The pinned header matched the 512-byte block and both offsets. With a
separate byte-array control block the [host test](../tests/gp106_queue.cpp)
ran 32 simulated runs of 24 steps, alternating fetch-first and result-first,
and rejected 106 failures. The 24G720 mapper rebuilt byte-identically and
links neither the controller nor the simulated device. Nothing was loaded,
and these tests do not demonstrate an NVIDIA command or CUDA execution.

### Pascal USERD port

[UserdPort](../gpu/gp106/UserdPort.cpp) implements the C06F queue port
for one already pinned 512-byte control block. Its [owner contract](../gpu/gp106/UserdPort.hpp)
requires an exclusive engine, a live ticket for the same framebuffer
reservation, an uncached CPU mapping, a powered GPU and a device-specific
write drain. **No physical owner is installed or linked.** Treating a
PCI BAR as linear framebuffer memory would not satisfy this contract.

Only GET and PUT can be read. The only store is a 32-bit PUT, using
the [C06F layout](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/host/clc06f.h#L47-L63).
The queue rechecks its private mapping and contents and reads back the
first immutable FIFO word after a barrier, following the ordering of
[Nouveau's FIFO path](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nouveau_dma.c#L67-L90).
No output buffer is copied back over a GPU result. After the owner drains
device writes, the port verifies idle cursors, time and identity again.
Loss of ownership, an expired deadline or ambiguous readback is terminal.
If stopping fails, keep the allocations pinned until independent reset.

`bash scripts/build_gp106.sh memory` runs the original queue tests and
the same simulated runs through this port. ASan and UBSan passed 32
hosted control blocks x 24 steps and 36 extra rejection cases, including
a failed stop after an uncertain write. Disassembly of the x86_64 kernel
object showed one store to the mapped PUT at 0x8c between two fences,
not a write to the mapped GET at 0x88. The fixture supplies device
responses, execution and the control block in RAM. There was no physical
mapping, card access, firmware change, CUDA submission or model training.

### One-shot runlist encoding

On 2026-12-15 the [runlist check](../gpu/gp106/Runlist.cpp) connected
the claimed queue to the page reserved by the frame arena. The page
address comes from the arena, never a supplied BAR offset. Require the
same grant, generation, channel, USERD, FIFO, all training page addresses,
saved GR image and tag. Compare a separate 4 KiB snapshot against the
group/channel records and zero padding. The serialized owner must provide
two consecutive, idle and exclusive readings newer than the topology,
including a matching runlist ID and a queue mask containing this channel.
An old queue serial cannot consume a new allocation. An attempt on the
current claim consumes the opportunity, even on failure.

The [reference check](../tools/check_gp106_context.py) selects the
[GP106 FIFO](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2099-L2123),
[two-queue format](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gp100.c#L35-L48)
and [commit function](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L405-L423).
The test records the two reference words in RAM. With the context
commands above, ASan/UBSan passed 32 simulated bindings covering all 16
accepted runlist IDs, 24 training steps each, plus 45 rejection cases.
The test supplies ownership, page readback, scheduler identity and all
GPU responses. No register access, VRAM write, physical submission,
hardware completion, CUDA or training was performed.

### Pascal channel lifetime

**2026-12-15: offline only.** The [queue owner](../gpu/gp106/QueueControl.cpp)
and [one-shot sequence](../gpu/gp106/Runlist.cpp) now share the state of
the scheduler claim. A successful encode is not a successful bind. Before
the first possible bind, hold both mappings. Require a new, consecutive
sample of ownership, identity, time, instance readback and drained writes
at each transition. Use separate 150 ms and 128-wait budgets for startup
and retirement. These are test limits, not measured hardware latencies.

The [Pascal FIFO](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gp100.c#L113-L133)
selects [instance-only bind](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gm107.c#L31-L42).
Do not issue the older channel runlist-selector write. Follow
[channel initialization and finalization](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/uchan.c#L269-L301):

1. Bind the reserved instance, start the channel and commit the verified
   group/channel pair. Wait for scheduler completion before permitting PUT.
2. Stop, request hardware group preemption and wait for it separately.
   Commit zero entries for this exclusive list. Here the allocation is
   fixed and still pinned, so reuse the page without changing its contents.
3. Wait for removal and require idle engines before unbinding. Only a
   further drained observation of idle engines and a clear instance permits
   release. A reported stop alone cannot unpin either allocation. Isolation
   blocks late operations until the owner confirms an independent reset.

The [reference check](../tools/check_gp106_context.py) now also requires
`gm107.c`, `gf100.c`, `chan.c`, `uchan.c`, `runl.c` and `nv50.c` in the
Linux v6.12 `nvkm/engine/fifo` directory. The [test recorder](../tests/gp106_fecs_reference.c)
compiles nine additional upstream routines against private memory. It
substitutes one exclusive hardware group and channel for the kernel's
dynamic scheduler lists, and records the two commit words together.
It checks both pending masks bit by bit. The [host tests](../tests/gp106_queue.cpp)
compare the seven operations for 32 simulated lifetimes, across 16
runlist IDs and 24 steps per lifetime. The 186 fault cases include an
early stop report and a delayed callback after isolation.

These records cannot program a card. There is no installed physical owner,
engine readback, scheduler lock or register access. Nothing here is part
of the manual qualification kext or evidence of GPU execution.

### Integrated scheduler owner

The [scheduled engine](../gpu/gp106/ScheduledEngine.cpp) connects the
one-shot runlist to the actual USERD and training control code. Its
mapping owner pins a private block; the scheduler port provides the
independent page readback, drained observations and a single bounded
operation per command. Initial GET and PUT must be empty. Each transition
has its own 150 ms window and a finite wait count. Observations must
fall between monotonic host clock readings. The port is responsible for
checking ownership and the same deadline again at the operation itself.
An uncertain operation is never replayed. After a possible start, no
lease or training storage is released without confirmed retirement or
isolation followed by independent reset.

**2026-12-15, simulated hardware:** the [fixture](../tests/gp106_queue.cpp)
completed 32 integrated runs of 24 steps, comparing seven operations per
run to the pinned Linux v6.12 FIFO reference. Three initial readback
failures released unused reservations. Another 68 failures across the
twelve observations and ten action boundaries required isolation.
The context reference check and `bash scripts/build_gp106.sh memory`
passed, including x86-64 kernel compilation. The memory build only emits
objects. These tests made no hardware BAR writes or GPU submissions.
The passive qualification kext is unchanged.

The separate [Pascal eGPU experiment](https://github.com/TheTom/pascal-egpu)
reports the same GP106 BOOT0 value on a desktop GTX 1060, but lists compute
dispatch as planned. Its Apple Silicon Thunderbolt transport does not
qualify this Surface's internal mobile PCIe path or establish CUDA support.

### Register-backed scheduler

**2026-12-15, RAM tests only.** The [FIFO port](../gpu/gp106/FifoPort.cpp)
uses two already-owned pages: the global FIFO page and the channel's
slot page. It cannot map BAR0, request power, load firmware, select an
arbitrary register or open a user client. It is not linked into either
qualification build. A future device owner still has to prove physical
page identity and keep the global scheduler, power generation, engine
status and posting barriers valid. The [owner contract](../gpu/gp106/FifoPort.hpp)
does not itself provide those guarantees.

GP106 uses the [Pascal FIFO](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gp100.c#L113-L123)
with [GM107 channel operations](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gm107.c#L31-L42).
The port reconstructs the [instance and control destinations](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L37-L65)
from the lease. It checks the [runlist words](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L398-L423)
against the reserved page and route. [Group preemption](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk110.c#L57-L64)
and [pending completion](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gf100.c#L347-L350)
are separate operations. An ownership loss or timeout between the page
and count writes leaves the second word untouched. No retry; quarantine
the allocations until an independently confirmed reset.

TOP uses a four-bit runlist field. This is not the number of
[GP106 engine runlist registers](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fifo_gp106.h#L103-L134).
The hardware path now limits selection to the seven available slots,
IDs 0 through 6. The [shared offsets](../gpu/gp106/FifoRegisters.hpp)
are compared directly with the pinned NVIDIA header. IDs 7 through 15
remain representable for inventory but fail before preparing copy DMA,
arming a training run or reading a pending word.

The [RAM stand-in](../tests/gp106_registers.inc) compares all 8192 bytes
with the existing model after each transition, including unchanged bits
in the masked control word. ASan and UBSan passed 32 simulated runs of
24 training steps and 166 additional rejection cases. These include
aliased mappings, a replaced binding, torn insert and removal, failed
drains, stale readings, malformed operations and expired deadlines.
No training result has been read from the GTX.

#### Channel readback before submission

**December 26, 2026, offline.** The old port checked the instance but
could proceed after writing ENABLE without observing an enabled channel.
The [GP106 CCSR definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_ccsr_gp106.h#L91-L159)
separate the state (bit 0) from SET, CLR and FORCE_CTX_RELOAD requests.
The [nvdriver comparison](https://github.com/nvdriver/nvdriver/blob/2ed6419c5dbb7ac38f0756449403d4fbfd1b98ea/src/nvidia/kernel/rmapi_engine.rs#L5548-L5571)
also distinguishes binding the instance from enabling the channel.
No new runlist selector bits are written into that control field.

The [port](../gpu/gp106/FifoPort.cpp) now checks the expected enable
state at the drained observation and immediately before a write. It
rejects request strobes on readback, changed instance or scheduler
state, and unavailable status words. A stale second half of a two-word
commit must not publish the count. The copy path checks again before
PUT. These are refusal checks, not a substitute for hardware exclusion.

The original code missed 784 of 1,232 interruptions in the initial
[RAM regression](../tests/gp106_fifo_status.cpp). The fix missed none.
The expanded 2,168 cases also passed for channels 0, 511, 512 and 4095
across video and coherent storage. The system comparison checks every
16-bit low word against both pinned register headers. The upload test
using the original Ubuntu firmware files and pinned Linux source passed
34 refusal cases and 24 host responses. No physical GPU mapping or
execution was involved.

#### Unavailable registers during startup

Testing the FECS context controller separately exposed another problem:
30 of 42 unavailable mailbox reads did not fail the exchange. For
example, `0xbad00010` contains the bind bit and `0xdead0001` contains
the save bit. Other low bits can look like an idle or cleared register.
The [shared check](../gpu/gp106/StatusWord.hpp) rejects these status
prefixes and all-ones reads **before** interpreting individual flags.
It is for control and status words, not addresses, firmware or user data.

All 42 replies now fail, as do the six corresponding clear-read cases.
The Falcon tests require zero writes after an invalid initial scrub
or idle read. The RAM-backed graphics path also rejects bad DMA, idle,
bind and save status (45 negative cases and 3,104 interruptions in all).
These are injected failures. They do not establish that the Surface
returned one of these words or explain a physical display blackout.

Seventeen affected x86_64 **relocatable objects** reproduced byte for
byte in separate builds. Compared with the previous reviewed objects,
the undefined symbol sets were unchanged. All 17 passed
[`gp106_imports.py`](../tools/gp106_imports.py) against the 24G720
boot libraries, including both 322-import callback builds. The revised
hashes identify offline objects only. No kext, boot allowlist, firmware,
power request or startup profile changed.

The [separate GP106M field report](https://github.com/nvdriver/nvdriver/blob/ca9759233534fd0d4ed77f2f47a21f0a2fa3fc38/docs/FIELD-REPORT-gtx-1060-mobile-gp106m.md)
is a different laptop and operating system. Its baseline reported a
device through `nvidia-smi` without establishing CUDA context creation.
Its separate patched branch reported a non-page-aligned FECS context
size of `0x87500`. That value is a [test input](../tests/gp106_fecs.cpp)
only. It is not a fallback for the Surface's own mailbox response,
firmware initialization or a native macOS CUDA driver.

### USERD through a pinned window

The [GP106 device table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2207)
selects the [NV50 instance-memory implementation](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/instmem/nv50.c#L52-L87).
Its slow path splits a VRAM byte address at 1 MiB. The selector is
the aligned base shifted right 16, **not** a 4 KiB page index. Use
only a device-local target. Changing this selector affects all users
of the window, not just our channel.

The [window adapter](../gpu/gp106/UserdWindow.cpp) is an unlinked
experiment for the existing [USERD port](../gpu/gp106/UserdPort.cpp).
It validates the exact binding against an active arena, then requires
two separate, pinned pages: the selector page and the page containing
that channel's 512-byte USERD. It borrows a zero selector only and
checks it before and after a drain. A failed check after a possible
change is not permission to write again. Isolate until independent
reset. The owner must keep every other window user excluded until the
FIFO has stopped and the mapping has been returned.

The [RAM provider](../tests/gp106_window.inc) cannot establish that this
global exclusion, hardware cache ordering, or reset is possible on the
Surface. There is no real mapping provider or new boot action. The
[reference adapter](../tests/gp106_window_reference.c) needs the
unmodified `nvkm/subdev/instmem/nv50.c` alongside the existing v6.12
reference inputs. On slow machines `tools/check_gp106_context.py
--slow-host` increases wall time limits for compilation and simulation
only; it does not change device deadlines.

On the 24G720 build host, the instrumented run completed 32 simulated
queues of 24 steps apiece. The selector and aperture offsets matched
the Linux reference both below and above 4 GiB. All 39 negative cases
(12 invalid reservations and 27 adapter failures) were rejected.
These results cover address arithmetic and the software state machine,
not a GTX instruction fetch, cache flush or CUDA result.

### Isolated copy experiment

The [GP106 device table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2208)
selects the [GP102 copy implementation](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/ce/gp102.c#L27-L36),
which lists PASCAL_DMA_COPY_B. A checked copy would exercise page
translation, command fetch and completion without first launching a
GR kernel. It would **not** demonstrate CUDA. The device table is not
a measurement of the installed engines or permission to start one.

The [host image](../gpu/gp106/CopyTrial.cpp) uses the same unprivileged
[channel control](../gpu/gp106/ChannelControl.hpp) as the training
queue, but a different address space. Four 4 KiB mappings have guard
gaps. Source and command ring are read-only. Only the destination and
completion pages are writable. The five page-table pages are not leaf
mappings. The original VRAM image requires reserved framebuffer offsets
for the instance and USERD pool. The separate [host control image](#coherent-host-controls)
instead has three dedicated DMA pages and no PRAMIN access.

Two FIFO entries bind the copy class and request three 1,024-byte
rows with different input and output pitches and a one-word release.
The [reference encoder](../tests/gp106_copy_reference.c) uses the
published [C06F](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/host/clc06f.h)
and [C1B5](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/dma-copy/clc1b5.h)
fields. The CPU keeps its own private reference. The returned memory
must be independently synchronized and quiescent. A correct tag alone
cannot pass, nor is a successful comparison a hardware idle guarantee.

```sh
bash scripts/build_gp106.sh copy
python3 tools/check_gp106_copy.py "$OPEN_GPU_DOC"
```

The first command needs the same macOS SDK as the other kernel
objects. The second pins the class headers by SHA-256. On 24G720 the
full 4,096-byte command page matched, and the host model rejected all
36,864 single-byte changes, including padding, table entries and the
completion page. The existing training-channel comparison also passed.
There is no user client, GPU submission, release interrupt or change
to either qualification extension. Actual use still requires verified
routing, exclusive engine ownership, synchronization and reset.

### Engine routing

The isolated [decoder](../gpu/gp106/EngineRoute.cpp) distinguishes a
copy instance, Host engine, scheduling list, physical PBDMA and the
channel's local queue selector. Never substitute one number for another.
The [Pascal controller](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gp100.c#L113-L132)
uses the [GM200 count reads](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gm200.c#L28-L38),
not a probe that writes an enable mask. The
[TOP table](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/gk104.c#L28-L106)
identifies each device. [Runlist construction](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L755-L799)
relates devices to the membership words of the available queues.

For the first copy experiment, require a list with no other engine,
exactly one member queue and no other list served by that queue. The
local selector must be zero. An unknown routed engine still counts
as an owner. Two identical observations are not a runtime reservation.
There is no assumption that this Surface actually offers such a lane.

Only the separate `ORCHARD_ROUTE_PROBE` build includes
[the adapter](../gpu/gp106/FrameProbe.cpp). Its caller must hold
independent evidence that PFIFO is powered, idle and exclusively owned,
plus a current capacity record. The [GP100 reset mapping](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/gp100.c#L89-L98)
uses the [GK104 FIFO bit](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/gk104.c#L26-L30)
in the [device enable word](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/nv04.c#L33-L58).
A clear or changed bit vetoes a sample. A set bit is not proof of
ownership. The reader checks three fixed read-only pages, the full
physical BAR binding and two consecutive samples. It cannot enable
an engine, create a lease or submit a command. No live owner yet.

```sh
bash scripts/build_gp106.sh route
python3 tools/check_gp106_route.py "$LINUX_V612/drivers/gpu/drm/nouveau"
```

On 2026-12-15, [the reference harness](../tests/gp106_route_reference.c)
compiled five unmodified routines from pinned files in a temporary
directory. All 3,584 dedicated layouts agreed, and five shared layouts
were denied for the copy test. All 96 single-word disagreements were
rejected. The [IOKit fixture](../tests/gp106_route_probe.cpp) rejected
78 state losses, 33 map faults and 72 changes between reads. Both
qualification builds still matched their pinned binaries and helpers.
No read was made on the GTX. The reference harness uses synthetic
tables and host arrays, not Linux device access.

### Copy memory and queue

The copy build now includes [device-mapper backing](../gpu/gp106/CopyMemory.cpp)
and a [single-use transfer](../gpu/gp106/CopyQueue.cpp). This is **not**
a boot extension. The separate physical-v2 and capacity builds have no
entry point to this code. Run `bash scripts/build_gp106.sh copy` to
exercise it offline and emit the relocatable `CopyPreflight.o`.

1. Require two consecutive size readings immediately followed by two
   raw engine observations in the same generation. Recompute the route;
   a cached engine number is not evidence. Fit one instance, the entire
   rounded USERD pool and one runlist page inside a private grant. The
   board limit alone cannot supply a grant.
2. Map nine pages with a device-specific IODMACommand. Build the image
   from the returned IOVAs. Keep the reference on a different allocation.
   Compare the initial synchronized bytes and walk all nine mappings
   again, including the root, before accepting a claim and after staging.
3. Check the owner readbacks independently, including runlist padding,
   the instance and an all-zero selected USERD. The copy and training
   paths share [channel transitions](../gpu/gp106/ChannelSteps.cpp)
   and [FIFO access](../gpu/gp106/FifoPort.cpp), not a graphics context.
   Only one PUT of 2 is allowed. Require engine idle, a device drain,
   GET and PUT both at 2, retirement, unbind and confirmed revocation.
4. Compare the synchronized result and IOVAs after the channel is
   stopped. A good tag without the rows, or the rows without the tag,
   cannot pass. An ambiguous transition isolates the channel. The same
   owner must retain the queue, leases and mappings until independent
   reset. Neither a new wrapper nor a timeout can free a live mapping.

On 2026-12-15 the [memory fixture](../tests/gp106_copy_memory.cpp)
rejected 106 bad page cases and 12 lost or substituted leases and
preserved three cleanup errors. The [queue fixture](../tests/gp106_copy_queue.cpp)
used the fixed command decoder, direct and buffered memory, and RAM
standing in for the register pages. Two complete simulated transfers
passed, 62 faults were refused or isolated and 18 interruptions retained
the mapping. The 12 imports of the x86-64 relocatable object were present
by name in the reviewed 24G720 boot collection. This is not a load test.

There is still no physical framebuffer allocator, exclusive engine
owner or live mapping provider for this build. In particular, a working
IOMMU mapping does not establish VRAM ownership, power, isolation, or
that the installed card exposes a dedicated route. Do not convert the
fixture offsets or observations into defaults for a hardware test.

### Copy control window

The [window owner](../gpu/gp106/CopyWindow.cpp) now implements the
control-memory side of the copy queue. It shares the device-local
[address split](../gpu/gp106/Pramin.hpp) with the training path. As in
[Linux v6.12](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/instmem/nv50.c#L52-L87),
the selector is global. A CPU address in the aperture changes meaning
when that selector changes. The owner requires the same mapping for
the same aperture page, even across different windows. Two different
pages may never share a pointer.

The [device contract](../gpu/gp106/CopyWindow.hpp) requires a pinned,
exclusive reservation, not merely unused-looking bytes. It must exclude
other window users and power transitions and supply independent engine
observations and cache drains. The lease counters and mapper stay live
through the final DMA verification. The two readback pages are separate
from the registers, source image and DMA storage. Keep them off stack.

1. Require a zero selector, unbound channel, idle engine and no pending
   runlist or preemption. Verify three zeroed ranges before writing
   anything into VRAM. Never infer free memory from this check.
2. Write the 4 KiB instance and 16-byte runlist. Read both back only
   after both writes, check the rest of the runlist page, then hold the
   selector fixed at the chosen 512-byte USERD throughout submission.
3. Require the original channel binding just before PUT. Wait for
   both GET and the dedicated engine to finish, then drain once more.
   An idle engine without GET, GET without idle, a backwards cursor
   or an ambiguous observation cannot be used as completion evidence.
4. After confirmed unbind, zero only the three owned ranges, verify
   all three and restore the selector to zero before returning the
   mappings. Loss of ownership stops writes, including cleanup, until
   an independent owner confirms reset. No speculative restoration.

The [aperture fixture](../tests/gp106_copy_window.cpp) ran under ASan
and UBSan with direct and buffered DMA, 11 channel IDs, boundary
crossings and synthetic locations above 4 GiB. It checked all adjacent
USERD blocks, 90 complete transfers, 82 faults and 110 interruptions
across all device observations. The resulting x86-64 object retained
the exact 12 imports. Both `bash scripts/build_gp106.sh memory` and
the separate Linux context comparison also passed. These results do
not qualify a physical reservation, copy, CUDA kernel or display mode.

#### GP106 copy status

**2026-12-16, host tests only.** A dedicated route is not an idle engine.
The [copy window](../gpu/gp106/CopyWindow.cpp) checks two identical sets
of seven status words after the owner's independent drain. It requires
distinct pinned pages for DMA and copy status. A pending interrupt, MMU
fault, changing binding, switched context or another channel stops the
trial. A busy copy engine or occupied DMA channel cannot complete a job
just because GET advanced. The [accepted subset](../gpu/gp106/CopyStatus.hpp)
is intentionally narrow: an all-zero context or the exact channel or
group with no pending next ID. These reads cannot establish power,
exclusive ownership, cache coherence or an available VRAM extent.

The reference is NVIDIA's [GP106 FIFO definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_fifo_gp106.h#L413-L567)
and [CE status](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_ce_gp106.h#L58-L85).
Reject routes outside the nine engine and four DMA status entries before
allocation. Use the same Nouveau and nvgpu paths as the routing and VBIOS
checks. The [comparison](../tools/check_gp106_route.py) verifies both
FIFO and CE header hashes as well as the
[GP106 channel table](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_ccsr_gp106.h#L59-L100)
and compiles the originals in a temporary directory.

```sh
bash scripts/build_gp106.sh copy
python3 tools/check_gp106_route.py "$NOUVEAU" --gp106-headers "$NVGPU/include/nvgpu/hw/gp106"
```

The reference matched 4,096 channel register pairs and 4,456,448 register
classifications. ASan/UBSan and TSan passed 90 simulated window transfers,
130 faults and 114 ownership interruptions. A fenced copy session now
checks **both** words of every advertised channel twice within 100 ms.
Require zero interrupt, fault, preemption, seven runlist and nine engine
status words around each page. Any nonzero slot vetoes submission. An
empty table is not proof of ownership. The host checked nine capacities
and 920 refused fixtures. This is not part of the boot inventory: no
additional channel reads run at startup.

#### Private IOKit copy adapter

**2026-12-16, offline.** [CopyCard](../gpu/gp106/CopyCard.cpp) now connects
the fixed two-entry copy window to IOKit. The public entry points run once
and retire after independent reset. The adapter itself has no user client,
attach path, power request or method to enable bus mastering. Its session must already
own a GP106 in D0 with the exact decode and DMA command, a dedicated mapper,
an exclusive scheduler and a private VRAM grant for the life of the job.

The [shared provider check](../gpu/gp106/BarState.inc) verifies the
complete CPU-physical BAR, never a translated DMA address. At most ten
uncached kernel pages are mapped: identity, selector, up to three PRAMIN
pages, FIFO, channel, DMA status, copy status and flush. Identity and the two status
pages are read-only. Reuse PRAMIN offsets across selectors; refuse an
address shared by distinct offsets. Recheck the mappings, chip, enable
word and held generation on both sides of the owner's cache drain.
If a check fails, quarantine even partial mappings until independent reset.

Run `bash scripts/build_gp106.sh copy` for the [adapter fixture](../tests/gp106_copy_card.inc).
ASan and UBSan covered 16 complete host transfers and 588 faults using
simulated IOKit, including changes to a live mapping. The x86-64 object
linked with no unresolved Orchard symbols. The separate `route` and
`inventory` builds passed. Inventory matched the pinned executable,
plist and all 321 BootKC imports.

The build now compares the output bytes of each of `qualification`,
`capacity`, `inventory` and `board` with the pre-existing pin for that
mode. It does not generate a replacement pin. This caught a code generation
difference in the board reader after factoring out the PCI check. Keeping
the check in the original method restored the reviewed binary. Byte
equality is not a substitute for checking the target BootKC imports.

The [flush engine](../gpu/gp106/CopyFlush.hpp) uses the
[GP106 register definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_flush_gp106.h)
and the [GP106 dispatch](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L574-L576)
to the [framebuffer and L2 operations](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/mm_gk20a.c#L392-L552).
A framebuffer barrier orders writes into L2, not necessarily DRAM.
Require one after each of the two control images, PUT and each of the
three owned clears. After unbind and the clears, write back dirty lines
once before verifying retirement. No system cache invalidation.
Reject pre-existing work, reserved bits, a competing command or an
expired deadline. Each request has at most 100 polls with 5 us between
busy samples. Do not retry or free the mappings on failure. A deadline
cannot interrupt a stalled PCI transaction.

The route comparison above needs `hw_flush_gp106.h` and `hw_mc_gp106.h` alongside
the CE and FIFO headers. It matched 1,114,112 words against the two
sets of pending/outstanding fields. The card fixture forced each busy
bit to remain set independently, and injected ownership loss and
clock faults at all seven barriers.

The adapter checks the generation, FIFO and ticket before and after the
owner callback. No owner callback intervenes between the last page check
and the identity loads. The test supplies each of the ten pages in turn
as an alias of the readbacks, ticket, DMA image and adapter. Page masks
in that test use the full host pointer width.

An independent board reset can end DMA without fixing a kernel address
mapping. Record the first BAR teardown error across isolation and report
`Cleanup::barFault` on release after reset, not a clean release. Retire
the owner on that result. A second attempt cannot prove cleanup:
[XNU's unmap implementation](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOMemoryDescriptor.cpp#L5102-L5125)
clears the mapping address even when the lower layer returns an error.
Each handle gets one unmap and release. The test triggers the fault both
during retirement and during reset cleanup, in both DMA modes.

#### One-shot board session

The private [session](../gpu/gp106/CopySession.cpp) now implements
`BoardLease`. Before enabling bus mastering, the power owner must run
one survey on the shared, non-copyable reservation. It reserves room for
the entire sequence of observations, not just the first two. A single
reader wins, even if the read fails. The reservation now obtains its
own paired size and routing observations from the
[read-only probes](../gpu/gp106/FrameProbe.cpp). Both check the GP106
identity and the same POST indication at `0x2240c`. No PFB size access
before that indication. A set bit does not certify the firmware.

The survey releases all six page mappings before a worker can run.
Only the separate owner can then grant PCI bus mastering to that session; keep the
same provider, BAR object and physical extent, power, epoch, mapper,
scheduler and exclusive grant. Neither raw readings nor an allocation
address can be supplied to the worker. One worker consumes the verified
reservation atomically, even on failure. The session checks the
open PCI provider and mapper before and after preparing DMA. It uses
the actual IOVAs to bind the transfer, not request parameters. Each
observation includes a fixed status sample, a
[same-function read](https://docs.kernel.org/driver-api/device-io.html#accessing-the-device)
and two independent stable samples in the window. A config read alone
does not flush the GPU cache or verify DMA coherence.

The [MC register definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_mc_gp106.h#L77-L231)
and [PBDMA initialization](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/fifo/gk104.c#L694-L702)
guide the read-only checks on the existing identity page. Require XBAR,
L2, PRIV ring, FIFO, framebuffer, hub and a valid queue mask before the
size read. Carry both masks into the route pass and compare again before
mapping writable pages. Even a change to an unselected queue stops the
worker. Reject pending stall, nonstall or LTC status. Never clear an
interrupt here.

The [TOP enumeration](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/gk104.c#L53-L62)
can name an engine reset domain. Use its own validity flag and index
for the selected engine, never the logical CE instance or the runlist.
Nouveau [resolves that field](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/base.c#L58-L69)
before [looking up a fallback](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/base.c#L47-L65).
The [GP100 controller](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/gp100.c#L87-L91)
uses [this enable test](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/mc/nv04.c#L46-L49).
We require a unique record, an explicit index, its bit set and the
selected PBDMA enabled. No fallback, reset, or inference that the
domain is exclusive or that a physical CE is ready to execute.
The pinned comparison covered 12,544 TOP cases against Nouveau and
10,240 controller and queue selections against NVIDIA's GP106 headers.

#### Bus-lead transition

The sixth, independent grant word must stay zero for the entire survey.
A successful survey alone does not entitle a worker to use the bus. The
owner must publish the exact allocation ticket and continue to hold the
board exclusively. The session prepares and checks all DMA storage and
page aliases with PCI memory decode on and bus mastering **off**.

The [IOPCIFamily setter](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1243-L1265)
reports the previous bit. Check it and re-read the full command after
each transition, with the provider, D0, BAR, mapper and grant still
valid. Do not retry a contested transition. Recheck the grant between
register accesses. After certified engine cleanup, restore the bit before
releasing DMA. An uncertain transition holds memory even when the copy
adapter never mapped a page. A failed worker cannot certify its own reset.

Run `bash scripts/build_gp106.sh copy` and `bash scripts/build_gp106.sh copy-tsan`.
The [session test](../tests/gp106_copy_session.inc) covered two racing
readers, 36 survey faults and 294 interruptions (six ownership words
at each of 49 PCI checks). The transfer suite ran 12 successful and 90
failed cases, including missing, stale and revoked bus grants, under
ASan/UBSan and separately TSan. The inventory, capacity, qualification
and board kexts kept their pinned executables and boot imports. A
failed comparison, failed DMA cleanup
or incomplete release never counts as success. Quarantined memory remains
pinned until the old epoch ends, the live tickets and readiness clear,
and the owner independently acknowledges reset for that exact ticket.

On 24G720, use the object path printed by either build:

```sh
python3 -B tools/gp106_imports.py copy "$COPY_BUILD/CopyPreflight.o"
```

Both builds produced the same x86-64 object. The [verifier](../tools/gp106_imports.py)
checks the object digest and the qualification library declaration, then
uses a temporary table of zero-valued references, not the copy code, for
`kmutil libraries`. All 26 imports resolved: eleven IOKit, eight libkern,
three Mach and four IOPCIFamily, including the bus-lead setter. This is
not a load test. No installed driver contains this worker. Real board
ownership, a verified private VRAM allocation and an actual hardware
copy are still required before a compute test.

#### Provider lifetime

The private [PCI controller](../gpu/gp106/CopyProvider.cpp) owns the open,
memory decode and close for a single copy job. It is linked only into
`CopyPreflight.o`. A service must first pin a qualified GP106, mapper,
BAR descriptor and its own service object. No parameter comes from an
application. The service must hold power and reserve a sole scheduler
and a private region before entry. Finding VRAM is not reserving it.

The controller retains all four objects across the job. Require an idle
endpoint in D0, the exact original command and distinct identities. A
private mapper can have registry ID zero. Both private and registered
mappers require the original live device lease, not just a number.
[IOPCIFamily can change mapper selection during open](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1987-L2004).
Check the dedicated mapper and the whole physical aperture again under
the open. Restore decode only if the same objects, epoch, power state and
PCI command remain valid. Release DMA before restoring decode. Verify the
[close](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOService.cpp#L3324-L3351)
and read back the idle state before reporting a successful copy.

Only after the final read-only page is gone can the scheduler review
the actual placement and publish the bus grant. A refusal cannot run the
queue. A contested write or interrupted transfer keeps the open and
retains all four objects. The old worker may retire after independent
reset and complete withdrawal of the old grants. It cannot restore an
old PCI command in the next power epoch or report retirement as a copy.

The [host test](../tests/gp106_copy_provider.inc) exercised 12 VRAM and
four system-memory lifetimes and 412 faults with two competing workers, under ASan/UBSan
and TSan. This includes replacement by another mapper with the same
registry ID, and retirement while the scheduler owns the request.
Both builds produced the identical kernel object with 26 imports.
No boot profile includes this object. No copy has yet run on the GTX.

#### Private copy-engine storage

The [allocator](../gpu/gp106/CopyMemory.cpp) subdivides only a region
already pinned by the board owner. It does not scan VRAM or use the
installed memory size as a free list. Keep the bottom 256 KiB excluded
as in [Nouveau](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/fb/ramgp102.c#L10-L26)
and exclude the top 512 MiB of **addressable** memory for the
[NVIDIA bootstrap layout](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/mm/vidmem.c#L285-L336).
These are conservative bounds from different implementations, not a
claim about the contents of this Surface's framebuffer.

The one-use reservation copies the complete sorted exclusion list before
two workers can compete. Allocation re-decodes both engine observations
and takes the first contiguous 64 KiB-aligned fit. For 4,096 slots this
is 33 units: a 4 KiB instance, 2 MiB for **all** USERD entries, one
4 KiB runlist and padding. No second request or implicit fallback.
BAR mappings must also be separate from the worker, its reservation,
and the independent readiness and reset records.

The [bitmap comparison](../tests/gp106_copy_memory.cpp) checked 53,248
fragmented layouts across 4 GiB, 18 invalid ledgers and both capacity
limits. Both sanitizer runs linked identical x86_64 kernel objects
with 24 imports and no unresolved project symbols. Neither exercised
physical memory, power or PCI.

**Still missing:** no running service issues such an allocation. It must
hold power and the provider, verify firmware, FIFO and CE readiness,
pin an exclusive VRAM grant and scheduler, prove coherent DMA, and own
reset for the entire lifetime. The [allocation](../gpu/gp106/CopySession.hpp)
is a kernel contract, not a way to deduce ownership from a size register.
No physical copy, GR initialization or CUDA execution is established.
Do not install the relocatable object or add it to EFI.

#### Coherent host controls

**2026-12-16, host tests only.** The isolated copy provider also accepts
an explicit `HostGrant`. It is not a fallback for a failed VRAM grant.
It reserves only channel, group and run queue zero. The requester
cannot choose the addresses, methods, data or aperture. An authority
must own the scheduler and idle engine throughout. The survey still
checks capacity, enable bits, both TOP snapshots, exclusive route and
vacant channel slots with PCI bus mastering off. No grant is inferred
from the inventory. Nothing in the USB or daily boot calls this path.

The [GP106 HAL](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L479-L552)
selects a [shared channel bind](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gm20b/fifo_gm20b.c#L45-L70),
[GP10B RAMFC](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp10b/fifo_gp10b.c#L45-L139)
and the [GK20A runlist](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/fifo_gk20a.c#L3402-L3440).
Use coherent target 2 in the instance and list base page words,
but in the **low** USERD bits. The second channel entry word is zero.
For an empty list submit just the count, as in
[nvgpu](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/fifo_gk20a.c#L3580-L3601).
The host image uses the GP106 [class selection](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L201-L210),
including C06F signature and [C0B5](https://github.com/NVIDIA/open-gpu-doc/blob/9fdf5c4062007929d9f4e6cbad9c9771fe61b880/classes/dma-copy/clc0b5.h).
The existing Nouveau image uses C1B5. Both appear in the
[GP102 list used on GP106](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/ce/gp102.c#L27-L36).
There is no live class negotiation or retry.

The [host allocator](../gpu/gp106/HostControls.cpp) keeps three aligned
pages for instance, USERD and runlist, separate from the nine-page
payload. **Both** commands are limited to 40-bit device addresses.
The first comparison with a 44-bit directory address passed with
[GP106 masks](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_ram_gp106.h#L175-L178)
but lost the top nibble through the actual [shared PDB writer](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp10b/mm_gp10b.c#L405-L426)
and [eight-bit high field](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp10b/hw_ram_gp10b.h#L175-L178).
The [dual PDE writer](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp10b/mm_gp10b.c#L145-L194)
also holds the small table page number in 32 bits. Do not widen
either command based on the 47-bit training payload experiment.

The payload can be synchronized before use and after retirement.
Control pages cannot use a bounce buffer: PUT and GET share a live
cache line. Require the direct CPU physical segment and the same
device mapper translation at both ends of each 4 KiB control page.
Do not infer this from `kMapped` alone; compare
[IODMACommand's preparation paths](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IODMACommand.cpp#L1120-L1150).
There is no switch to a global mapper. Require distinct translations
for all twelve pages. No address is exported. The reserved BAR views
exclude the selector and all three PRAMIN apertures in this mode.

Given unmodified local checkouts of the two pinned revisions above:

```sh
python3 -B tools/check_gp106_system.py "$NVGPU" "$OPEN_GPU_DOC"
python3 -B tools/check_gp106_copy.py "$OPEN_GPU_DOC"
bash scripts/build_gp106.sh copy
bash scripts/build_gp106.sh copy-tsan
```

The [reference harness](../tests/gp106_system_reference.c) uses the
hash-checked operations in a temporary directory, not in the driver.
The [comparison](../tests/gp106_system.cpp) matched 1,024 layouts
against both register sets, including the instance, group, channel,
register fields and all five page tables. Each run rejected 36 altered
inputs. Both 4 KiB command pages matched their respective class headers
and failed against the opposite class.

The [window](../gpu/gp106/CopyWindow.cpp) rechecks all twelve saved
translations at binding, before publishing PUT and when retiring the
queue. A mapping must still point to the *same* page, not merely a
distinct valid page. Both sanitizer suites exercised 58 rejected
allocations, 24 changed mappings before PUT and 12 aperture or guard
faults. The two kernel object builds matched byte for byte and passed
the [26-import check](../tools/gp106_imports.py). The comparison uses
simulated IOKit objects; it cannot detect remapping by a concurrent
device owner. The exclusive lease remains mandatory.

This replaces a need for a VRAM **control allocation** in this one
experiment. It does not initialize a cold board, prove system-memory
coherence on this base, or provide a scheduler, a reset owner or CUDA.
There is no board submission in this build.

#### Direct copy page survey

**2026-12-17, built and host-tested only.** `bash scripts/build_gp106.sh host-survey`
produces a separate qualification driver and request helper. This is
not the `lease` binary on the Kingston. Do not swap the two: the new
service also requires the `orchard,gp106-host-trial` marker and reports
`direct-survey-v1`. Neither the daily EFI nor a trial profile is
changed by the build.

After successful training-image release, in the *same* attended memory
request, the [checked session](../gpu/gp106/OrchardGP106Qualification.cpp)
can test the actual [control and data allocator](../gpu/gp106/HostControls.cpp)
without requesting a FIFO, copying in methods, enabling bus mastering or
starting an engine. The [survey](../gpu/gp106/HostSurvey.cpp) requires
three control pages and nine payload pages at once. The buffers are
zero. Recheck the original PCI command, D0, private mapper, provider and
power window across allocation, mapping, synchronization and teardown.
No address is reported or retained between requests.

* Compare every 4 KiB page with the corresponding CPU physical segment
  and both ends of its device translation. Check distinctness across
  both commands. Walk again after [separate outward and inward syncs](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IODMACommand.cpp#L1065-L1096).
  A bounced payload may be useful to another transfer, but cannot
  establish twelve direct pages here.
* Attempt both releases after any error. Accept only
  `OrchardHostMapping=twelve-direct-and-released` with the complete
  success report. A mapping error, lost lease, changed bytes or an
  uncertain release blocks inventory in that instance.
* The [139-case test](../tests/gp106_host_survey.cpp) includes ten
  lifetime edges, per-page alias and translation errors, changed data,
  both teardown errors and a clean allocation afterwards. It passed
  under ASan/UBSan and separately TSan. The kernel and request helper
  reproduced byte for byte. Of 326 imports resolved on 24G720 only
  `memcmp` was new relative to `lease`; the separate submit object still
  imports 26 names. No copy queue or bus-lead setter was linked into
  the survey. Even an eventual hardware pass would prove host-page
  translation and release, **not** device visibility, a copy, a CUDA
  launch or a training result.

#### One-use copy dispatch

**2026-12-17, copy object only.** The [provider](../gpu/gp106/CopyProvider.cpp)
now has an internal scheduler for the coherent host job. A separate
board owner must already have exclusive control, the power and DMA
leases, a live epoch and ticket, and an independently assigned copy
engine, runlist, queue, enable bit and channel count. Neither an empty
FIFO nor a passed mapping survey can supply that grant.

1. Consume the dispatch once, including on failure. Require two fresh
   capacity observations followed by two route observations, and compare
   the result with the assignment. Use channel, group and run queue zero,
   three distinct host controls and no VRAM control allocation.
2. Only this exact job may claim the empty bus-lead permission word.
   Limit admission to one existing runlist interval (150 ms) from issuing
   the dispatch. Check monotone uptime before opening, at approval and
   [before enabling DMA](../gpu/gp106/CopySession.cpp). A delayed
   worker must still be able to close the device and clean up.
3. Withdraw only the original ticket. Revocation during transfer does
   not authorize unmapping or reset. Keep an uncertain job isolated
   until independent power/reset evidence, even after its ticket expires.

Run `bash scripts/build_gp106.sh copy` and `bash scripts/build_gp106.sh copy-tsan`.
The [dispatch fixture](../tests/gp106_copy_dispatch.inc) uses competing
workers, both mapper identity cases and two memory views. Four modeled
jobs completed and 88 interruptions were checked, including expiry after
the FIFO survey, clock rollback and a replaced ticket. A second provider
could not reuse a completed dispatch. No controller has issued this
grant on the Surface. No qualification driver includes this submission
object, and no result here is a hardware copy or a training step.
The ASan/UBSan and TSan runs passed. Both produced byte-identical
`CopyPreflight.o` objects with the same 26 external symbols.

#### Power changes during a copy

**2026-12-17, separate copy object, no live transfer.** Each
[host dispatch](../gpu/gp106/CopyProvider.hpp) now binds one PCI parent
and one interested service. The independent owner must retain those
services and the dispatch through worker and callback drain. The owner
forwards only the original parent's will-change notification and
invalidates the dispatch on did-change or detach. The callback makes
no PCI calls and never waits for a worker.

During an admitted job a single notice can request 500 ms from
[IOKit](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/IOKit/IOService.h#L1666-L1673).
It revokes permission for subsequent work. The worker may acknowledge
only in the first 250 ms, after known clean release and close, with
the same live parent and service. Expiry, another notice, a lost
provider or uncertain DMA cannot authorize a late acknowledgment or
another submission. Even a completed transfer interrupted at close
is not reported as a successful copy. An isolated job still needs
independent reset evidence; a power notification cannot replace it.

ASan/UBSan and TSan each completed four host jobs and **152**
interruptions, including loss of power permission at open, decode,
enable, active transfer, disable and close. Both builds produced
byte-identical objects. The [boot check](../tools/gp106_imports.py)
resolved 27 names; only `IOService::acknowledgePowerChange` was new.
This supersedes the earlier 26-name copy object. No new kext, boot
profile, live power callback, or physical GPU test is implied.

#### Assignment before host allocation

The [route decoder](../gpu/gp106/EngineRoute.cpp) now compares the
interrupt, reset and fault assignments in the two existing TOP reads.
Keep these three namespaces separate. Sharing a number across **different**
namespaces is fine. Sharing a line with another TOP device, even one not
on a PFIFO runlist, is not supported here. The host job also needs its
own runlist and PBDMA. No extra MMIO or interrupt registration.

The [Nouveau v6.12 TOP reader](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/gk104.c#L44-L63)
retains seven fault ID bits. The [GP106 HAL](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c#L505-L551)
selects a [five-bit decoder](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_top_gp106.h#L223-L245).
Reject a marked ID above 31 instead of mapping it onto another fault
source. A valid field containing zero is distinct from a missing field.
Never inherit a missing interrupt, reset or fault ID from the preceding
record. These checks apply to declared routes, not all physical wiring.

Before allocating the first DMA buffer the [copy provider](../gpu/gp106/CopyProvider.cpp)
compares the full table assignment with the dispatch from the board owner.
It cannot obtain that authority from the hardware table. The dispatch
fixture counts payload and control buffer requests separately to catch a
refusal that is too late. Run the [route comparison](#gp106-copy-status)
with the GP106 headers, including `hw_top_gp106.h`, then both copy
builds above. The comparison checked 32,768 valid triples, rejected
98,304 wider identities and exercised 768 missing, shared or inconsistent
cases. The two sanitizer suites each exercised four complete modeled
jobs and **192 interruptions**. The two kernel objects matched byte
for byte, with the same 27 imports as before. No physical interrupt
assignment or copy has been observed.

#### Route before channel access

In the isolated `copy` build, a bad route now fails **before the
first channel page**, not just before allocation. The [reservation](../gpu/gp106/CopySession.cpp)
checks the two structural reads against the existing capacity and
enabled domains. For system memory it checks the dedicated lane and,
when present, the caller's separate assignment. For video memory it
checks placement without retaining a grant. The provider repeats the
check before requesting storage. Neither the survey nor a vacant
channel is an authority to submit.

The [scanner](../gpu/gp106/FrameProbe.cpp) rechecks all 64 TOP words
and the reported PBDMA membership words while each channel page is
mapped and again after its release. The two full passes and 100 ms
limit are unchanged. This can catch a changed table between pages;
it does not exclude another writer. The owner still has to do that.

The [dispatch test](../tests/gp106_copy_dispatch.inc) separately
disables the copy engine or queue, shares a queue, and varies the
assignment. In each of four mapper and buffering combinations the
same 16 bad routes must reach neither a channel page nor either
buffer request. The [session fixture](../tests/gp106_copy_session.inc)
also changes both ends of each table at each mapping. These checks
do not put a copy driver in the boot profile or exercise a real GPU.

On 24G720 the ASan/UBSan and TSan host runs each passed those
64 refusals, four modeled jobs and 204 interruptions. The two
kernel objects matched, as did the clean rebuild after making the
40-bit and 47-bit width arguments explicitly byte-sized. The
standalone import check verified all 27 names against the boot
collection. No kext was packaged or loaded.

### Compute-only submission deadlines

The runner rechecks elapsed time after cursor reads, then passes the
smaller of the step and total remaining budgets down to the queue.
The host port checks again immediately before publishing PUT. Comparing
elapsed intervals avoids wrapping an absolute deadline. A claim stopped
before binding can no longer bind later. The simulation delayed each
of three cursor checks and the final publication, with one microsecond
left overall. None advanced PUT. The revised host suite passed 32 runs
of 24 steps and rejected 111 faults. No hardware queue implementation
or GPU display routing is included. On the devices boot the GTX was
absent from PCI and the mapper service count was zero; no CUDA command ran.

### Training memory release

The queue's exclusive claim now lives on the training memory itself. A
second reference previously bypassed the queue's discard guard, including
when the containing object's destructor ran. Discard now returns busy
while claimed, including after a failed stop. The owner must still retain
the full queue until successful unbind or independent reset. Destroying
it prematurely would strand the mappings rather than unmap live pages.

The simulated queue checks direct release during submission and quarantine
alongside the existing 32 runs and 106 fault cases. Two mapper builds
including the revised memory object matched SHA-256
`47c32d211860edbc0f69da0ac7edce73281dd3e8ab5f71066fa23086cfba8864`.
The plist and 323 import providers are unchanged. No physical mapping,
queue submission or CUDA execution is implied.

### Device mapper qualification on the combined trial (2026-12-02)

The combined boot read GP106 BOOT0 `0x136000a1` and restored PCI command
zero. It had no registered IOMapper, and both the running kernel and Apple's
boot-args variable had `dart=0`. ACPICA decoded the live checksum-valid,
136-byte DMAR: the first unit specifically covers Intel 00:02.0; the second
is include-all for segment zero. The only RMRR is **40 MiB for 00:02.0**,
not the GTX. Preserve that reservation. Firmware coverage does not prove the
GPU has an active device domain. Nothing here edits DMAR or boot arguments.

`bash scripts/build_gp106.sh mapper` builds the optional training-memory test
kext and runs the address-space and device-state tests. Its provider is the
successful aperture driver; it additionally requires the one-byte property
`orchard,gp106-memory-trial` = 1 on the exact Surface NVIDIA PCI device.
The [PCI open path](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp)
can request a device mapper via `IOPCIUseDeviceMapper`. The test accepts only
a direct AppleVTDDeviceMapper on that PCI function, never the system mapper
or an unresolved phandle. See [XNU's mapper lookup](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOMapper.cpp).
It requires memory decode and bus mastering off both before and after open,
and checks PCI state again after closing. It never publishes the page-table
root or any bus address to hardware, enables bus mastering, opens a channel,
or offers a user client.

On a qualified boot the test allocates 13 mapped pages, builds the real
training payload and VM tables, synchronizes outbound and inbound, verifies
the image, then unmaps. `OrchardTrainingMemoryState` must be
`training-memory-prepared-and-released` with status zero before proceeding.
The unmap result comes from an explicit `IODMACommand::complete()`: XNU's
[clearMemoryDescriptor](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IODMACommand.cpp)
does not propagate that status when it implicitly completes.
**Built and host-tested only.** On 24G720, `kmutil libraries` resolved all
309 imports of the original trial against the bundle's declared libraries; the aperture probe also
rebuilt byte-for-byte identically to the hardware-tested binary. The separate
CUDA cubin test again returned 77 (no CUDA driver library). No mapper-enabled boot, device mapping, GPU
transfer, kernel launch or CUDA training has passed. An isolated VT-d boot
must first preserve Intel display and connectivity; do not edit the internal
EFI, delete the display reservation, or replace normal boot's NVRAM values.

On the 2026-12-12 camera boot the endpoint was absent under the Surface
bridge. No GPU commands were issued. The revised offline mapper test keeps
a temporary, unmapped CPU reference and compares all 53,248 bytes after
the inbound sync, including command buffers, launch descriptors, all five
VM tables and unused entries. The backing object cannot return a nonzero
root address or read a step until this check succeeds. It clears and frees
the reference on success or discard. Host corruption fixtures do not
establish that the hardware can map, execute or train.

### Read-only memory trial audit

Run as a regular user. Build the optional reader once so the audit can query
the live ACPI property without exporting an AML file. Without the reader it
reports firmware as unknown and still inspects the registry.

```sh
mkdir -p build
xcrun clang -fobjc-arc -framework Foundation -framework IOKit tools/read_acpi.m -o build/gpu-read-dmar
python3 tools/surface_orchard.py --check-gpu
```

On the 24G720 camera boot this matched the original two remapping units and
the Intel display reservation, but found `dart=0`, no IOMapper and no
enumerated GTX below RP05. **Exit 77 is expected on daily boots**. The audit
does not print boot arguments or table bytes, read PCI registers, call any
power method, load a driver, change firmware or submit work. An unknown or
different [DMAR layout](https://github.com/torvalds/linux/blob/v6.12/include/acpi/actbl1.h#L738-L818)
is not a reason to edit it. In particular, do not change
[OpenCore mapper options](https://github.com/acidanthera/OpenCorePkg/blob/1.0.6/Docs/Configuration.tex#L2498-L2525)
on a working machine to make this check pass.

Exit 0 requires the recorded firmware layout, no `dart=0`, an IOMapper,
the expected RP05 endpoint and subsystem, the tested BOOT0 and restored PCI
decode, and exactly one successful memory trial with integer status zero
beneath that device's aperture driver. Even that is evidence of a mapping
exercise only. It is neither a CUDA check nor permission to enable bus mastering.

### Offline driver checks

On the recorded Intel 24G720 build, run `bash scripts/build_gp106.sh mapper`
from the project directory (or use `identity` or `aperture`). Set `KEXT` to
the full printed path ending in `.kext`, not its enclosing build directory.

```sh
./orchard verify-gpu "$KEXT"
```

The [verifier](../tools/gp106_imports.py) checks the exact executable and
property list before and after querying `kmutil libraries`. It requires the
recorded boot collection hash, one declared provider at the recorded
version for each undefined symbol and the expected per-provider counts.
Using `nm` directly on the top-level collection under Xcode 16 returned no
symbols. The resolver found all 298 imports of the identity probe, 299 of
the aperture probe and 323 of the memory trial. The same checks run before
private staging or mapper review. They do not publish a profile, access
PCI, prove that the kext loads or provide CUDA. Use `./orchard gpu` for
the separate read-only status of the current boot.

### Manual mapper gate and boot review (2026-12-12)

The new [memory trial](../gpu/gp106/OrchardGP106MemoryTrial.cpp) waits after
attachment. This change is **not installed**. Attaching this child no longer
opens PCI or maps any pages. Its existing aperture provider would still need
to perform its independent, earlier identity read. No change to that probe,
the USB, boot order or the working Intel display.

Build with `bash scripts/build_gp106.sh mapper`. Keep the printed build
directory as `BUILD`. The [local request tool](../gpu/gp106/request_memory.m)
is read-only without arguments. On the camera boot it matched the exact
DMAR checksum and SHA-256, then refused the request path (77). Verify the
display, independent connectivity, AC, attached base and recovery first.
**Do not try to activate this from the camera or devices profile.**

In a future independently qualified, attended mapper trial, the helper
requires 24G720, no `dart=` override, AC, IOMapper, the recorded DMAR and
exactly one waiting service. Its only active mode is an explicit local
administrator `--map-and-release` request. The driver independently requires
the exact OS, two opt-in markers, restored aperture, BOOT0 `0x136000a1`,
PCI identity, D0 and a dedicated device mapper. It consumes at most one
attempt per instance, even after failure. Check quiescence before and after
the mapping and again after close. No user-supplied address, image, kernel
or data buffers. Stop on any discrepancy. The read-only audit must report
`training-memory-prepared-and-released` with status zero. Never infer a
running GPU from a clean map/unmap.

Both builds produced identical x86_64 kext bytes. All 323 imports resolved
on this Mac against declared providers. Host fixtures exercised the launch
layout, 24 training steps, 768 expected values, cleanup, one-shot gate and
intermediate PCI state changes. These are **not** GPU results.

**Why the old GPU USB entries don't qualify:** both the plist quirk and
persisted `dart=0` disable remapping. OpenCore's variable Add operation does
not normally replace existing values. Do not delete boot arguments, change
normal NVRAM, disable protections or remove the Intel display reservation.
The [offline review](../tools/review_gpu_mapper.py) instead constructs a
temporary candidate for the [in-memory variable driver](https://github.com/acidanthera/OpenCorePkg/blob/79ea932f19509df9ebde7c5612b8919a57695897/Docs/Configuration.tex)
from the [matching modified release](https://github.com/wjz304/OpenCore_Patch_Build/releases/tag/1.0.6_79ea932f).
It requires the original private backup, the existing private aperture
profile, and the reviewed build, not an arbitrary EFI.

```sh
python3 tools/review_gpu_mapper.py "$MOD_ARCHIVE" "$BUILD"
```

Only the candidate omits `dart=0`, enables mapper initialization, sets
the variable and runtime drivers to load early in that order, disables
flash writes for additions and hides Reset NVRAM. It now leaves the
legacy import allowlist **empty**. No import file, logout hook,
variable deletion, ACPI change or USB entry is created. The stock
validator reproduced the three pre-existing findings. No new findings
does **not** establish that the panel and network survive VT-d or that
the real firmware behaves like the virtual test. The temporary candidate is
discarded even on failure. See [boot provenance](SETUP-CHECKPOINT.md#boot-validation-findings).

### Two-step GPU qualification

**Optional compute.cfg trial.** The [first hardware attempt](#first-compute-boot)
stopped before BOOT0. [Physical-v2 passed both checks](#physical-v2-on-the-surface) on a fresh boot. Do not select
`gpu.cfg`, `aperture.cfg` or a combined camera/radio profile to run
it. This is a compute prerequisite, not a display driver or a CUDA runtime.

The [manual driver](../gpu/gp106/OrchardGP106Qualification.cpp) replaces
the automatic identity probe and its memory child in this separate profile.
The sole new service attaches to the recorded GP106 with two explicit
trial markers and rejects the legacy markers. It checks the recorded
kernel and sets waiting states at attachment. It does not open PCI, read
BAR0 or prepare training memory during startup. Changing PCI visibility
or VT-d can still affect the Intel panel and network before login.

On the recorded build with the existing pinned private inputs:

```sh
bash scripts/build_gp106.sh qualification
# BUILD is the directory containing OrchardGP106Qualification.kext.
./orchard verify-gpu "$BUILD/OrchardGP106Qualification.kext"
python3 tools/review_gpu_mapper.py --manual "$MOD_ARCHIVE" "$BUILD"
"$BUILD/request-qualification"
./orchard gpu
```

The last two checks are read-only; exit 77 is expected outside the trial.
The [helper](../gpu/gp106/request_qualification.m) checks the exact DMAR,
OS, mapper, AC, active Intel panel and en1 route. These are prerequisites,
not confirmation that the user can see the panel or recover a hung Mac.
No active request is part of the build, review or post-boot check.

Only after an independently verified recovery boot and an attended boot
with saved work could a local administrator request `--identify`. This
requires a terminal. The [one-shot gate](../gpu/gp106/Qualification.hpp)
requires initial D0, bus mastering and memory decode off, the exact
BOOT0 value, confirmed restoration and identical PCI state after close.
Inspect the result, physical screen and independent link again before a
separate `--map-and-release` request. The mapper must belong to this
device and the PCI state must still match. A failed or ambiguous attempt
must not be retried. No device address, user buffer, firmware, GPU command
or launch option is accepted.

Two clean builds matched; the driver resolved 323 imports. The older
aperture and mapper builds still match their previous hashes. The host
tests checked 65,536 command states, 32 different single-bit changes to
BOOT0, incomplete cleanup, concurrent requests and malformed registry
reports. The temporary copy matched 383 files, kept the five-second
picker and had no additional stock validator findings. The original
findings remain. The helper declined the running non-mapper boot before
any request. No physical mapper boot, NVIDIA DMA, GPU execution or
training is demonstrated by these results.

#### Optional compute entry (2026-12-15)

On the original 24G720 checkout only, a new qualification build matched
the reviewed 323 imports. The [explicit stager](../tools/stage_compute.py)
reconstructs the 383-file payload and requires the exact original three
stock validator findings and the separately validated stock projections.
The Kingston readback matched inventory SHA-256
`0ed0ad04f2226eae0f0c674aa930cc195b94acd7db64fa6c7de5be50a0da0956`.
The recovery helpers, earlier SB2 profiles and shortcuts were preserved.
The USB default and internal EFI were not modified. No variable reset.
The in-memory boot policy passed all seven virtual GRUB cases again with
the exact `compute.cfg` shortcut and `SB2/compute` path. The VM has no GPU
or macOS guest. This is **not** evidence of a successful physical boot.

```sh
python3 tools/stage_compute.py prepare "$MOD_ARCHIVE" "$BUILD"
# Only on the recorded Kingston with the original entry already present:
python3 tools/stage_compute.py upgrade
# Recheck the exact version on disk without changing it:
python3 tools/stage_compute.py check
# Recovery only: restore the previous executable, not for another probe.
# python3 tools/stage_compute.py rollback
```

Only use this entry **on site**, with the base attached, saved work,
charger, independent USB network and a tested recovery path. Graphics
and USB availability on a later mapper boot are not guaranteed. There
is no camera or wireless trial here. On this Kingston use GRUB's command
line and `configfile /compute.cfg`, then macOS. Do not set a default.
If unavailable, start the ordinary internal boot without the Kingston.
At login run `./orchard check-compute-boot` as the desktop user **before**
either manual step. This checks the waiting state, driver UUID, matching
device identities at login and now, Intel display driver, independent
route, AC and mapper prerequisites. It cannot verify the physical panel
or the per-device mapping. On a refusal stop. No automatic probe,
recovery retry or training launch. This command intentionally stops
matching after a probe. Use `./orchard gpu` for subsequent observations.

#### First compute boot

On 2026-12-15 the owner confirmed a visible panel on the original
compute boot. The login and current PCI identities matched: GP106 A1,
8 GT/s x4 link, 16/256/32 MiB windows, firmware DMAR as recorded, one
system mapper, Intel display and en1 active on AC. This is the first
physical result for **this** mapper profile. The single attended
identity request reported `BAR0-not-confirmed`. Initial D0 and PCI
command zero were recorded. No decode enable was issued, no restoration
was necessary, and there was no BOOT0 reading. The memory gate stayed
blocked. Do not try a second request or infer a training result.

After that attempt, the cached GTX node showed an AppleVTDDeviceMapper
parent. This is evidence of mapper selection, not a tested DMA mapping.
The [controller open path](https://github.com/apple-oss-distributions/IOPCIFamily/blob/IOPCIFamily-681.140.3/IOPCIDevice.cpp#L1919-L1940)
copies the driver's mapper request before obtaining resources; the
[VT-d implementation](https://github.com/apple-oss-distributions/IOPCIFamily/blob/IOPCIFamily-681.140.3/AppleVTD.cpp#L618-L703)
selects a mapper for the DMA originator. Do not infer the mapper a
different driver will receive from an unopened PCI node.

The auxiliary legacy `OrchardCamera` service was present, with no clients.
There was no `OrchardFrontVideo` driver, Marvell controller or peer port.
The compute preflight vetoes an active client of either camera driver.
This does not change the stricter daily camera requirement that the
legacy kext be absent.

The cached descriptor and assigned addresses agreed; the first build
could not distinguish a descriptor mismatch from a mapping failure.
Apple's [PCI bridge](https://github.com/apple-oss-distributions/IOPCIFamily/blob/IOPCIFamily-681.140.3/IOPCIBridge.cpp#L3843-L3852)
normally supplies an unmapped physical descriptor. XNU's [default
accessor](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IOMemoryDescriptor.cpp#L6208-L6211)
and [mapped walk](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IOMemoryDescriptor.cpp#L3138-L3170)
are reasons to specify the address space, not proof of the cause on
this kernel. A [unique physical subrange](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IOMemoryDescriptor.cpp#L5941-L5957)
is different from an address returned for device DMA.

[Physical-v2](../gpu/gp106/PhysicalCard.hpp) checks the exact physical
segment of both the original 16 MiB descriptor and the first 4 KiB
page, using `kIOMemoryMapperNone` **only for the BAR address comparison**.
The system mapper stays enabled. The page must be read-only, uncached,
aligned and in the kernel task. Ownership and the BAR are rechecked
before decode, and unmapping must succeed before advancing. A bounded
`OrchardBAR0Check` label indicates which check failed; there is no
fallback address or command path. The offline fixture exercised 173
refusals. The revised kext has 322 reviewed imports and SHA-256
`be226c58a2e1c55c8c4248f92514a8d19a84deb9ac1d7f070cb4ca4923e54481`.
The original copy remains available for rollback only.

The Kingston upgrade and a separate readback on 2026-12-15 matched
all 383 files (inventory SHA-256
`2edf65a8327588f461a57c48299a3c153d69664e623446d6f68fc470635ffa51`).
Only the qualification executable changed. The shortcut, other 382
files and normal-boot recovery kit were verified. Both directions were
rehearsed on private copies. This file check preceded the live test.

#### Physical-v2 on the Surface

**2026-12-15, macOS 24G720, separate Kingston compute boot.** The
read-only preflight initially returned 77 while the login observer was
still starting. Once the existing observer finished, the PCI identities
matched its same-boot snapshot. No replacement snapshot was created.
Driver UUID `039C3028-A99D-30C1-9FCC-F01C52F38D48`, recorded DMAR,
no dart override, Intel display, en1, AC and idle camera clients passed.
The owner confirmed that the physical desktop was visible.

1. The single identity request returned `physical-confirmed` and
   `GP106-identified`, BOOT0 `0x136000a1`, initial D0 and command
   zero. Decode enable and restore were both reported true. The
   owner confirmed a stable screen afterward. The independent route
   and login identities still matched.
2. The separate memory request returned
   `training-memory-prepared-and-released`, status zero. A subsequent
   read-only helper check and `./orchard gpu` agreed. The latter
   returned zero. Do not call either action again on this boot.

This proves that the physical adapter was identified and the test
image passed the host-side mapping, comparison and release checks.
It does **not** demonstrate a GPU read of that memory, VRAM allocation,
working firmware, a submitted kernel, CUDA, or sustained display
stability. The two actions are exhausted. The normal station and
camera drivers remain separate from this experiment.
Only use the matching helper built with the physical-v2 policy. A prior
helper may accept stale evidence from the previous build.

#### Three-stage capacity experiment

**Private build only.** The Kingston remains on physical-v2. No size
register has been measured on this Surface. Do not substitute a helper
or try the new action against an earlier driver. This experiment needs a
fresh, attended compute boot; it cannot continue an old qualification.

The [one-shot gate](../gpu/gp106/CapacityTrial.hpp) binds the successful
memory release to the original PCI state, endpoint and device-mapper
registry IDs and power generation. It does not retain a borrowed mapper
pointer. The [separate owner](../gpu/gp106/CapacitySession.hpp) reopens
that device, checks the bindings and physical BAR, enables only memory
decode and uses the [read-only sequence](#read-only-capacity-experiment).
It must restore PCI state, close and recheck ownership before publishing
a result. Power callbacks can veto the request but cannot guarantee that
an impending transition has been observed: [registration can be
asynchronous](https://github.com/apple-oss-distributions/xnu/blob/43a90889846e00bfb5cf1d255cdc0a701a1e05a4/iokit/Kernel/IOServicePM.cpp#L1276-L1307).
Do not detach, sleep or change power sources during the trial.

The size-only build omits the GR topology and allocation routines. On
[GP106](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2098-L2107),
the [GP102 size decoder](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/fb/gp102.c#L41-L52)
allows a one-sixteenth reduction. For this 6 GiB board accept exactly
6144 MiB nominal and 6144 or 5760 MiB addressable. Neither number is a
free-memory measurement. No bus mastering, GPU firmware, framebuffer
allocation or command submission is part of this test.

Reproduce only with the original 24G720 inputs. Use the printed build
directory as `BUILD` and the previously verified Mod archive as
`MOD_ARCHIVE`. These steps do not modify boot media:

```sh
bash scripts/build_gp106.sh capacity
./orchard verify-gpu --capacity "$BUILD/OrchardGP106Qualification.kext"
python3 tools/stage_compute.py prepare --capacity "$MOD_ARCHIVE" "$BUILD"
```

Two clean builds produced identical executables and identical helpers.
Pinned driver UUID `63461224-0746-34F0-ACD2-A3A146BF0D81`, 321 resolved
imports. [The verifier](../tools/gp106_imports.py) pins the executable
and plist; [the profile review](../tools/review_gpu_mapper.py) also
checks the matching helper. All 383 files matched after both directions
of a private-copy transition and after an injected post-swap flush
failure. OpenCore still has the same three baseline findings.

For a later **on-site** test, first verify recovery, AC, independent en1,
visible panel, attached base, saved work and distinct mounts for the
Kingston and internal recovery volume. `python3 tools/stage_compute.py
check --capacity` checks either side of this pair. Only the explicit
`upgrade --capacity` or `rollback --capacity` subcommands replace the
one qualification executable on the verified stick. No direct transition
from the retired driver. The shortcut remains `configfile /compute.cfg`.

After sign-in, wait for the login observer. Use
`./orchard check-compute-boot --capacity`, `./orchard thermal` and the
matching `"$BUILD/request-qualification"` without arguments first.
A local administrator can then request one stage at a time in an
attended terminal: `--identify`, then `--map-and-release`, then
`--measure-capacity`. Between stages check the unprivileged helper,
physical panel, AC, thermal status, independent route and camera
inactivity. Stop on any uncertainty; do not chain, retry or automate.
`./orchard gpu` requires the same service, owner and consistent size on
both reads for this build. Exit 77 before the third stage is expected.

The separate [private radio mapper review](NATIVE-WIFI.md#isolated-radio-mapper-bundle)
uses a copy of this profile. It does not change the USB transition
above. Neither the capacity nor the mapper review runs automatically.

#### Firmware and engine inventory

The [combined manual trial](FUSION.md) uses this same inventory-v1
GPU binary with a different camera and radio policy. Its first check is
`./orchard check-fusion-boot`. The isolated commands below are for
`pair.cfg` only. Neither profile submits a compute job.

**Staged on the Kingston as `pair.cfg`, not booted.** This alternative third stage checks
whether power-on initialization is still needed before trying the size
register. The Surface's earlier BOOT0 and DMA mapping results do not
answer this question. The internal EFI and original `compute.cfg` have
not been changed to this version. The separate
[paired profile](NATIVE-WIFI.md#paired-kingston-trial) passed a readback
of 385 files. No automatic hardware request is enabled.

Linux v6.12 selects [GM200 devinit and GK104 TOP for GP106](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/engine/device/base.c#L2177-L2206).
[GM200](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/gm200.c#L179-L191)
uses [the GF100 pre-initialization check](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/gf100.c#L91-L102).
It tests bit 1 of BAR0 offset `0x2240c`; this indication can be lost
across suspend. The [64 TOP entries](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/top/gk104.c#L32-L106)
at `0x22700` occupy the same 4 KiB page.

The [inventory probe](../gpu/gp106/InventoryProbe.inc) uses the same
exclusive receipt and temporary PCI memory-decode change as the
capacity experiment. The CPU mappings are uncached and read-only.
It checks the exact identity, physical BAR, generation, D0, PCI
command and device mapper between groups of reads. A changed marker,
all-ones read, mismatch between passes, failed cleanup or lost ownership
invalidates the result. A stable report is published only after
releasing the mappings, restoring PCI state and closing the provider.

| Result | Consequence |
|---|---|
| Initialization needed | Stop before reading TOP or mapping PFB. No firmware upload or reset. |
| Unknown table | The two reads agree but the [strict decoder](../gpu/gp106/EngineInventory.hpp) cannot identify unambiguous graphics and copy entries. No PFB mapping. |
| Complete | Report the copy-instance mask, which of those instances have unshared lists, and the two-read capacity result. No queue, engine, or video memory ownership follows. |

The engine decoder is shared with the [routing experiment](#engine-routing).
The inventory build does **not** map PFIFO or GR, infer a dedicated
queue, enable bus mastering or submit work. A set marker is not a
firmware health check. Even a complete result is not a CUDA test.

Rebuild and review on the recorded 24G720 machine only, with the inputs
described above. These commands do not mount, install or start a driver:

```sh
bash scripts/build_gp106.sh inventory
./orchard verify-gpu --inventory "$BUILD/OrchardGP106Qualification.kext"
python3 tools/stage_compute.py prepare --inventory "$MOD_ARCHIVE" "$BUILD"
```

Two fresh builds matched (driver UUID `0400A2A7-7F8F-3489-AABF-A7D53B5C4ABB`,
321 resolved imports, identical helpers). Rebuilding the two previous
variants reproduced both original drivers and helpers. The
[simulated hardware test](../tests/gp106_inventory.cpp) rejected 138
lost-owner states, 36 map faults, 67 changing words and 64 all-ones
table reads. The [session tests](../tests/gp106_capacity.cpp) exercised
84 refusals. All 383 files matched on the private profile after a
round trip and an injected sync failure. The three inherited validation
findings remain. None of these tests establish that a real BAR read is
safe during a platform power transition.

For the next **attended** inventory use `configfile /pair.cfg` from
Kingston GRUB. Do not select `compute.cfg` for this step: that shortcut
still loads physical-v2. Use the same recovery and on-site precautions
as above, with the inventory-v1 build and helper. Check the helper with
no arguments after `./orchard check-compute-boot --inventory`.
The first two requests are unchanged. Only after both succeed on that
same boot and the panel, AC, thermal and network checks pass again is
the single third action `--inspect-engines` applicable. Do not use
`--measure-capacity` or chain the actions. An incomplete inventory
or exit 77 means stop, not retry. Keep ordinary startup separate.

#### Engine domain readout

The separate `paths` target extends the board reader, not the installed
driver. It reuses the existing identity page to sample
[MC_ENABLE and MC_ENABLE_PBDMA](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_mc_gp106.h#L77-L231)
at offsets `0x200` and `0x204`. If the firmware marker is clear, neither
register is touched and the board layout check remains the only possible
GPU follow-up. A clear framebuffer enable skips TOP and PFB, even when
the firmware marker is set. Changes between observation groups, an
all-ones MC read or out-of-range queue bits invalidate the result.
No PFIFO, CE or GR register aperture is mapped.

For a released observation, [the summary](../gpu/gp106/EnginePaths.hpp)
contains these fields:

| Bits | Interpretation |
| --- | --- |
| 0-3 / 4-7 | Copy instances with a known TOP reset ID / the corresponding MC bit set |
| 8-11 | Instances with a PFIFO engine number below nine |
| 12-15 | PBDMA enable bits, not proof of queue ownership |
| 16-21 | XBAR, L2, PRIV, FIFO, framebuffer and hub enables, in that order |
| 22-23 | Graphics reset ID known / corresponding MC bit set |
| 24-31 | Format tag `0xa1` |

Do not derive an MC bit by shifting the instance number. A known
domain does not establish that it belongs exclusively to one engine.
No queue binding, route, usable video memory or CUDA execution follows
from all bits being set. The same-boot report is available through
`./orchard gpu` only after the matching release checks. See the
[combined private rehearsal](FUSION.md#engine-domain-rehearsal).

**Transport regression on 24G720.** IOKit's XML and binary
`IOCFUnserializeWithSize` both decoded a 32-bit `0xa1ffa444` as
`-0x5e005bbc`. A firmware version such as `0x86061234` has the same
problem. Both fields in the new reader use 64-bit OSNumber containers
while their accepted values remain limited to 32 bits. The
[Objective-C tests](../tests/gp106_report.m) pass the signed and
preserved forms through the installed framework and the helper parser.
This is a real serialization test, not a physical register read.

#### Retaining a direct mapper

On 24G720 on 2026-12-16, the original combined inventory driver passed
physical identity and PCI restoration, then returned
`no-device-specific-mapper`. Its memory status was still the initial
`kIOReturnNotReady` (low 32 bits `0xe00002d8`), not a return from a DMA
operation. [Selection failed before exercise](../gpu/gp106/MapperTrial.hpp).
No training buffer was mapped. A later registry observation showed an
AppleVTDDeviceMapper on the endpoint. It cannot say which object was
present during the open or whether the old check saw a nonzero ID.

Unlike physical-v2, the inventory variant requires a nonzero mapper
registry ID across independent requests. In [XNU](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IORegistryEntry.cpp#L1957-L1975)
joining a registry plane and appearing as another entry's property are
different things. A directly held mapper with no registration is a
hypothesis, not a diagnosis.

The separate `lease` build requires the power-aware policy and a new
PCI marker. [DomainLease](../fusion/DomainLease.hpp) retains one object
between requests, never a PCI open, CPU mapping or DMA buffer. Each open
and post-close check independently obtains the direct property and must
match the retained object, the initial ID (including zero), PCI endpoint,
system mapper and power generation. A different object with the same ID
fails. Loss of power, detach, failure and the final release retire the
extra reference. A missing property, unresolved handle, global mapper,
wrong class, inactive object or non-4-KiB page is not a substitute.
The report exposes only a fixed reason, never a pointer.

This change does not initialize the GPU, enable bus mastering, submit a
command, or make CUDA available. If the property disappears after close,
the next step stays blocked even if the initial map succeeded.

#### Power change during qualification

The private [power-aware reader](FUSION.md#power-aware-rehearsal) uses
the existing four operations, not a GPU power request. It does not
enable a clock, release reset, bind a runlist or submit a job. There
is no evidence that the previous panel blackout was a PCI power event.

An interested driver cannot treat successful registration as a D0
guarantee. [XNU queues registration](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOServicePM.cpp#L1268-L1308).
Keep all the existing PCI identity, D0, ownership and generation checks.
The earlier reader invalidated a counter on notifications but immediately
acknowledged them, even during an open identity mapping.

- [PowerDrain](../gpu/gp106/PowerDrain.hpp) admits one synchronous
  request at a time. The first notification permanently retires that
  instance, even if the provider comes back. It never requests wake.
- An idle notification returns immediately. An active will-change
  requests 500,000 microseconds to finish cleanup, per the
  [IOKit acknowledgement contract](https://developer.apple.com/documentation/kernel/ioservice/1810597-powerstatewillchangeto).
  No worker spins inside the callback. All notifications remove the shared
  board policy and the additional power-window property. A later request
  or a prior login snapshot cannot reauthorize the instance.
- Identity checks cancellation before opening, mapping, enabling PCI
  memory decode and reading BOOT0. A changed or absent device never
  qualifies for a restore write. The same D0 device with the exact
  command value still permits undoing the reader's own decode change.
  The memory reader checks the window before accepting its mapper and
  preparing the host image. The later readers also check the epoch.
- After the last release attempt the worker consumes at most one pending
  acknowledgement while retaining its parent. It checks elapsed time
  before sending, reserving half the interval for delivery. Expiry,
  a second notification, a failed acknowledgement and removal never
  count as success. [Acknowledgement is queued](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOServicePM.cpp#L1416-L1437);
  this does not guarantee scheduling latency or prevent physical detach.

The [host test](../tests/gp106_power.cpp) injects notifications at 11
points in the real identity sequence. It also covers four operations,
backwards time, expiry, duplicate callbacks, acknowledgement failure
and 256 racing entries/exits under ASan/UBSan and separately TSan.
Two clean builds matched. All 325 kernel dependencies resolved on
24G720; only `IOService::acknowledgePowerChange` was new. Largest
static controller frame: 296 bytes, unchanged. The older readers
retain their original fingerprints. None of these checks are a physical
power transition, a panel fix, a GPU computation or a safe-to-detach
indication.

#### If the card needs initialization

The first question is whether this specific card was initialized at
power-on. Do not attempt to answer that from a Windows driver name.
For GP106, [Linux v6.12 devinit](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/gm200.c#L82-L171)
looks up the DEVINIT program and the board's table and script ranges
in the video BIOS. The PRE_OS program is optional. These are separate
from the [graphics firmware bank](#gp106-relative-firmware-bank).

On this SB2 the installed Windows NVIDIA manifest lists the exact
`10de:1c20` / `1414:0024` combination. A read-only review found no
matching PCI option ROM in the ten large Surface Base 2 update resources
or SurfaceUEFI 394.651.768 and 394.779.768, including their two
[EDK II LZMA](https://github.com/tianocore/edk2/blob/master/MdeModulePkg/Include/Guid/LzmaDecompress.h)
volumes each. The raw PCIR strings in the firmware occurred in code,
not matching image headers. This only describes the reviewed packages;
it does **not** rule out an on-board ROM. No driver or updater was run,
and no Microsoft or NVIDIA image is included here.

The [GP106 reference reader](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L188-L224)
can change the shadow-ROM setting before and after its read. This is
not a passive PCI identity check. The [offline reader](../gpu/gp106/Vbios.cpp)
has no access to a GPU, raw disk or firmware service. It reports file
extents, not callable code. Use only a previously saved file from
the same card, outside the checkout or under the ignored `private/`.

```sh
bash scripts/build_gp106.sh vbios
python3 tools/check_gp106_vbios.py --reference "$NOUVEAU" --nvgpu "$NVGPU"
python3 tools/check_gp106_vbios.py --image "$SAVED_ROM"
python3 tools/check_gp106_vbios.py --image "$SAVED_ROM" \
  --reference-rom "$KNOWN_BOARD_ROM" --reference-sha256 "$APPROVED_SHA256"
```

The last command is an optional offline check, not a way to create an
approval. It requires a separate, independently obtained full image for
this board and its previously reviewed SHA-256 from a trusted source.
Do not copy the candidate or hash it to make the reference. Both files
must be stable, distinct regular files of exactly 576 KiB without hard
links, symlinks, added padding or prefixes. The checker compares every
byte, including bytes outside declared PCI images. It also requires a
primary at zero, a nonblank BIOS version, and valid direct placement
for DEVINIT and any listed PRE_OS. A match cannot prove the origin of
the files, identify the physical card, or tell how much PMU memory is
installed. No file, digest or approval is passed to the PPWR code.
Never use `--sequence` or `--port` with saved images.

- `NOUVEAU` is `drivers/gpu/drm/nouveau` in Linux v6.12. The
  [PCI chain](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/image.c#L30-L82)
  can override the size and final flag via NPDE. For logical addresses
  beyond the first image, use the [E0 extension](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c#L31-L46),
  never the intervening EFI image.
- `NVGPU` is `drivers/gpu/nvgpu` in [linux-nvgpu, revision 25bddffb](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L451-L644).
  Accept only the uncompressed, fixed 48-byte v1 format addressed to
  the PMU. The IMEM split, addressing and DEVINIT interface lookup must
  agree under both interpretations. A program for another target,
  overlapping records or an unknown format cannot supply a result.
- The [BIT header](https://download.nvidia.com/open-gpu-doc/BIOS-Information-Table/1/BIOS-Information-Table.html) and legacy image checksums
  detect some format errors, not tampering. The primary must identify
  NVIDIA device 1C20. Its PCIR fields do not prove the Microsoft subsystem
  or the identity of the physical card. Unsupported saved layouts exit
  77; matching layouts establish **neither** trust nor permission to POST.

The [checker](../tools/check_gp106_vbios.py) verifies the reference
source hashes and runs the two reference parsers **only** on synthetic
valid fixtures. All 576 combinations matched 34 Nouveau fields and 20
nvgpu fields; the [native tests](../tests/gp106_vbios.cpp) also rejected
10,321 invalid inputs, including every shorter prefix of a three-image
fixture. ASan, UBSan and a separate 24G720 kernel-header object build
passed. The optional saved file goes only through the bounded reader.
No SB2 firmware image, PMU start, display change or CUDA result was
obtained by these host tests.

#### GP106 initialization transcript

**Offline comparison only.** A successful identity read and a host DMA
mapping say nothing about PMU memory size, board initialization, VRAM
or CUDA execution. No hardware controller or EFI uses this path. Do
not run a second board initialization on an already initialized card.

The [transfer model](../gpu/gp106/Devinit.cpp) checks the five
[DEVINIT regions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L78-L134)
(boot, secure code, data, tables, scripts). PRE_OS is a separate
request, not implied by the existence of a second descriptor. If
requested it must fit before the first simulated reset. The virtual
entry goes to the recorder unchanged. A nonzero origin is legal, but
the direct tags must actually cover the entry in the boot section.
Neither a zero-based entry with unverified remapping nor a partial
source word qualifies.

The [GP106 PMU fields](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L403-L414)
count 256-byte blocks. [The block address](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L507-L530)
is narrower; cap each region at 64 KiB even if the reported capacity
is greater. Use the [Falcon tag and zero fill](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/flcn_gk20a.c#L343-L396)
for the full final instruction block. `--image` reports only minimum
block counts under this model, or that placement is unsupported. It
does not put the file through a recorder or infer actual HWCFG.

The [reference checker](../tools/check_gp106_vbios.py) above also
needs the matching `gp106/bios_gp106.c`, `gk20a/flcn_gk20a.c` and
the GP106 Falcon, PWR and TOP register headers, all pinned by hash.
It compiles the reference transfers and control routines with
[host stand-ins](../tests/gp106_vbios_nvgpu.c) for reset, registers,
bootstrap, time and PRE_OS wait. The latter is one synthetic poll, not
a measurement. The 576 fixtures matched all 225,468 normalized steps
and values, including instruction tags, padding, table order, entry
points and delayed completion. A halt alone does not establish DEVINIT:
the scratch marker must also appear. The model refuses stale initial
state, changed generation or capacity, and nonmonotonic samples. Both
elapsed time and a poll limit bound an incomplete wait. The final
halt acknowledgement must also arrive within the elapsed limit. PRE_OS
must preserve the inherited DEVINIT marker during launch and polling.

[Tests](../tests/gp106_devinit.inc) covered all 262,144 size field
pairs, 3,535 interruptions and six stalled waits. The register masks
and ordered writes are checkable offline. Reset effects, a trustworthy
SB2 ROM, controller access, physical completion, trained VRAM, and a
GPU-produced answer remain unverified.

#### Separate board layout reader (2026-12-16)

The physical-v2 identity and memory receipts are already consumed. On that
boot the registry did not expose an option ROM on the GPU. None of the
14 saved ACPI tables contained an `_ROM` method name. This limits the
[ACPI approach](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/shadowacpi.c#L98-L112);
it does not tell us whether the card was initialized. No board reader
ran on physical-v2. Do not issue another request on that boot.

On **2026-12-17** the [later PMU qualification](FUSION.md#extended-timed-menu)
passed identification, private mapping and release of twelve host pages.
Inventory required initialization. Its board step returned
`read-not-confirmed`, which does not distinguish access, invalid data
and cleanup. Neither a board image nor a clean release was confirmed.
Do not infer an enabled ROM or run the initialization sequence from this.

On the same stopped boot two read-only registry observations found
61 entries under RP05. Neither held a property of the expected 576 KiB
size or a ROM, VBIOS or firmware property name. This does not inspect
the contents of the physical ROM. No PCI transaction was requested.

```sh
scripts/build_gp106.sh board
./orchard verify-gpu --board "$BUILD/OrchardGP106Qualification.kext"
```

Use the printed build directory for `BUILD`. [The reader](../gpu/gp106/BoardWindow.inc)
is a conditional alternative for a later attended trial, not an update
to either automatic startup or `pair.cfg`. It requires a third device
marker and the exact `board-v1` helper. Only a distinct, successful
inventory on **that boot** with the initialization bit clear, no reported
engine or size data, all maps released and the original PCI state restored
can arm one separate `--inspect-board` request. A posted card, unknown
engine list, partial report or different owner stops the sequence.

The [GP106 reader](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L188-L224)
uses a [fixed 576 KiB window](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L44)
at BAR0 + 0x300000. Unlike that implementation, this one never changes
[XVE](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/xve/xve_gp106.c#L36-L46)
[ROM shadow control](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_xve_gp106.h#L57-L72).
Only the already-disabled value is accepted. This is **not** a no-risk
operation: the owner still temporarily enables PCI memory decode before
accessing the card. It does not enable bus mastering or change power state.

Three read-only guard pages and one read-only ROM page are live at most.
Two passes must agree byte for byte, including the preliminary header.
Ownership, generation, marker, shadow and identity checks bound each
group to 32 words. A two-second elapsed budget does not interrupt a
blocked PCI transaction. After unmapping the pages, the parser accepts
only a primary image at zero. The scratch image is cleared before freeing;
the only positive output is version, image count and PRE_OS presence,
after release. A shadow, missing signature or unrecognized layout is a
stop, not authorization to change a register or run firmware.

Two separate builds matched for the kext and helper. All 324 imports
resolved on 24G720. All four qualification builds matched their own
verification modes and failed the other twelve combinations. The previous
inventory binary and helper were byte-identical to the Kingston pair.
[Host tests](../tests/gp106_board.inc) changed every page in turn on
the second pass, lost the mapper, changed generation and exercised failed
unmaps and time bounds. The combined [session tests](../tests/gp106_capacity.cpp)
rejected 144 cases. No simulated result qualifies a ROM, VRAM or CUDA.

#### Bounded layout audit

On the [audit branch](FUSION.md#station-or-board-audit), a failed read
publishes four categories: step, first fault, transaction and cleanup.
For example, a changed word during comparison followed by a failed
unmap retains both errors. `./orchard gpu` checks the service identity
and two observations before showing these fixed labels. Even
`postconditions-observed` on a failed read is **not** a release. No
firmware bytes, offsets, PCI addresses or timestamps are in this record.
The older driver cannot supply this detail retroactively.

The audit still has a two-second deadline and visits all 144 pages in
order, twice. The original walk does 294,912 uncached ROM word reads
plus preliminary header reads. The new path needs the **image chain**,
not a complete ROM copy. At 16 KiB boundaries the [parser](../gpu/gp106/Vbios.cpp)
can prove a complete chain from byte zero. It must account for every
possible primary signature already seen, including one whose PCIR
pointer reaches beyond this boundary. The second pass compares every
byte of the selected prefix. For every subsequent 512-byte sector both
passes check its first and last words. Any additional primary signature
there is a stop. Unsampled bytes are never passed to the parser. If no
early boundary qualifies the original full-length comparison runs.

The [short fixture](../tests/gp106_board.inc) qualified 16 KiB, requiring
12,672 ROM word reads plus initial header reads and 1,726 ownership
checks instead of 10,406. The tests also cover a split PCIR, extra
signatures and changes on all 144 pages, including both edge words
in each sector of three tail pages. Interior padding is deliberately
not measured. This result is **not** a complete image comparison for
the isolated PPWR port, a hardware timing measurement, an explanation
for the earlier stop or permission to initialize the controller.

#### Separate ROM pass limits

On 24G720 the [Link](FUSION.md#retained-radio-handoff) audit reached
`rom-compare` but expired under the shared two-second deadline. Its
roughly 2.12 s command time includes user-space overhead; the driver
did not measure or publish a per-pass duration.

Only the opt-in [Pace](FUSION.md#timed-board-comparison) build defines
`ORCHARD_ROM_PASSES`. The first pass has two seconds, including setup.
After the final page is checked and unmapped, the last checked tick
starts one more two-second interval. Comparison, parsing, conditional
PMU sampling and final checks share this interval. Four seconds total
is a rejection threshold at check points, not a way to interrupt a
stuck PCI read. Neither pass can borrow unused time from the other.
An error still ends the boot's trial, even if cleanup succeeds.

`bash scripts/build_gp106.sh pace-window` exercised a three-second
synthetic walk and rejected delays during read, comparison and final
check. Two builds agreed on the executable, plist and request helper.
All 326 kernel imports matched. This is not a hardware timing result.

#### Initialization directory

The physical [Pace](FUSION.md#station-owner) read completed but did not
distinguish a malformed image chain from, for example, rejected PMU
placement. The Owner reader reports one fixed category on **released**
unrecognized layouts. No image bytes, offsets, or live addresses are
exported. Failed reads still report the audit fault and cannot hand off.

The Linux [nvdriver DEVINIT parser](https://github.com/nvdriver/nvdriver/blob/0ec167a0a3c1994945d9ed9160a5b19d26d23ac7/src/nvidia/src/gpu/vbios_devinit.rs#L337-L402)
looks up the application by ID and distinguishes a boot status slot.
This is a comparison with a GV100-oriented reader, not evidence that
the Surface uses its layout. The independent [read-only parser](../gpu/gp106/Vbios.cpp)
now also handles a two-entry table with status ID 3 then DEVINIT ID 1.
The status word must be aligned, inside data and outside the directory
and DEVINIT record. Both logical ROM pointers must resolve to the
independently checked BIT extents. Zero DMEM origin, image checksums,
device identity, descriptor and placement checks remain in force.
Only the Owner survey uses the extension, not the firmware execution
path. Three synthetic layouts with different EFI gaps passed and 42
malformed variants were rejected. The first physical run stopped
earlier, during the [image comparison](#full-window-comparison).

#### Full window comparison

The [Owner boot](FUSION.md#mirror) returned `duplicate-image` before
BIT or DEVINIT parsing. It could be two primary candidates or a
second E0 extension. This is not evidence that either one is usable.

The opt-in Mirror reader compares every word of the fixed 576 KiB
aperture twice, including unused sectors. It keeps the same map count,
page protections, deadlines, release checks and scratch wipe. Only for
that full input, try 64, 128, 256 and 512 KiB periods in ascending order.
Require a repeated header, exact equality for **every** byte after the
first period (including a partial final copy), and no sector signature
whose PCIR would cross that boundary. The single retained span must pass
the original device, length, checksum, BIT and placement checks. No
pointer can borrow data from a repeated copy. Conflicting primary and
extension records now have separate refusal categories.

The [host tests](../tests/gp106_board.inc) covered the four periods,
divergent copies, bad checksums in every copy, a changed interior word
on pass two, all 144 changed pages and 10,406 ownership checks. These
are synthetic inputs. The actual reason for the duplicate remains
unknown. This reader does not execute any firmware or enable CUDA.

#### Shared EFI image

On [Mirror](FUSION.md#span), the fully compared window reached
`pci-identity` instead of `duplicate-image`. That single status did
not distinguish an ID from a class mismatch or identify which image
failed. The board was released, not initialized.

[Span](../gpu/gp106/Vbios.cpp) keeps the exact 10de:1c20 display-class
requirement for the primary and E0 images. It adds distinct refusal
categories for primary, EFI, extension and other auxiliary records.
For **only** a skipped type-3 EFI driver, recognize an explicit PCI 3.0
device list containing 1c20. Require NVIDIA, PCIR, an x86-64 EFI envelope,
bounded payload, a terminated list before the payload and exactly one
matching ID. A wholly unspecified EFI class is permitted only with that
envelope and a matching direct ID or valid list. Do not follow a list into
NPDE, payload, a later image or the next bank. No EFI code is executed
or used to resolve DEVINIT addresses.

References: [EDK II PCI 3.0 structure](https://github.com/tianocore/edk2/blob/master/MdePkg/Include/IndustryStandard/Pci30.h#L121-L138),
[EFI ROM construction](https://github.com/tianocore/edk2/blob/master/BaseTools/Source/C/EfiRom/EfiRom.c#L626-L733)
and [Nouveau PCIR reader](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/subdev/bios/pcir.c#L30-L65).
The [tests](../tests/gp106_board.inc) include a shared driver, truncated,
duplicate and absent IDs, wrong classes and foreign images. The Surface
has not confirmed that this is its image format. Parsing metadata does
not establish firmware trust, initialize VRAM or provide CUDA.

#### One board comparison

**Physical One T, 2026-12-20.** The four one-shot helper round trips
were 176, 185, 185 and 2,845 ms including process startup. GP106 A1
matched, the private mapper released 12 host pages, the firmware marker
was clear, and the board reader restored PCI state. The actual NVIDIA
NPDS E0 record reports product `1c00`, not the PCI endpoint's `1c20`.
BIT i's product word was zero. The historical BIOS version matched,
but the trailer also differed. The table and script tails were two and
one bytes respectively. The diagnostic estimate was 63 instruction
blocks and 89 data blocks with the PMU occupied. This is not a grant
to run devinit. Result 77, `unrecognized-and-released`. Do not repeat
or treat a matching product family as an approved image. No GPU
execution, CUDA or NVML.

**Physical Dock, 2026-12-20.** Identification, host memory, engine
inventory and the two board passes took 122, 183, 185 and 2,789 ms
respectively on this boot. PCI state restored. The A1 identification
and 12 released **host** pages do not measure VRAM. The cold marker
was clear. Like Bridge, the primary version matched the historical
label but the E0 and terminal trailer had different product IDs.
The reader returned 77, `unrecognized-and-released`, not a layout.
No PMU capacity estimate was returned. Do not repeat these requests.

**One, diagnostic build only.** For this exact 0x1b909c signature
the [reader](../gpu/gp106/BoardFootprint.hpp) distinguishes layout,
entry-point, dword-alignment, overlap and capacity problems. It models
rounding of data, tables and scripts separately from instruction
alignment. Compare NVIDIA's [GP106 upload loop](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L49-L70).
This never adds padding to a physical image or copies code to the PMU.
If no layout can be compared, the sizing result may supply reset,
busy or independent IMEM/DMEM geometry instead. Do not add a memory
estimate to such a result. The optional BIT i v2 product word at
offset 0x17 is [an independent comparison](https://github.com/envytools/envytools/blob/master/nvbios/info.c#L46-L57),
not a PCI substitute or a board authorization.

After a matching pair of full reads and BAR release the reader can
fingerprint all 576 KiB locally. It does not export the ROM. A fresh
login and the exact released One driver set are mandatory. If a
separate full reference with an independently reviewed digest exists:

```sh
python3 -B tools/compare_board.py --reference-rom "$KNOWN_BOARD_ROM" --reference-sha256 "$APPROVED_SHA256"
```

This compares the reference to the same registry snapshot used for
the live driver checks. It neither requests another read nor prints
the fingerprint. The saved `./orchard results` report contains only
the categorical comparison, geometry and placement metadata. No
approved physical reference was available for this Surface. A digest
match is not approval for initialization. No DEVINIT, engine start,
CUDA workload or NVML implementation is installed.

**Separate bank hypothesis.** If a different, independently reviewed
source contains exactly one 512 KiB GP106 expansion ROM, test whether
the full aperture is that bank followed by the same first 64 KiB:

```sh
python3 -B tools/compare_board.py --reference-bank "$BANK_ROM" --reference-sha256 "$INDEPENDENT_BANK_SHA256"
```

The pin covers 512 KiB. The live comparison covers all 576 KiB. A
zero-padded tail, a change in the last byte, a missing primary header or
an ambiguous smaller bank fails. This tests one possible explanation of
the historical expansion resource size and supports no inference about
the source of an unverified file. It never constructs or saves a larger
ROM. The ordinary full-reference and initialization policies are unchanged.

Host verification included 144 changed pages, 576 synthetic layouts,
10,321 refusals, 262,144 PMU size pairs, partial words, changed last
byte and release failures. The duplicate build kept all 326 previous
imports and added only the three libkern SHA-256 functions.

#### Reviewed expansion banks

The separate [cold-bank reader](../gpu/gp106/BankAgreement.inc) compares
two address conventions. [Nouveau](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c#L159-L170)
uses the first E0 after the primary. [NVIDIA's reader](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L579-L665)
tries a direct directory or descriptor before applying the public EFI
image length. Reject an ambiguous first attempt. Require both readers
to agree on the data locations, the primary PCIR to identify 10de:1c20
and the E0 chain and zero-product trailer to match the independent review.
The two upstream readers run on generated inputs only.

To check a **separately reviewed** file without starting a GPU or
querying a live boot, supply its digest, E0 product and count of E0
images. Use `--reference-rom` for 576 KiB or `--reference-bank` for
512 KiB. In the latter case only, the host layout test models the extra
64 KiB in process memory. It writes no firmware file.

```sh
python3 -B tools/compare_board.py --reference-bank "$BANK_ROM" --reference-sha256 "$INDEPENDENT_BANK_SHA256" --offline-layout "$E0_PRODUCT" "$E0_COUNT"
python3 -B tools/check_gp106_vbios.py --reference "$NOUVEAU" --nvgpu "$NVGPU" --port --dmem-words
bash scripts/build_gp106.sh cold-bank
bash scripts/build_gp106.sh cold-bank-tsan
python3 -B tools/gp106_imports.py cold-bank "$BUILD/ColdBank.o"
```

On 24G720, both reviewed sizes produced the same placement for the
generated case. The full directory walks agreed on 384 fixtures; 1,152
address conflicts, 28 bad structures and five aperture lengths were
refused. The synthetic host catalog accepted one fixture. Corrupting
any of its 144 pages stopped replay before reset. ASan/UBSan and TSan
each ran four combined host jobs and 132 interruptions. Both resulting
kernel objects were identical and the 34 boot imports matched.

The [linked kernel catalog](../gpu/gp106/BankCatalog.cpp) is deliberately
empty. A separate check linked that exact catalog and rejected the same
fixture. No user input or hardware reading enrolls a board. An approved
independent image and hardware validation are still needed. No PMU
program ran on the Surface. The One boot driver rebuilt byte-for-byte
against the Kingston and retains its read-only verdict.

#### Partial PMU data words

`cold-data` is an uninstalled variant of [the combined job](#one-build-for-initialization-and-copy).
Only the final **data** word may be short. Reserve the rounded end of
each transfer at the destination; read exactly the declared bytes in
the last word and zero the remaining high bytes. No instruction,
capacity, non-overlap, ROM identity or command ownership check is
relaxed. The One boot driver still measures placement only.

This keeps the word count of NVIDIA's
[GP106 port loop](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L49-L70)
without reading a neighboring field. Compare the independently
[zeroed staging area and bounded copies](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L500-L597)
in nvdriver. That driver's [verified cold boards](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L46-L68)
do not include 10de:1c20. Neither the reference nor this check
validates a physical Surface ROM.

That distinction still matters in the [upstream cold-start device
list](https://github.com/nvdriver/nvdriver/blob/master/src/nvidia/src/gpu/vbios_devinit.rs#L43-L63)
reviewed December 21. Selecting the GP106 family is not the same as
verifying the Surface's mobile `10de:1c20`. The [upstream test
matrix](https://github.com/nvdriver/nvdriver/blob/master/README.md)
also distinguishes getting a management report on a desktop `1c02`
from creating a working CUDA context. Neither is a result on this Mac.

**December 29 cross-check, nvdriver v0.5.0.** The
[revised device table](https://github.com/nvdriver/nvdriver/blob/be3dcf1c6bfbb255380645ac77970b9ecee02262/src/nvidia/src/gpu/vbios_devinit.rs#L57-L71)
includes Tesla P40 but still has no verified mobile 1c20 cold start.
The [Dell mobile report](https://github.com/nvdriver/nvdriver/blob/be3dcf1c6bfbb255380645ac77970b9ecee02262/docs/FIELD-REPORT-gtx-1060-mobile-gp106m.md#L57-L66)
measures an earlier Linux master: device enumeration succeeded but
retaining the primary CUDA context returned 999. The [separate branch](https://github.com/nvdriver/nvdriver/blob/be3dcf1c6bfbb255380645ac77970b9ecee02262/docs/FIELD-REPORT-gtx-1060-mobile-gp106m.md#L100-L116)
reports compute with additional signed controller and graphics firmware
bring-up. It is not the same board, firmware state, branch or OS. Do
not turn the Surface's PCI identity, a halt flag, a capacity check or
a management query into a passing CUDA result.

```sh
python3 -B tools/check_gp106_vbios.py --nvgpu "$NVGPU" --port --dmem-words
bash scripts/build_gp106.sh cold-data
bash scripts/build_gp106.sh cold-data-tsan
python3 -B tools/gp106_imports.py cold-data "$BUILD/ColdData.o"
```

Use the pinned nvgpu directory above and the build directory printed
by the script. On 24G720, [512 layouts](../tests/gp106_dmem.inc)
with and without an EFI gap covered all final byte counts for init,
tables, scripts and pre-OS data. Unclaimed bytes were deliberately
nonzero; complete traces matched nvgpu given a separate zero-padded
input. All 1,536 interrupted short writes stopped at that operation.
Both sanitizer builds completed four combined host jobs and 132
interruptions, and emitted identical relocatable objects. All 31
imports resolved. No hardware operations or GPU computation.

#### Bridge extension review

**Physical Bridge, 24G720, 2026-12-19.** First category `0x9c`,
`OrchardExtensionReview=0x1b90`, reason `extension-version-match`.
The first discrepancy after the E0 bank is a terminal NVIDIA NPDS
trailer (type `0x70`, device and class zero), not a second data bank.
The BIT version matched `0x86066200`, OEM 1. The board was rejected
and released; no firmware or workload was submitted.

`bash scripts/build_gp106.sh trailer-window` builds a host fixture
and kernel objects only. For that exact signature and a complete
aperture, the new diagnostic calculates the minimum DEVINIT and optional
PRE_OS instruction/data sizes in 256-byte blocks. The board path scrubs
the ROM copy before comparing those sizes with the PMU limits. The
diagnostic returns no usable layout and leaves the board unrecognized.
The [Dock profile](FUSION.md#dock) includes this diagnostic in the
optional driver. Only the observed `0x1b909c` signature qualifies for
the three separate trailer fields. A zero combined value means no
PRE_OS estimate. The [observer](../tools/fusion_state.py) checks the
block counts and power word without assigning an accepted layout or
normal PMU result. The real PMU comparison, GPU
initialization and command completion are still untested.

Physical Step reached `extension-chain`. This disproves the assumption
that every later E0 or trailer satisfies the same identity rule as the
first mismatched NPDS bank. It does not locate the conflicting field.

On the Bridge diagnostic path the first E0 still supplies the only logical
extension. Additional bounded E0 and trailer headers cannot supply data or
authorize execution. For the first conflict, `OrchardExtensionReview`
packs the later header category in bits 0-7, trailer flag in bit 8,
different device number in bit 9 and nonzero low class bytes in bit 10.
Bits 11 and 12 indicate whether the BIT version was read and whether the
word and OEM matched the historical reference. The normal layout reason
is retained separately, including later table or placement failures.
The evidence only exists on a rejected layout. No firmware bytes,
addresses or untrusted layout leave the kernel. The strict reader
continues to reject the first mismatch.

#### Step extension chain

**Physical Proof, 24G720, 2026-12-19.** The GP106 returned the expected
identity, but the engine initialization marker was clear. After release
the reader reported `0x9c` (NPDS, NVIDIA, other device, zero class) and
then `extension-device`. This indicates another E0 mismatch, not that
the two device numbers are equal. Neither image was executed.

[Step](FUSION.md#step) compares subsequent extension IDs within the
existing bounded reader only on this diagnostic path. Following
[Nouveau's addressing rule](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c#L162-L170)
only the first E0 supplies logical data; later banks cannot extend a
pointer's range. A conflicting record reports `extension-chain`. An
NPDS type-70 trailer with zero IDs and class can terminate the chain.
If the layout parses and the version and OEM match the historical
86.06.62.00.01, the reason is `extension-version-match`. This is still
a refusal. No layout is returned, no PMU startup is authorized, and the
strict parser still stops at the original mismatch.

#### Untrusted extension evidence

On [Span](FUSION.md#proof) the physical board reader returned
`extension-device`, not an EFI-list failure. This narrows the failure
to the type-E0 record's vendor/device pair after primary checksum and
identity validation. It does not tell which field differed.
Nouveau uses [E0 to extend the primary data](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c#L31-L46).
That is not authority to execute an unidentified image.

Proof uses the same two hardware passes. Only after release, in the
already compared scratch window with a primary at offset zero, the
reader can follow the first mismatched E0 for structural diagnostics.
It never exports a layout from this path, even if all BIT, initialization
and Falcon records parse. `extension-unverified` means no further
structural refusal. A different reason identifies a downstream check.
The ordinary parser without an evidence sink still rejects the mismatch
immediately. Neither path promotes an untrusted board to PMU sampling.

`OrchardExtensionKind` contains four two-bit categories, high to low:
signature (1 PCIR, 2 NPDS, 3 RGIS), vendor and device (0 zero, 1 expected,
2 all ones, 3 other), class (0 zero, 1 display, 2 other). The login and
trial checks reject unexpected evidence or evidence on an accepted board.
No bytes, addresses or firmware image are retained. The board fixtures
exercise all three signatures, alternate IDs, a missing BIT and a bad
primary. These are parser tests, not NVIDIA computation.

**Offline replay.** Run `python3 -B tools/check_gp106_vbios.py --proof`
to compare strict and diagnostic decisions on 144 generated E0 cases.
Only the three matching signature variants supplied layouts; 141 mismatches
remained rejected. Add `--image "$SAVED_ROM"` for a previously saved
private regular file. Both decisions use the same unmodified input.
An unsupported layout still returns 77. Replay is separate from
reference matching and PMU tests. No actual Surface board image was
available on the stopped Span boot, and the saved result categories
cannot reconstruct one.

#### Narrow PCI access for identification and inventory

The installed audit driver still calls the IOPCI memory-enable helper.
In Apple's published [IOPCIDevice](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1243-L1271)
that helper reads and rewrites a full configuration dword, including
the adjacent Status register. This can acknowledge latched error bits.
It does **not** explain the previous board failure or physical blackouts.

The separate [word review](../gpu/gp106/WordDecode.hpp) compiles the
actual identification, inventory and board service with a different
PCI accessor. No kext, personality or boot shortcut for this build.
Both the idle command and the command at the write must match exactly.
Permit only memory decoding: 0 to 2 or 0x400 to 0x402 and the matching
return. Leave [the other command bits](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L38-L67)
unchanged, including bus mastering, I/O space and the original interrupt mask.
The driver requests a 16-bit store at offset 4, never a Status write.
Reject an unexpected command or an error at entry. After a store, require
a matching command, clear status and the same open. An ambiguous enable
cannot reach a BAR read. A newly latched error can still allow undo of
our decode bit but cannot qualify the transaction as successful.

A deferred will-change can allow **cleanup only**, in the first half
of the notification interval. Recheck the notification after sampling
the clock. A repeated notification, expired or reversed clock, lost
provider or changed power state cannot grant a new operation. Keep all
the earlier release checks. Never repeat an uncertain store.

```sh
bash scripts/build_gp106.sh audit-word
python3 -B tools/gp106_imports.py audit-word "$BUILD/WordReview.o"
```

Use the directory printed by the build. The [test](../tests/gp106_word.cpp)
checks 655,360 combinations across three sweeps of the idle, live Command
and Status words. Four lost writes, four late errors and 72 interruptions
exercise identification and cleanup. The existing inventory and board
tests also run with the word accessor. The [import checker](../tools/gp106_imports.py)
subtracts exactly one new symbol, the SDK's 16-bit configuration writer,
and compares the other 326 names to the pinned audit driver. This is
not a measurement of the underlying electrical transaction or a GPU
execution result.

On the Surface's 24G720 boot collection all 327 imports resolved.
Two compilations of the diagnostic object gave SHA-256
`cc3b8b4a4d07c1d836592f5248756984d996428d57545187ad975467afd506f8`.
Both sanitizer configurations fell back from the malloc nano zone and
finished their assertions. An independent rebuild of the **existing**
`audit` release matched its original plist and executable
`5033c1f7cc0a3c5ac546e0ac501fac2a5452329d5688bfb135ceaeeb08b4c18a`.
No diagnostic object was packaged, loaded or added to the Kingston.

### Comparing firmware requirements (2026-12-17)

**Built and host-tested only.** The separate `sizing` build adds two
derived fields to the board report, not new register reads. It requires
the `orchard,gp106-sizing-trial` marker and `board-sizing-v1` policy.
It is not installed or selected by the Kingston profiles.

```sh
bash scripts/build_gp106.sh sizing
./orchard verify-gpu --sizing "$BUILD/OrchardGP106Qualification.kext"
```

After the two ROM passes agree, [placement](../gpu/gp106/DevinitLayout.hpp)
calculates minimum addressable extents, including alignment, boot code,
secure code, data and DEVINIT tables and scripts. The reader shares the
layout checks with the host loader, not its upload or execution path.
`OrchardInitBlocks` packs the DEVINIT instruction requirement in the upper
16 bits and data in the lower 16, in 256-byte blocks. With PRE_OS present,
`OrchardCombinedBlocks` gives the larger requirement for each memory
independently; the programs run sequentially, so adding the sizes would
overstate the requirement. Without PRE_OS this field must be zero.
These are **not** Falcon HWCFG values, GPU memory capacities or evidence
that the PMU can safely be used. The request helper rejects missing,
mistyped or inconsistent fields. No ROM bytes leave the reader.

### Comparing PMU capacity (2026-12-17)

**Read only.** The separate [next.cfg](FUSION.md#extended-timed-menu)
USB entry includes the capacity reader, not a firmware loader.
`bash scripts/build_gp106.sh pmu-window`
tests the [read-only adapter](../gpu/gp106/BoardWindow.inc) and builds
unlinked objects. The `pmu` target includes that code in an independently
matched qualification driver. It requires the previous markers plus
`orchard,gp106-pmu-trial`, and the `board-pmu-v1` policy. Run
`./orchard verify-gpu --pmu "$BUILD/OrchardGP106Qualification.kext"`
to check it offline. These commands do not select an EFI or start the GPU.

After a recognized and placeable ROM, first unmap all four pages and
clear the scratch image. Reacquire identity, TOP and XVE with the same
device, generation, lease and original marker. Only then map one
uncached, read-only 4 KiB page at BAR0 + 0x10a000. The original two
second budget covers both stages. The [sampler](../gpu/gp106/PmuCapacity.hpp)
checks [engine reset](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L883-L894),
[scrub, instruction and data fields](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L387-L414),
and [idle and control](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L271-L311).
It stops at the first unavailable prerequisite, then confirms the
visited fields in reverse order. It cannot poll, enable, reset,
upload to or start the controller. The first observed reset or busy
indication must not be used as permission to change its state.

The [result](../gpu/gp106/PmuReport.h) is a summary, not HWCFG.
The high nibble is 1 (reset), 2 (occupied), 3 (insufficient) or 4
(fits the reported requirements only). Only 3 and 4 contain sizes,
in bits 24:16 and 8:0 respectively for IMEM and DMEM. All other
bits are zero. Missing or conflicting evidence blocks the report.
The helper returns 77 for the first three findings. A fit is **not**
authorization to execute anything.

The [reference tests](../tests/gp106_pmu.inc) compare the GP106
register addresses, masks and all 262,144 size combinations with the
pinned nvgpu fields, plus 1,167 interrupted samples. The board fixture
checks four additional maps, their releases, a change of each guard,
and failure at each of the five fields. No hardware result is implied.

### PPWR control sequence (2026-12-17)

The [controller](../gpu/gp106/PmuSequence.cpp) is a separate, unlinked
kernel object. It accepts the ROM layout already handled by the
[DEVINIT reader](#gp106-initialization-transcript), not a list of
addresses or values. No PCI transport, user client, firmware, real
interrupt registration or boot selection is included. Do not attach
this object to the read-only board reader. Successful layout validation
does **not** authenticate an image or prove that a cold startup is needed.

The [GP106 binding](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/flcn_gp106.c#L30-L48)
selects a PMU-specific reset. The
[engine function](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/pmu_gp106.c#L50-L81)
releases reset on a true argument. Compare the register values, not
the argument name. Recheck both transitions. The
[common PMU path](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/pmu/pmu.c#L36-L124)
brackets these with idle and interrupt checks, two clock services and
an internal memory readiness test. The outer
[Falcon layer](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/falcon/falcon.c#L64-L108)
checks readiness again. After the transfer, require the expected halt,
board marker and interrupt. Clear only the observed halt, verify it is
gone and recheck idle and the marker. PRE_OS, when required, has its
own sequence and inherits the DEVINIT marker.

One attempt per owner. The object rejects late or reversed clocks,
changed capacity, a dead lease and any failure in the transport.
After a possible side effect the answer is isolation, not another
reset, a blind restore or a successful receipt. A real adapter would
need exclusive interrupt, clock, board and power ownership through
retirement, immutable authenticated firmware from the same board and
independent recovery. None of those is granted by a size report.

Run `bash scripts/build_gp106.sh pmu-sequence` for the kernel object
and sanitizer fixtures. For the independent source comparison, add
`--sequence` to the `tools/check_gp106_vbios.py` command above with
`--nvgpu`. Use the same revision, including `common/pmu/pmu.c`,
`common/falcon/falcon.c`, and `gp106/{hal,pmu,flcn}_gp106.c`.
The comparison refuses `--image`. The [recorder](../tests/gp106_pmu_reference.c)
compiles the pinned control routines against an in-memory port. The
idle/scrub observations, clock policy, interrupt ownership and HAL
callbacks are modeled. No device or training operation runs here.

#### Unavailable status words (2026-12-21)

The read-only capacity sampler already rejects all-ones, `0xbadxxxxx`
and `0xdeadxxxx` as unavailable register samples. The separate PPWR
sequence used to check selected bits first. A failed read can have the
scrub bits clear, the low idle field clear or the halt bit set. An invalid
master interrupt route even reached the modeled route write. Apply
the same conservative rule before interpreting controls, TOP, interrupt
state or either route. This is not a rule for firmware bytes, instructions
or data, and it adds no hardware reads or writes.

The [fault fixture](../tests/gp106_sequence.inc) replaces one status
sample at a time. Five input words across the reachable preflight and
post-write sites gave **55 refusals before a change and 50 isolations
after one**, with no following transport operation. The host and port
fixtures also cover the independent callback and page guards. This is a
host regression test, not a diagnosis of the physical display blackouts.
The USB capture reader does not include these programming objects.

On 24G720 the `--port --dmem-words` comparison against the pinned
nvgpu source still matched all 20 layout fields, complete transfer
traces and PPWR service order on accepted fixtures. The two builds
of each of 14 affected kernel objects matched byte for byte. The
largest reported individual static stack frame was 856 bytes, not an
estimate of cumulative stack use. All 14 undefined symbol sets matched
the previous reviewed objects. No controller service is installed.

#### Interrupt routing and clocks

The GP106 [HAL](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/hal_gp106.c)
uses [GK20A PMU routing](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/pmu_gk20a.c#L120-L180)
and the [GP10B master interrupt controller](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/mc/mc_gp10b.c#L67-L84).
Require an exclusive owner with a handler already installed. Before
the first change both host routes for this unit and the local Falcon
mask must be clear. Never infer permission from that observation.
The owner serializes the set/clear operation with its software restore
word. Compare the other bits after each change. Reopening first clears
both delivery paths, then sets the Falcon mask and destination. Only
the stalling route is reopened, and only after confirming both fields.
Completion retains this route for the same owner. It is **not** a
detach, a restoration of the entry state or permission to drop power.

The [clock policy](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/power_features/cg/cg.c)
drives up to four [GP106 settings](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/clock_gating/gp106_gating_reglist.c).
An intentionally inactive setting means no write. Unknown or changing
policy fails. Use a full pinned nvgpu checkout for `--sequence`: the
[comparison](../tools/check_gp106_vbios.py) now extracts the IRQ
and clock paths and their chip-specific headers, not stub operations.

The [updated cases](../tests/gp106_sequence.inc) compared **929,520**
modeled port operations (576 layouts, four clock policies) and checked
8,866 interruptions. HALT alone cannot establish success when a watchdog,
software error or external error is also pending. These cases include
the external error latch even when its interrupt has not propagated.
No electrical behavior or timing of this Surface has been verified by
that comparison. The object does not install an interrupt handler and
is not linked into the read-only qualification kext.

#### Isolated PPWR port

`bash scripts/build_gp106.sh pmu-port` links the control sequence to a
[PCI adapter](../gpu/gp106/PmuPort.hpp) **only in a relocatable object**.
It is not the `pmu` qualification driver. No boot profile includes this
adapter. There is no user client, PCI configuration write, DMA transfer
or way to supply an image or register from an app.

The caller must hold the open device, its specific mapper and the power
epoch. A distinct board owner must pin an independently approved exact ROM,
maintain the interrupt handler and provide both clock policies. Without
that owner the adapter cannot operate. A matching board ID, ROM layout
or size report is insufficient. There is no approved Surface ROM here.

* Check decode without bus mastering and compare all 144 read-only ROM
  pages with the immutable input. Reuse one slot. An ambiguous unmap,
  including a temporary ROM mapping, requires isolation.
* Keep the TOP marker and XVE shadow read-only. In the fourth slot,
  replace the last ROM page with the PPWR page only after comparison.
  Check the capacity against the approved plan before reset.
* Under the owner's interrupt lock, compare **both**
  [GP106 enable words](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_mc_gp106.h#L111-L123)
  to the handler's restore state. Write only the PMU bit through a set
  or clear alias. Update the restore word only after both readbacks.
  Recheck the five-second sequence deadline inside the lock.

Add `--port` to the independent source comparison above. It implies
`--sequence` and rejects `--image`. The [fixture](../tests/gp106_pmu_port.inc)
compared **3,260 writes** over eight synthetic runs with nvgpu and
exercised 31 initial refusals and 608 interruptions. It found a lost
temporary-unmap failure, now latched through final cleanup. Delaying
the first route lock past the deadline produced no write. These checks
do not measure the card, run its firmware or validate CUDA.

The updated port takes the handler lock around **every** store, not
only the interrupt route changes. Compare the restore words with both
hardware and the prior accepted snapshot. Recheck both clock policies,
epoch and the time limit inside the lock. No map calls, delays, PCI
lookups or owner callbacks other than unlock are allowed while held.
The extra 90 interruptions changed the grant, power, masks, timing or
policy at nine actual write boundaries, including the final store.
Even a simultaneous change to the software and hardware masks blocked
the selected store. Both clean object builds matched. Only the adapter
changed, not the reference transfer, parser or sequence.

`python3 -B tools/gp106_imports.py pmu-port "$BUILD/PmuPortTrace.o"`
checks the exact linked object and providers for all 14 imports including
the mapper types, uptime and PCI configuration reads. Neither a bus-lead
setter nor a DMA command is imported. An import check is not evidence that
a particular MMIO transaction is safe on this machine.

#### Connecting the PPWR worker

**Not a usable interrupt path for the current lease.** See
[polling without bus mastering](#polling-without-bus-mastering) below.

The [host adapter](../gpu/gp106/PmuHost.hpp) is a separate relocatable
object. It borrows an already-open PCI provider, a fixed interrupt
source, a work loop, two separate controller mappings and the owner's
saved enable words. The owner must have independently approved and
pinned the exact image for this power generation. The adapter neither
issues that approval nor registers an interrupt or a user client.

```sh
bash scripts/build_gp106.sh pmu-host-tsan
bash scripts/build_gp106.sh pmu-host
python3 -B tools/gp106_imports.py pmu-host "$BUILD/PmuHostTrace.o"
```

Set `BUILD` to the directory printed by the **second** build. This is
not a bootable driver. Apple
[includes the MSI flag for MSI-X](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIMessagedInterruptController.cpp#L76-L85).
Require the exact edge MSI type, enabled source, provider, index, action
and work loop. The worker cannot run on the loop's thread or under its
gate. Share a simple lock only with the secondary controller action.
Revoke under that lock, then drain outside the gate before changing
power, removing the source or releasing any borrowed object.

The [interrupt fixture](../tests/gp106_pmu_host.inc) covered 33 initial
refusals and nine ownership or policy changes, including a concurrent
second run and revocation during the worker's delay. Both sanitizer
variants passed. A simultaneous change to the restore word and hardware
between approval and the first lock now blocks the first write. A
change at the last handoff prevents a success receipt.

The first separate link left an unresolved port vtable despite a
successful relocatable link. Instantiate both templates in the same
translation unit and reject undefined project names. The corrected
object matched all 17 imports on 24G720: the same 14 as the port plus
delay, lock and unlock from IOKit. The largest static frame in the
adapter unit was 312 bytes, not a total call-stack bound. No physical
interrupt, ROM execution or GPU training result follows from this.

#### Secondary interrupt handoff

The [host](../gpu/gp106/PmuHost.hpp) now has a secondary action entry
point under the controller lock. It takes no sleeping locks, performs
no PCI queries, and writes no registers. Route unrelated work back to
the controller. For a [pending PMU interrupt](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_mc_gp106.h#L79-L117),
require the same source, live power generation, matching stall and
nonstall routing, an enabled, stable HALT and halted processor. A
watchdog, SWGEN0 or latched external error takes precedence. Revoke
before the worker's next store. This also records an isolation result
when the worker has not made its first write.

The event count is not a completion count. As in the [GP106 worker](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L111-L132),
leave HALT pending until the worker verifies the expected TOP marker
and processor state. This is not the [general PMU interrupt service](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/pmu_gk20a.c#L682-L719).
The 44 simulated secondary cases include both pre-write faults and
21 alternatives immediately before each of two worker clears. The
ASan/UBSan and thread sanitizer runs passed with the same 17 kernel
imports. These tests do not install a source, run an actual interrupt
handler on the Surface or authorize the board ROM.

#### Polling without bus mastering

**2026-12-17.** Registering an interrupt is not a harmless preparation
step. [XNU's event source](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOInterruptEventSource.cpp#L87-L153)
registers with its provider during initialization. In Apple's published
[PCI registration](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIMessagedInterruptController.cpp#L95-L138),
[enabling MSI](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIMessagedInterruptController.cpp#L610-L718)
also sets Bus Lead. The unregister path does not promise to restore the
original PCI command. [Message interrupts are memory writes](https://edc.intel.com/content/www/us/en/design/publications/13th-generation-core-processor-datasheet-volume-2-of-2/command-and-status-command-status-offset-4/).
The older host fixture could present an enabled source while bus
mastering was off. That simulated combination does **not** establish
delivery. Do not register a source, set Bus Lead, or loosen the existing
[lease](../gpu/gp106/FrameProbe.hpp) to work around this.

The alternative [polling owner](../gpu/gp106/PmuPoll.hpp) requires an
already open, exclusively controlled, awake endpoint. It neither sets
nor restores PCI command bits. Require exactly `0x402` (INTx disabled,
memory decode on), a quiet controller, no existing route and a matching
power epoch. The [PCI check](../gpu/gp106/PmuIsolation.hpp) accepts
only the reviewed ascending conventional capability types and bounds
each extent, including the optional [MSI mask and pending words](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L284-L312).
It does not read MSI targets or data. Check the same disabled
configuration before each locked operation and on return. The owner
must revoke under that lock before any configuration change and then
drain the worker before releasing power, mappings or ROM storage.

The internal GP106 stall route is distinct from delivery to the host.
The polling build checks the controller latches under the same lock as
the store, including a second check of the HALT cause and deadline.
Reject a simultaneous cause. Only on a clean completion, close the
stall route and clear the firmware mask, then verify quiet hardware
and unchanged PCI state. Failure after a possible write requires
isolation, never a retry or a speculative restore.

```sh
bash scripts/build_gp106.sh pmu-poll-tsan
bash scripts/build_gp106.sh pmu-poll
python3 -B tools/gp106_imports.py pmu-poll "$BUILD/PmuPollTrace.o"
```

Use the directory printed by the second command as `BUILD`.
Two independent builds matched. The polling object resolved the same
17 kernel dependencies as the host, with a distinct object digest.
The [fixture](../tests/gp106_pmu_poll.inc) exercised all 262,144 command,
status, MSI and MSI-X control values, 23 startup refusals and 37 cutoffs.
Both sanitizer versions passed. In particular, an expired deadline
after the controller read blocks the very next store. The original
14-import port remained byte-identical. Its trace still agreed with the
reference service order on 576 ROM fixtures.

These targets do not build a loadable driver, issue an image approval
or run anything on the card. No real configuration satisfying these
conditions has been observed. The board still needs an independent
exact ROM approval and a complete comparison. This does not change the
USB reader, the installed system or NVIDIA compute availability.

#### Cold command owner

**2026-12-17, separate object only.** The recorded identity result on
`next.cfg` had command zero and D0. The registry's cached PCI Express
capability word was 2. These are not live config reads or proof that
message interrupts are disabled. The identity path temporarily enables
memory decode alone. That would produce 2, **not** the polling worker's
required `0x402`. Do not change the identity driver to solve this.

The [cold owner](../gpu/gp106/PmuDecode.hpp) starts from zero only.
It assumes an open, retained PCI provider, a specific mapper, a power
lease and independently approved immutable firmware. Check the image
layout, version and placement before any configuration change. Capture
the disabled MSI and optional MSI-X controls once. Keep that snapshot
across all four transitions and the worker. Check D0, PME status and
[PCIe device errors and pending transactions](https://github.com/torvalds/linux/blob/v6.12/include/uapi/linux/pci_regs.h#L490-L496).
No register or command value is selectable by an application.

| Transition | Meaning |
| --- | --- |
| `0 -> 0x400` | Disable legacy interrupts. Decode remains off. |
| `0x400 -> 0x402` | Enable memory only. Keep I/O and bus mastering off. |
| `0x402 -> 0x400` | Close decode only after the port returns without uncertainty. |
| `0x400 -> 0` | Return to the captured command with all checks still valid. |

Use a [16-bit write](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1204-L1212)
to PCI Command only. Apple's [masked helper](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1243-L1271)
writes a full dword including Status. A sleepable lock serializes the
transitions with revocation, never with the full firmware run. The
inner spin lock still protects individual controller stores. A fault
after a command attempt, a lost binding, a failed unmap or an uncertain
controller write requires isolation, not another write to force a
restore. The outer owner must keep all resources pinned and drain the
worker before changing power, configuration or the generation.

The [host test](../tests/gp106_pmu_decode.inc) covers two capability
layouts, 537 modeled controller stores each, 30 initial refusals, 48
interrupted transitions, nine clock failures, a last-byte ROM change,
failed unmap and concurrent revocation. The object has no personality, user client or
boot entry. It is **not** a PCI restore tool or proof that the card
completed initialization.

```sh
bash scripts/build_gp106.sh pmu-decode-tsan
bash scripts/build_gp106.sh pmu-decode
python3 -B tools/gp106_imports.py pmu-decode "$BUILD/PmuDecodeTrace.o"
```

Use the directory from the second command as `BUILD`. The cold object
has its own pin. Its three extra imports compared with the polling
worker are the 16-bit writer and the sleepable lock pair.

**End-to-end deadline.** The eight-second PCI window starts with
acquisition. The shorter ROM, port and programming limits are additional
limits, not new grants of time. With six seconds spent in setup and a
two-second interruption just before the first store, the previous model
still issued all 537 controller writes. The [shared clock](../gpu/gp106/PmuPort.hpp)
now checks raw nanoseconds before rounding to the worker's microseconds,
including inside the gate after pending-interrupt checks. The replay
stops before the first write. Tests also expire or reverse time at
later stores and expire the acquisition during ROM comparison. Once
the clock fails it cannot recover on that request. A possibly changed
PCI command with no time left to prove the restore requires isolation.
This was a host regression, **not** an explanation of the physical
board failure. No initialization worker was present on that boot.

The installed Ubuntu's old kernel logs independently show a 512 KiB
expansion ROM resource that could not be assigned through the bridge.
That is not a measurement of the [BAR0 EEPROM window](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L188-L218).
The reference reads 576 KiB starting at offset `0x300000`. There is no
basis for padding a smaller file, treating the audit prefix as an
approved image or inferring a cause for the earlier board failure.
No independent, approved image has been obtained.

The installed Windows NVIDIA package was also checked read-only.
Across 20 selected files (570,887,503 bytes, including the display
miniport and installers), none of the 21 raw PCIR markers identified
`10de:1c20`. The three embedded 7-Zip indexes had 575 entries. The
standalone `nvcoproc.bin` in the control panel archive had neither a
PCIR marker nor a BIT signature. This was a targeted check, **not**
recursive inspection of every compressed component. Nothing was
installed, executed or copied into the project. In particular, the
[BIT BIOS data](https://download.nvidia.com/open-gpu-doc/BIOS-Information-Table/1/BIOS-Information-Table.html)
has a board ID in the deprecated v1 layout, not at the same offset in
v2. Neither that field nor a matching file name proves provenance.

#### Windows display record (2026-12-17)

The active display class from this machine's saved Windows installation
had exactly one NVIDIA GeForce GTX 1060 with the Microsoft subsystem
above. Driver `27.21.14.6140` reported the BIOS label `86.6.62.0.1`.
This is a **Windows string**, not a measured board version, checksum,
firmware source, active power state or authorization. A read-only check
of that display slot with [dissect.regf](https://pypi.org/project/dissect.regf/3.14/)
and the same selection logic found no saved `Session` key (exit 77).
No registry load, journal replay, live driver call or image export.
This result cannot tell whether a cache exists while Windows is running.

**Cross-check on 2026-12-18.** A read-only search of the installed
Ubuntu system journals found eight NVIDIA G0 VideoBIOS records. All
reported `86.06.62.00.01`. The associated X driver records identify
a GP106-A GTX 1060 and 6,291,456 KiB (6 GiB). This matches the Windows
label when each byte is written with two hex digits. It describes
earlier Linux sessions, not the current PCI state or usable VRAM.

Compare the [BIT information token](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/base.c#L184-L200)
with [our parser](../gpu/gp106/Vbios.cpp): the little-endian word for
this version is `0x86066200`, with a separate OEM byte `0x01`. The
macOS board request reports only that word. The [read-only GPU report](../tools/check_gpu.py)
compares it with the historical prefix only after a stable, released
layout report. This does not change the next action. The private image checker
prints both as `86066200.01`. A different value needs investigation;
a match is not proof of identity, approval, a firmware source or a reason
to program the controller.

Optional, only when already running Windows on that same machine:
with standard Windows Python 3, as a normal user, run
`py -3 -I tools\gp106_display.py` from the source directory. No project
dependencies or administrator access. [The check](../tools/gp106_display.py)
uses [winreg](https://docs.python.org/3/library/winreg.html) on the
display class only, checks the exact PCI and driver names and compares
two observations of the optional
[Session cache](https://github.com/kyokenn/vbios_from_reg).
Missing or ambiguous data stops the check. No alternate driver, service,
raw disk, write access to the registry or flash utility is needed.

Only to retain a candidate privately, add `--save-private`. This creates
one new `AppData\Local\Orchard-GP106-*\display.rom` beneath the Windows
user profile. Never publish the bytes. Check the unaltered private file
on macOS with `python3 tools/check_gp106_vbios.py --image "$SAVED_ROM"`.
Even two identical reads and a valid primary checksum do not establish
independent provenance. The reported digest is **not** a reference pin.
Short images can inform layout review but cannot satisfy the 576 KiB
comparison. The Windows API and actual live cached bytes remain untested.

#### Preboot cache check

The Windows label and the expansion ROM resource do not prove that
UEFI kept a copy. An optional, standalone
[EFI application](../tools/gp106_efi_cache.cpp) asks the PCI bus driver
for the location of its registered handles, then inspects **only** the
existing [in-memory copy](https://github.com/tianocore/edk2/blob/master/MdePkg/Include/Protocol/PciIo.h#L518-L536)
for one `0000:02:00.0`. The firmware may have obtained it from a card
or a platform source. [EDK II](https://github.com/tianocore/edk2/blob/master/MdeModulePkg/Bus/Pci/PciBusDxe/PciOptionRomSupport.c#L502-L542)
can retain an extent based on image headers rather than a complete
EEPROM. No cache is a valid outcome, not proof of missing hardware.

* Require one RAM range marked boot-services data, no read protection,
  runtime mapping, or overlapping descriptor. A missing, oversized,
  unaligned-length or unstable image gives no layout.
* Parse a private copy with the [same metadata reader](../gpu/gp106/Vbios.cpp).
  Require a primary at zero, expected PCI device ID and a usable version.
  Recheck the location and bytes. Clear the scratch copy before returning.
  The ordinary result includes only size, BIOS version, image count and
  PRE_OS presence. See the separate rejected-record diagnostic below.
* There are no PCI configuration or BAR requests, ROM execution, files,
  network connections, variable writes, or requests to start a driver.
  The program cannot provide a firmware file, validate its provenance,
  authorize initialization or confirm PCI restoration under macOS.

Use an ordinary account in the source checkout. `EDK` is the EDK II tree
in QEMU 11.1.4's `roms/edk2`; `LLVM` contains clang++ and lld-link.
The optional guest uses the same pinned OVMF inputs and PyFatFS
environment as the [boot regression](#virtual-boot-regression).

```sh
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK"
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK" --qemu "$QEMU" --bios "$BIOS"
```

By default the [builder](../tools/check_gp106_cache.py) removes the
private build directory at exit. `--keep` retains the application alone
in a new subdirectory of `build/`. No boot configuration uses it.

Two builds on the Surface produced the same 8,704-byte PE32+ application
(SHA-256 `c7477996af51d24d87e786ce400d9a0ca772629bfca980091275e9b61d053463`).
The [host test](../tests/gp106_efi_cache.cpp) under ASan/UBSan accepted
one synthetic layout and refused 13 negative cases. The guest ran
the actual EFI application and reported **no matching location**, as
expected with no passed-through GPU. The [file checks](../tests/test_gp106_cache.py)
reject a driver subsystem, imports, truncation, and invalid entry points.
These are not a boot on the Surface or evidence of a cached board ROM.

#### Surface cache comparison

**2026-12-20, read-only, not installed.** The Surface firmware record
seen in [One](#one-board-comparison) is not an ordinary match. The EFI
tool now links the unchanged strict reader and a separate diagnostic
translation of [Vbios.cpp](../gpu/gp106/Vbios.cpp). Only after a strict
device mismatch does the second reader check the identifying fields:
PCI 1C20, NVIDIA E0 1C00, zero product in the long BIT i record,
86.06.62.00.01, the terminal NPDS signature and two- and one-byte
table/script tails. It consumes the existing RAM copy only. It cannot
return a programming layout. A match prints **Surface metadata only,
NOT validated** and still returns `EFI_NOT_FOUND`. It never pads a
short cache or authorizes an upload.

The revised 15,360-byte application built twice with SHA-256
`32ff53659a1a1a857cf1a4a37a33ac894bef3a68b24e774d5e2a0e5aafc30914`.
Tests covered a generated Surface signature, header mutations,
512-byte truncations, extra primaries, and three unstable copies. The
OVMF guest without a passed-through GPU reported no matching location.
The separate strict/diagnostic comparison ran 144 generated E0 cases.
The ordinary reader still agreed with Nouveau and nvgpu on all 576
accepted synthetic layouts. No code was loaded on the physical GPU.

On the running Auto boot the macOS PCI registry entry has no firmware
blob. The installed Windows display package matches 10DE:1C20 with
subsystem 1414:0024. Neither of the two previously examined Surface
UEFI packages nor the base firmware updater supplied a verified
independent board ROM. Do not use a historical BIOS string or the
cache comparison to substitute for that reference.

#### Exact cache fingerprint

An optional `--fingerprint` argument to the
[EFI application builder](../tools/check_gp106_cache.py) links the
SHA-256 implementation in the same EDK II tree's Mbed TLS 3.3.0.
The default, metadata-only build still has the hash above. The separate
20,992-byte diagnostic built twice with SHA-256
`384f408aab251388f600b7d5c0a501e3035bb1fbec24d58ae614e115d328bbe1`.
It is never run by the regular boot profiles. See the optional,
separately invoked [Clock preflight](#optional-clock-preflight) below.

The extra line is for a **private byte comparison**. A full 512 KiB or
576 KiB RAM copy must match the specific Surface structure and remain
stable across both reads. Only the size reported by the firmware is
hashed. Compare against the digest of a separate file of that **same**
length. No reconstructed suffix, file export, variable, device access
beyond the original protocol calls, or upload. Do not publish a device
fingerprint. The metadata match still returns `EFI_NOT_FOUND` and the
result cannot approve a bank or populate the driver's empty catalog.

With `--fingerprint --qemu "$QEMU" --bios "$BIOS"`, in addition to
the empty guest, the test supplies two **generated**, non-boot PCI test
fixtures behind two virtual bridges at 02:00.0. The only differences are
the PCIR length and the primary checksum. In the first case OVMF supplied
the entire 512 KiB and the diagnostic's fingerprint matched Python's
`hashlib`. In the second it supplied just the first 512 bytes, despite
the longer NVIDIA-specific description. See
[EDK II's public image walk](https://github.com/tianocore/edk2/blob/master/MdeModulePkg/Bus/Pci/PciBusDxe/PciOptionRomSupport.c#L449-L535).
This explains why a short cache can be inconclusive. Do not read past it.
The host tests checked both full-size results against CommonCrypto and
withheld the digest in 22 other size/stability cases. This is not a
measurement of the Surface firmware or the GTX.

#### Optional Clock preflight

**2026-12-21.** The two new files on the original Kingston are
`/gpu/cache.efi` and `/gpu/check`. The [separate publisher](../tools/stage_gp106_cache.py)
pins both files and compares two independent builds. It creates an
exclusive directory on the identified removable FAT volume, writes the
command last and never replaces a file. It checks Clock, the other
automatic profiles, loaders and recovery files before and after.
No Boot#### entry, modified GRUB menu, internal EFI change, scheduled
GPU operation or new profile. Ordinary Clock bypasses the reader.

For an attended report and Clock in **one** trip through the USB boot
menu, follow [Clock](FUSION.md#clock) but enter `configfile /gpu/check`
at GRUB. The check is not `gpu.cfg`. The reader reports to the screen
only. Keep private any digest that it displays. It retains the original
EFI_NOT_FOUND status unless the strict reader accepted a layout.
Thus the tested Ubuntu loader can print error 14 even after a valid
diagnostic report. The script prints **Continuing to Clock**, waits
five seconds and calls the unchanged `clock.cfg`. A load error with
no `Orchard PCI` line is not a cache observation. No change in Secure
Boot policy is required or intended; skip the reader if not permitted.

The [VM test](../tools/check_gp106_cache.py) used the pinned Ubuntu
loader pair, synthetic OpenCore settings, a stale variable file and a
different exit marker for the control and trial loaders. With the
[virtual boot inputs](#virtual-boot-regression) and EFI build inputs
above, run as an ordinary user:

```sh
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK" --fingerprint \
  --qemu "$QEMU" --bios "$BIOS" --clock-boot "$MOD_ARCHIVE" "$UBUNTU_BOOT" --keep
```

Direct Clock, missing application, absent test device, 512-byte cache,
512 KiB generated Surface cache and return to direct Clock all reached
the trial marker with the expected in-memory boot arguments. The four
optional runs logged the GRUB continuation after the expected report
or missing helper. Neither direct run reported a cache. The full
generated digest matched the reference, and the disk and persistent
test argument were unchanged. The seven original GRUB regression
boots passed separately. These tests did not use the physical GPU.
On the recorded machine `python3 -B tools/stage_gp106_cache.py check`
verifies the two files without publication. No Surface result yet.

#### Home cache geometry

The [Home entry](FUSION.md#home) embeds a different reader at
`SB2/home/Cache.efi`. [The wireless trial](FUSION.md#wireless-medium)
and [Share](FUSION.md#share) use the same verified bytes in their own
`SB2/wifi/Cache.efi` and `SB2/share/Cache.efi`. Neither chains through
Home. The reader requests **no fingerprint**. It uses only
the existing PCI I/O protocol ROM cache, not a GPU register, and
does not save an image, set a boot variable or initialize the board.
The desktop driver stays idle. Clock and its separate fingerprint
reader remain unchanged.

On a complete matching Surface cache the useful line starts with
`E0 count`. The chain must contain a legacy image, EFI image, one
through five consecutive NPDS E0 records and the final 70 trailer in
that order. Count and sizing are suppressed on a short cache. A pair
under `estimated IMEM/DMEM` is a lower bound in 256-byte blocks for
the parsed DEVINIT layout. A second pair includes PRE_OS if available.
These are placement estimates, not measurements of PMU memory or VRAM.
Even a matching count does not authorize firmware execution. GRUB can
print an application failure because metadata alone is not a usable
layout. With no report, do not infer any number of banks.

To repeat in isolation, use the same virtual boot inputs as Clock:

```sh
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK" --geometry \
  --qemu "$QEMU" --bios "$BIOS" --home-boot "$MOD_ARCHIVE" "$UBUNTU_BOOT" --keep
```

The reader built twice to the same 18,432 bytes. The VM reached the
intended OpenCore test entry with the reader missing, no matching
device, a 512-byte cache and a generated 512 KiB cache. Persistent
arguments and disk contents were unchanged. The original six Clock
cases passed again with its original reader digest. These are virtual
checks; no physical cache observation is claimed.

#### Transfer comparison before boot

**2026-12-21, separate read-only EFI build.** The two installed
[Surface Book 2 packages](https://www.microsoft.com/en-us/download/details.aspx?id=56261)
contained UEFI 394.651.768 and 394.779.768. The top-level images and
their two LZMA sections per image contained a 10de:1c20 entry in
`PciPlatform`, not a matching GPU image. Neither expanded set had an
NVIDIA NPDS chain or BIT signature. These are updates for the platform,
not a reference for the board catalog. This does not rule out a RAM
cache or a copy on the board.

[Microsoft's update history](https://support.microsoft.com/en-us/surface/updates/surface-book-2-update-history)
identifies 394.779.768 as its last Surface Book 2 UEFI release. Both
installed UEFI versions were already in the comparison; finding their
version in the release history does not authenticate the captured GTX
ROM. The separate detachable-base and NVIDIA display packages also
did not supply a matching independent option ROM in the inspected files.

For the separate [EFI reader](../tools/gp106_efi_cache.cpp), use the
same LLVM, EDK II and optional virtual firmware paths as above:

```sh
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK" --geometry --packing
python3 -B tools/check_gp106_cache.py "$LLVM" "$EDK" --geometry --packing --qemu "$QEMU" --bios "$BIOS" --keep
```

The extra line is available only after a stable 512 or 576 KiB cache
passes the Surface chain checks. The original strict reader must still
have rejected the different product ID. There is no firmware upload,
reference enrollment, digest, disk write or device register access
by the reader. The [same structural checks](../gpu/gp106/BankChecks.inc)
are used by the independent [bank comparison](#comparing-devinit-transfers).

| DEVINIT comparison | Meaning |
| --- | --- |
| No line | No complete stable Surface cache, or the older reader |
| No placement | A size bound could not be established |
| BIOSDATA conflict | A second version was malformed, ambiguous or different |
| Source disagreement | The independent loader rules could not confirm the same direct or extended sources |
| i only | One BIOS version. No separate B record |
| B+i | The two distinct BIOS records agree |

Only the last two cases report a **difference mask**, not a success
code. Add the [bit values](../gpu/gp106/Vbios.hpp): 1 and 2 for the
table/script word tails, 4 for boot status, 8 for source pointers,
16 for table span, 32 and 64 for code/data transfer coverage, 128 for
data alignment and 256 for an initialization gap. Zero does not
establish board provenance, successful execution, VRAM size or CUDA.

Two builds produced the same 20,480-byte application. The
[generated comparisons](../tests/gp106_cache_packing.inc) cover 48
cases, both lengths and one or two E0 banks. The host also checked
six lengths against four stability conditions. The virtual EFI
application reported no cache, a short cache and a source disagreement
on a full fixture with tables outside the primary. No physical cache
result yet. Home, Wi-Fi and Share retain their geometry-only reader.

#### Returning to the Ready loader

[Ready](FUSION.md#ready) pairs the 20,480-byte comparison reader with
independent device startup. Use `--ready-boot "$MOD_ARCHIVE" "$UBUNTU_BOOT"`
on the virtual `--geometry --packing` command above. The reader is
optional: GRUB must reach this profile's OpenCore even without a reader,
without a device or with a truncated cache. On the complete **generated**
image the expected result is a source disagreement, not a match to the
physical board. All four isolated boots reached the intended loader,
with unchanged media and persistent boot arguments. Ready booted on the
Surface, but the operator could not read the transient result. This does not start the GTX,
program the PMU, launch a compute job or enable CUDA.

#### Surface board window

**December 22, Steady on 24G720.** The physical GTX 1060 returned the
GP106 A1 identity and a cold marker on an 8 GT/s x4 link. Two 576 KiB
board reads agreed. The helper verified the copy and the driver released
the mappings and PCI state. This is a real board read, not the EFI cache
and not a compute result. The image stays private. **Do not repeat the
capture.** A later, separate [peer request](references/STALLS.md#steady-desktop)
stalled this boot.

The last 64 KiB exactly repeat the start of the 512 KiB window. Two
directories describe the same bytes. In units of 512-byte sectors:

| Record | Start | Length | Interpretation |
| --- | ---: | ---: | --- |
| Public primary | 0 | 333 | Includes all four private records below |
| NVIDIA primary | 0 | 121 | BIT directory |
| First E0 | 121 | 91 | Extended addresses used by the firmware records |
| Second E0 | 212 | 116 | Separate payload, not a second address candidate |
| NPDS trailer | 328 | 5 | Ends at the public primary boundary |
| EFI | 333 | 132 | Separate terminal image |

The previous reader expected EFI **before** the extensions. See
[Nouveau's image reader](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/image.c)
and [NVIDIA's nvgpu traversal](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L302-L364).
The [host-only review](../tools/gp106_saved_window.hpp) now recognizes
this nesting, checks the terminal image and rejects ambiguous or damaged
records. It does **not** change the kernel's accepted firmware layouts.

On the original private file, `./orchard gpu-review "$PRIVATE_WINDOW"`
found matching B and i version records, two E0s and an estimated DEVINIT
requirement of 63 instruction and 89 data blocks. Those are estimates,
not measured capacity. Both **public** images identify the live 1C20
product. It is the **embedded E0 records** that identify 1C00. The BIT
i product is zero, and PRE_OS does not present the expected v1 interface.
Exit 77 is intentional. There is no approved board entry.

The [generated fixture](../tests/gp106_nested.inc) reproduces the
structure, not the board contents. For DEVINIT the three readers agree on
the source ranges. That does **not** make the transfers equivalent:

* Data ends at 1,296. The table has 1,458 bytes but the next destination
  starts at 2,816. Its 1,520-byte span includes 62 bytes beyond the
  table. A direct whole-word transfer supplies two tail bytes and leaves
  60 interior bytes untouched.
* The 19,925-byte script needs three more bytes for a final word. The
  source positions have residues two and one modulo four. The
  [trace comparison](../tests/gp106_nvdriver.inc) uses aligned generated
  buffers with explicit tails, not unaligned host loads from a real ROM.
  All five tail bytes can differ depending on padding.

Compare [NVIDIA's GP106 writes](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L53-L75)
and [nvdriver's transfer](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L440-L456).
Neither zeroing the gap nor borrowing the next bytes has been validated
on this board. No Falcon upload, compute kernel, CUDA or NVML result.

##### Direct word comparison

**December 26, host only, same private capture.** The new
[bounded word reader](../gpu/gp106/DirectWords.hpp) validates both
rounded source extents in the checksummed primary and both destinations
before the first word. It reconstructs little-endian values bytewise,
without casting unaligned source pointers. The
[survey](../gpu/gp106/BankChecks.inc) separately checks the first
interface, known record coverage and declared BIT token ranges.
`./orchard gpu-review "$PRIVATE_WINDOW"` reports counts only. It
does not write a payload, return a programming layout or change the
catalog, kernel reader, EFI reader or driver.

A second comparison now shares the [program word generator](../gpu/gp106/ProgramWords.hpp)
with the generated [DEVINIT replay](../gpu/gp106/Devinit.cpp).
Validate the three source spans, the adjacent instruction segments,
entry and both destination bounds **before** emitting any host word.
The private reader consumes the words locally, checking the two mode
transitions and each tag against a separate contiguous byte walk. Compare
[GP106 program ordering](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L85-L111)
and [Falcon block padding](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/flcn_gk20a.c#L343-L396).

On the **same saved board window**, 63 tags and 4,032 instruction
words matched, including 48 padding words, as did the 324 initial
data words. The private reader does not export the transcript or link
the external drivers. On a **generated** short application with an odd
source address, all 265 shorter inputs stopped before the first callback
and all 134 injected interruptions stopped immediately. The generated
comparisons with nvgpu and nvdriver remain separate from the real image.
These checks do not approve execution or resolve the data tails below.

| Beyond the BIT lengths | Bytes | Nonzero on this board |
| --- | ---: | ---: |
| Last direct table word | 2 | 2 |
| Last direct script word | 3 | 3 |
| Additional table bytes copied only by the staged packer | 60 | 23 |

All 5,347 table and script words matched their bounded source bytes at
the **estimated** 89-block data limit. None of the extra bytes overlapped
another parsed range or declared BIT token. That does not establish
ownership of bytes outside a record. The staged packer also zeroes 40
bytes after the final direct word. Thus padding the last words with
zeros, using complete direct words and preparing a contiguous staging
buffer are **three different operations** on this image.

On generated input, the [reference comparison](../tests/gp106_nvdriver.inc)
matched every source byte, destination address and unwritten gap against
the pinned GP106 implementation supplied with aligned copies. The
[boundary tests](../tests/gp106_vbios.cpp) cover all 32 tail patterns,
overlapping sources, other tokens, insufficient memory, truncated spans,
reversed application order and early termination. Run as the desktop
user with the pinned references below:

```sh
python3 -B tools/check_gp106_vbios.py --shadow --reference "$NOUVEAU"
python3 -B tools/check_gp106_vbios.py --reference "$NOUVEAU" --nvgpu "$NVGPU" --dmem-words --nvdriver "$NVDRIVER"
```

PRE_OS remains a separate question. [Nouveau](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/devinit/gm200.c#L113-L171)
attempts an optional program after DEVINIT. In the pinned NVIDIA source,
[a non-v1 app interface](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L469-L498)
skips table interpretation, not necessarily program loading. The
[GP106 caller](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L236-L254)
checks a [platform flag](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/os/linux/driver_common.c#L208).
The [PCI settings](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/os/linux/pci.c#L73-L445)
leave it unset for 1C35/36/37/75 and omit 1C20. Neither treating the
missing table as definite firmware corruption nor skipping a board's
thermal initialization is justified. No live transfer policy selected.

**December 27, same saved Surface window.** The isolated program reader
now checks the second application independently, including nonzero tag
origins, partial use of the shared capacity and padding before the next
record. PRE_OS matched 24 tags, 1,536 instruction words (40 padding)
and 73 initial data words. This is a comparison of source bytes with
the host-generated writes, not a comparison with device memory. The
missing v1 interface and the DEVINIT table span and tail differences
remain unresolved. The review still returns 77. No device layout or
upload policy was changed. The GTX was absent from PCI on the next
ordinary macOS boot.

#### Replaying the current Pascal reader

**December 29, 24G720, same private Run capture.** With a local
nvdriver Git repository containing commit
`be3dcf1c6bfbb255380645ac77970b9ecee02262`:

```sh
python3 -B tools/compare_gp106_pascal.py --nvdriver "$NVDRIVER" "$PRIVATE_WINDOW"
```

The [host comparison](../tools/compare_gp106_pascal.py) authenticates
four source files and compiles only the selected readers and packer.
No network fetch, driver build, controller access or extracted image.
The [Pascal reader](https://github.com/nvdriver/nvdriver/blob/be3dcf1c6bfbb255380645ac77970b9ecee02262/src/nvidia/src/gpu/vbios_devinit.rs#L345-L364)
parses both applications. The [P100 reader](https://github.com/nvdriver/nvdriver/blob/be3dcf1c6bfbb255380645ac77970b9ecee02262/src/nvidia/src/gpu/gp100_vbios_devinit.rs#L120-L160)
refuses this device, as required. The PCI walk only reached a terminal
extent with NPDE enabled. Both maps produced the same DEVINIT description
on the 512 KiB bank and the full 576 KiB read. This is not a second ACPI
or firmware source.

The [Rust check](../tools/gp106_pascal_review.rs) compared both staged
programs, initial data and padding against the source. It also located
the two original BIT I lengths separately. All twelve counts matched
the [C++ direct-word survey](../tools/gp106_saved_window.cpp): DEVINIT
63 blocks, 192 padding bytes, 324 initial words, 22,784 staged data
bytes; PRE_OS 24 blocks, 160 padding bytes, 73 initial words, 512
staged data bytes. Relative to the last **rounded direct** words, the
staged table contains 60 additional bytes (23 nonzero), the last
script word differs in three bytes, and 40 trailing bytes are zeroed.
Both readers refused all six incomplete, extended, altered or repeated
inputs. The original capture was not changed.

Parsing PRE_OS without a v1 interface does not establish that it should
run. Return 77 is intentional even when the **counts** agree. These
are two implementations reading one file, not proof of provenance or
of correct transfer policy. No new GPU command or CUDA result.

#### Nested Surface DEVINIT

**December 29, macOS 24G720. Offline, not a boot driver.** The
[new reader](../gpu/gp106/NestedBank.inc) walks both the public PCI
extents and the internal NVIDIA chain (primary, two E0 records, type
70, then the public EFI image). It requires the complete 512 KiB plus
64 KiB mirrored window, direct pointers into the first E0, the same
BIT i and B versions, separate checksums, and the observed application
and data layout. It rejects overlaps of the two final source words
with the next image, headers, other records and declared BIT tokens.
The [table emitter](../gpu/gp106/DirectWords.hpp) reads both final
words from the original source, with no unaligned integer load. It
issues independent data-mode operations, leaving the 60-byte gap and
40-byte tail untouched. It will not run PRE_OS. The earlier EFI-first
and staged-copy configurations do not select this reader.

From the repository with the project SDKs installed:

```sh
bash scripts/build_gp106.sh nested
# Optional independent implementation and local read-only survey:
bash scripts/build_gp106.sh nested-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested "$BUILD/NestedDriver.o"
```

`NVGPU` is the pinned `drivers/gpu/nvgpu` directory used above;
`BUILD` is the separate object directory printed by the build. Neither
the third-party source nor the artificial pin receives the private file.
On generated input [all 9,775 operations](../tests/gp106_nested_driver.inc)
matched the [nvgpu direct transfers](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L52-L104),
including 5,671 data words. The fixture rejected an undersized instruction
or data memory, 30 structural errors and 144 one-page changes, and stopped
before launching on 36 interrupted writes. The saved-window survey found
the same 63 program blocks and 324/365/4,982 word counts with 60 and 40
bytes skipped. Five invalid variants were refused in memory.

The kernel object matched across Address/Undefined and Thread sanitizer
host builds. The running BootKC resolved all eight imports to libkern;
there is no PCI or user-client entry point in this object. Its separate
[catalog](../gpu/gp106/BankCatalog.cpp) is empty. The survey returns
counts but the actual driver must still reject this capture. No register
write, controller launch, GPU computation, CUDA or NVML test is implied.

The previous extraction of the host-only `ProgramWords.hpp` into
`Devinit.cpp` also stopped `cold-surface` from compiling under `KERNEL`.
The non-nested path now uses the previously qualified staged emitter
in both builds. `bash scripts/build_gp106.sh cold-surface` reproduced
the existing pinned object and all 322 import names without a pin change.

##### Nested PPWR and the observed stopped controller

The same build now also links the [sequencer](../gpu/gp106/PmuSequence.cpp)
with the nested reader into a separate `NestedPmu.o`. Check the object,
including its BootKC symbols, without loading anything:

```sh
bash scripts/build_gp106.sh nested --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-pmu "$BUILD/NestedPmu.o"
```

The [reference reset](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/pmu/pmu.c#L101-L125)
waits for idle; [Falcon idle and HALT](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gk20a/flcn_gk20a.c#L96-L123)
are different observations. The ordinary entry still refuses CPUCTL
0x10. The nested-only `runStopped` models exactly that initial value,
IRQSTAT zero, measured 256/256 block capacities, no activity, pending
external status or interrupt mask, and stable ownership. It validates
the program before any output and samples the controller in both
directions before the [GP106 reset](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/pmu_gp106.c#L50-L83).
It must then observe CPUCTL **zero** with scratch unchanged before
the common replay. The first reset is counted once. A sticky HALT
cannot upload even one word. The two entries share a one-use owner;
one cannot retry the other.

On generated inputs the [fixture](../tests/gp106_nested_driver.inc)
compared four clock policies with nvgpu (9,790 writes with both clocks),
and interrupted 876 writes. The stopped path covered 456 interruptions,
15 initial refusals and 9 changes before and 7 after reset. Only a
model in which reset cleared HALT matched the ordinary transcript.
Address/Undefined and Thread sanitizer builds produced identical kernel
objects, each with eight resolved libkern imports.

**Not a hardware reset result.** No Surface observation establishes
that the bit will clear, that the saved window is trusted, or that the
controller is available for programming. The catalog is still empty,
PRE_OS is rejected, and the nested sequencer excludes generic MMIO
and cold-copy builds. No change to EFI or the installed driver.

##### Nested port

**December 30, 24G720.** The [PPWR port](../gpu/gp106/PmuPort.hpp)
now has a separate `NestedPort.o` target. It uses the same mapper,
power epoch, CPU-only BAR windows, ROM comparison and locked writes as
the earlier port. Only the explicit stopped-DEVINIT grant is accepted.
PRE_OS being *listed* in the ROM is not evidence that we know whether
this card must run it. A normal grant, a request for both programs or
a controller already reporting zero does not select another path.
No retry on the same port. No cold-copy worker or board owner is linked.

```sh
bash scripts/build_gp106.sh nested-port --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-port-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-port "$BUILD/NestedPort.o"
```

The [PCI fixture](../tests/gp106_nested_port.inc) compared 39,152
writes over four clock policies against the pinned nvgpu source.
It refused 160 invalid starts, including one different word in each
of the 144 ROM pages. It stopped on 548 interruptions, including grant
loss at the boundaries of instruction and data runs. The two sanitizer
builds matched the same kernel object with 20 BootKC imports. The
optional private window still goes only to the separate survey process.
The fixture uses generated data; it did not reset, upload to, or run
code on the GTX. This target is not a boot driver, CUDA or NVML.

##### Nested polling

**December 30, 24G720.** `NestedPoll.o` connects the separate stopped
port to the [polling owner](../gpu/gp106/PmuPoll.hpp). It requires a
retained, already-open provider with PCI command 0x402, delivery disabled,
the dedicated mapper and the explicit DEVINIT-only grant. It cannot set
the command, open the device, enable bus mastering or acknowledge a
power transition. A stopped or interrupted poller cannot be reused.

```sh
bash scripts/build_gp106.sh nested-poll --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-poll-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-poll "$BUILD/NestedPoll.o"
```

On the [generated PCI fixture](../tests/gp106_pmu_poll.inc), one
two-clock run took 9,792 writes. The initial nested port integration
also made 517,412 explicit configuration reads and 54,276 calls to
`findPCICapability`. The [polling variant](../gpu/gp106/PmuIsolation.hpp)
compares aligned command/status and capability header/control pairs,
checks the PM location against the bounded capability walk at entry
and exit, and checks its complete header and live PMCSR on each BAR
state check. It also rejects PME status, PCIe errors and pending
transactions. Same write sequence, **478,133 reads and two searches**.
These are call counts, not elapsed time or a measurement of the Surface.

Both sanitizer suites compared 39,152 writes with the pinned nvgpu
reference over four clock policies. Eight additional writes close
the MC and Falcon gates, two per run. The nested checks covered nine
refusals and three interruptions, including a late lookup mismatch.
The shared polling tests checked all 65,536 values of each of four
control/status words, 23 refusals and 33 cutoffs, including concurrent
revocation. Both nested builds matched the same object and 23 BootKC
imports. The original `pmu-poll` build reproduced its existing pinned
object and all 17 imports. The generated input never supplies a board pin. The
optional real window remains in the survey process. No controller
service, boot driver, GPU execution, NVML or CUDA result.

##### Nested PCI decode

**December 30, 24G720.** The isolated [decode owner](../gpu/gp106/PmuDecode.hpp)
can now take a stopped, nested DEVINIT-only approval through the
previous [nested polling](#nested-polling) path from PCI command zero.
It still requires an open provider, matching BAR and mapper, stable
power and a separately supplied approval. It cannot supply any of them.

The only command sequence is `0 -> 0x400 -> 0x402 -> 0x400 -> 0`.
Disable INTx before opening memory decode and close decode first on
return. No bus mastering, I/O enable, interrupt acknowledgement, or
write to the adjacent PCI status register. At each configuration edge
compare the PCI capability walk with the power location reported by the
provider. Repeat at the handoff to polling and at completion. Losing
the device during handoff after an attempted write is **isolated**,
not a clean refusal or permission to write a cleanup command.

```sh
bash scripts/build_gp106.sh nested-decode --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-decode-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-decode "$BUILD/NestedDecode.o"
```

Two builds matched the same object with 26 BootKC imports. Both
sanitizers exercised the [synthetic configuration owner](../tests/gp106_pmu_decode.inc)
with and without MSI-X. Each run completed 9,792 PPWR writes and
four configuration transitions. The four-capability run made 478,287
PCI reads and ten power searches. Tests covered all ten mismatched
searches, two wrong approvals, 30 initial refusals, 48 interrupted
transitions, nine clock cutoffs, shadow changes, failed unmap and
concurrent revocation. The optional saved window was still only input
to a separate survey. No trusted board firmware, PRE_OS, service,
hardware write, VRAM access or GPU computation is implied by the test.

##### Nested post inventory

**December 30, 24G720, host only.** After the programming maps have
been released, the [decode owner](../gpu/gp106/PmuDecode.hpp) can now
supply the [read-only survey](../gpu/gp106/FrameProbe.cpp) with the
**same** device, power capability, generation and exclusive command
lock. Only the closed poller at command 0x402 is eligible. The three
new map requests are for identity, TOP and the capacity register, not
framebuffer data. The owner must park the device before publishing a
result. Unknown engine tables have no capacity, time or domain receipt.
An independent version report from [another Surface Book 2](https://www.reddit.com/r/Surface/comments/bs2c4y/)
agrees on 86.06.62.00.01 and the subsystem, not the firmware bytes.

```sh
bash scripts/build_gp106.sh nested-post --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-post-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-post "$BUILD/NestedPost.o"
```

The address/undefined and thread sanitizer runs matched the pinned
object. All 27 imports resolved against the running BootKC; maximum
static function frame 840 bytes. The four-capability fixture used
480,240 PCI reads and 9,792 PPWR writes. All 79 failed power searches
and 75 interrupted inventory cases withheld the result. The independent
reader still denied the saved window programming authority. No device
service, copy channel, user client, GPU request or CUDA runtime here.

##### Single-word load receipts

**December 30, 24G720, host only.** The optional
[load port](../gpu/gp106/PmuPort.hpp) uses the end of each successful
write and the next complete guard to enclose **one** size and control
check on the stopped Falcon. It checks ownership, command, power, BAR,
identity, shadow and marker again between the two reads. The final
guard supplies the TOP scratch check. No receipt covers another word.
This does not relax the launch, poll, cleanup or post-inventory paths.

```sh
bash scripts/build_gp106.sh nested-load --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-load-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-load "$BUILD/NestedLoad.o"
```

On the generated four-capability case, the two builds issue the same
9,792 PPWR writes in the same order. Reusing checks within each of the
4,032 IMEM and 5,671 DMEM words saves ten PCI configuration reads per
word: 383,210 instead of 480,240, a 20.2% reduction. This is a count,
not a latency measurement. At the first word of either type, 48 injected
interruptions after size or control produced no subsequent MMIO. There
is still no approved board image, live upload, service or CUDA kernel
in this build. It is not a driver in a boot profile.

##### Nested copy route survey

**December 30, 24G720.** The optional, offline `nested-routes` object
connects the single-word loader to the [queue reader](#finding-a-copy-route-after-initialization).
Without a separate idle FIFO lease the four-capability case retains
383,210 PCI reads and 151 maps, with no FIFO access. With the lease,
the [decoder](../gpu/gp106/PmuDecode.hpp) keeps the same blocked bus
master, power capability, device generation and mapper through three
additional read-only mappings. It reports historical candidates only
after PCI command restoration. It cannot reserve or use a queue.

```sh
bash scripts/build_gp106.sh nested-routes --nvgpu "$NVGPU"
bash scripts/build_gp106.sh nested-routes-tsan --nvgpu "$NVGPU" --image "$PRIVATE_WINDOW"
python3 -B tools/gp106_imports.py nested-routes "$BUILD/NestedRoutes.o"
```

Both sanitizer runs found one candidate on the generated table, six
valid exclusions, four refusals before entry and 72 interruptions.
The [lease tests](../tests/gp106_post_routes.inc) also failed all 31
extra power searches and the four final command checks individually.
No interrupted attempt published a candidate. Both objects matched;
27 imports resolved in the BootKC, with an 840-byte largest static
frame. The real window remained a separate, untrusted input. No GPU
hardware request, DMA or CUDA execution.

#### Nested DEVINIT to a copy

The offline `nested-copy` build uses the Surface power callback service
and the [single-use ticket](#one-build-for-initialization-and-copy) with
the stopped nested loader. This is a **different** build from the
read-only route survey. No PFIFO authority passes to initialization.
The generated fixture programs DEVINIT once, never PRE_OS, under PCI
Command `0x402`. After the inventory, return to command zero and verify
restoration before transferring ownership in the same open.

The [copy reservation](../gpu/gp106/CopySession.cpp) checks command 2,
PCI identity, power and the original interrupt isolation on both sides
of the sample. Only the separate copy path can advance to command 6.
The [catalog](../gpu/gp106/BankCatalog.cpp) is still empty. Neither
this build nor a successful parse of a shadow supplies an approved
board image, an assignment or permission to run the GPU.

```sh
bash scripts/build_gp106.sh nested-copy-tsan
bash scripts/build_gp106.sh nested-copy
python3 -B tools/gp106_imports.py nested-copy "$BUILD/NestedCopy.o"
```

**December 30, 24G720.** Both sanitizer variants ran the synthetic
controller and IOKit fixtures. The combined worker completed four
jobs, tested 132 interruptions and used one open per job. Separate
copy tests exercised four spent tickets and 204 interruptions. Fifteen
incompatible feature combinations were refused at compile time. Both
relocatable objects matched; 322 imports resolved in the installed
BootKC. The largest of 370 static frames was 840 bytes. The earlier
`cold-surface` and `nested-routes` builds still passed. No kext was
packaged, and no physical GPU initialization, DMA or CUDA ran.

#### Controller status

##### Wake and Join

**Wake, December 29, 24G720.** A real GTX 1060 returned its expected
GP106 identity. The host pages were released and the cold marker was
confirmed. During the single status lease, both scrub bits were set
in the first pair; the second pair, 1,161 microseconds later, showed
only CPUCTL bit 4. PCI release passed. The cached report was identical.
This is a change between observations, not a measurement of instruction
execution or the time required for initialization.

The [Join](FUSION.md#join) build uses
`bash scripts/build_gp106.sh power-limits`. On a stable isolated
HALT_INTR condition the [status reader](../gpu/gp106/PmuCapacity.hpp)
checks GP106 [IRQSTAT](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L69-L76)
at 0x10a008, never IRQSCLR. Only IRQSTAT zero or bit 4 alone permits a
paired HWCFG read at 0x10a108. Check the interrupt again, then confirm
the original sample in reverse. No ACK, reset, new mapping, firmware
upload or programming authority. This measures **power controller**
instruction and data capacities, not GTX VRAM. Nonzero CPUCTL cannot
be turned into a successful programming check. The two builds matched
byte for byte, with 326 imports. The host tests covered the interrupt
matrix, 1,469 interrupted status accesses, 113 device losses and 1,808
clock reversals. No second physical measurement on Wake.

**Join, December 29, 24G720.** The initial thermal check stopped before
a request. On the subsequent attended check the actual GP106 passed
identity, host memory release and the cold marker. Both memories were
scrubbing on the first register pair. At the second pair, 1,165
microseconds later, the halt flag was set with no pending IRQ. Both
IMEM and DMEM reported **256 blocks of 256 bytes** (64 KiB each).
The lease released PCI; the cached report agreed. No further device
request was made. The PCI summary reported Gen 3 x4. A post-check
bound to the Marvell interface returned HTTP 200 and Apple Bluetooth
remained powered.

The private board readback estimates 63 IMEM and 89 DMEM blocks for
the programs. The two measured capacities clear these lower bounds.
Neither a capacity match nor a halt flag proves that the controller
is safe to program. The repeated board data is not an independent
firmware reference. No firmware was read or executed by this check.
Local preflight accepted the sm_61 cubin but found no macOS CUDA driver
library. No CUDA runtime enumeration, GPU computation, training or
NVML result. Do not repeat this measurement to look for execution.

##### Flow power lines

The [Flow](FUSION.md#flow) candidate uses
`bash scripts/build_gp106.sh power-lines`. It adds two conditional,
read-only fields on the already mapped PMU page. Only the stable
CPUCTL 0x10, IRQSTAT zero case with valid HWCFG can reach the
extra reads. Check [IRQMASK](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L167-L170)
and [EXTERRSTAT](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L455-L462)
at 0x10a018 and 0x10a16c, then confirm the raw values in reverse.
There is no extra delay, mapping, interrupt acknowledgement or
device write in this change. A missing observation differs from a
zero mask and no valid external error. Neither clears CPUCTL.

The release reader pairs the loaded UUID with `state-v14` and
`one-lines-v1`, and rechecks the boot and cached result after parsing.
Two 15.2 SDK builds matched, the previous limits build still matched
its pin, and the new reader compared a synthetic released sample with
the **actual private** saved window. This exercises accounting, not
hardware. The two new fields have not been measured on the Surface.
There is no programming grant, VRAM test, CUDA device or NVIDIA-SMI
support from this change.

##### Compare with a released sample

On the original 24G720 desktop **after** the one attended limits
transaction has released PCI, use an existing private 576 KiB window:

```sh
./orchard gpu-review "$SAVED_BOARD" --cached-power
```

This is an optional comparison, not a reason to repeat a hardware
request. With no option, review remains entirely offline. With the
option, the [observer](../tools/gp106_released.py) reads the loaded
driver list and IORegistry twice, requiring the same boot, service,
build, released PCI state and status words. The [host reader](../tools/gp106_cached.hpp)
checks the old and final observations with the driver's trace decoder
and compares the two memory fields separately. On Join, the remaining
space above the combined estimate was **193 IMEM and 167 DMEM blocks**.
No raw sample or image is installed as a reference. The file could be
from another board. This option always returns 77 and cannot produce
an upload grant, even if both fields fit. Tests cover all 262,144
size combinations, missing or changed publishers, and mismatched traces.

##### Original status reader

[Relay](FUSION.md#relay) replaces the capture payload with
`bash scripts/build_gp106.sh power-state`. The new binary has no ROM
reader or firmware parser. `./orchard gpu-state` checks the cached result
without requesting hardware. Only the attended `--observe --usb` path
can issue one request following identity, host mapping and inventory.
This is still a physical test: temporary PCI memory decode can disrupt
the panel. Require the [Relay precautions](FUSION.md#relay).

The [four-page observation](../gpu/gp106/PowerWindow.inc) checks
identity, cold status, shadow control and the power controller under one
lease. There are no device register writes, resets, polling or firmware
requests. Stop at the first unavailable prerequisite and confirm the
sample in reverse order. Reject changed ownership, PCI state, mapping
aliases, a reversed clock or a 250 ms deadline. Publish a result only
after release. The deadline cannot interrupt a stuck bus transaction.

The [status tag](../gpu/gp106/PmuStatus.h) is separate from all
programming and capacity approvals. It distinguishes reset, code/data
scrub, activity and control flags. The
[GP106 power definitions](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/include/nvgpu/hw/gp106/hw_pwr_gp106.h#L271-L321)
define bit 4 as HALT_INTR, not proof of a halted engine. Only a quiet
sample with both sizes nonzero can report block counts. A quiet result
does not grant ownership. The [host tests](../tests/gp106_status.cpp)
cover 12 classifications, losses of device state and reversed clocks.

**December 29, 24G720, Host.** The fenced status reader completed on the
physical GTX 1060. Identity, host page release and the cold marker were
confirmed. The controller reported **both IMEM and DMEM scrubbing**, also
confirmed by the reverse checks. PCI release passed and the cached report
matched. Reading the cache is not a second measurement. No capacity, idle
or instruction execution can be inferred: the reader stops at the scrub
bits. In particular this cannot distinguish an ongoing initialization
from a controller that stays busy. No reset, firmware transfer, compute
submission or display takeover. Neither CUDA nor NVML is established.

##### Distinguishing a transient scrub

**December 29, isolated build.** `bash scripts/build_gp106.sh power-settle`
produces a separate status driver and matching `request-power` program. It
does not load a driver. The earlier Host binary still makes one paired
observation. Its cached result cannot be used to infer elapsed time.

The [new reader](../gpu/gp106/PowerWindow.inc) keeps the same PCI open,
four read-only pages, power generation, original 250 ms deadline and
one-use grant. Only a confirmed scrub permits a second pair, after at least
1 ms. Only a continuing scrub permits a third, at least 10 ms from the
first pair. The 10 ms comparison point is informed by the
[upstream Falcon wait](https://github.com/torvalds/linux/blob/master/drivers/gpu/drm/nouveau/nvkm/falcon/gm200.c#L132-L143);
this is **not** its reset sequence. The request thread sleeps in at most
twelve one-millisecond increments; a delayed scheduler can miss the
deadline. The deadline cannot interrupt a blocked transaction.

The [settle checks](../gpu/gp106/PmuCapacity.hpp) reject new scrub bits,
changes within a pair, changed DMA configuration and a reset during the
wait. Only after release can the client read a typed [trace](../gpu/gp106/PmuStatus.h)
with the prior classifications and elapsed microseconds. A final scrub
means only that the sampled bits were still set. It does not imply a
permanent fault or allow writing the Falcon.

Two independent 15.2 SDK builds matched byte for byte, including the
client. All 325 prior imports were retained; the only addition was
`IOSleep` from the IOKit KPI on 24G720. Both sanitizer runs covered
completion, partial progress, stalled time, reversal, preemption, removal
and a new reset. The status fixture rejected 1,261 injected access losses
without later PCI calls. The XML and binary registry tests rejected stale
policy and absent, malformed or incoherent traces. These are host tests,
not another physical GPU sample, CUDA execution or an NVML implementation.

##### Interrupted access

**December 27, isolated build.** The old host status fixture found
4,230 further PCI calls after 846 out of 940 injected state losses.
An expired entry still made nine PCI calls. The overall operation could
ultimately reject a result but do more work in the meantime. This
measurement predates instrumentation of the three PCI address getters.
It does not identify the cause of a panel blackout.

`bash scripts/build_gp106.sh power-fenced` builds a separate candidate.
The [configuration reader](../gpu/gp106/PCIState.hpp) validates the
lease between individual config reads, PCI address queries and power
capability lookups. The inventory and status readers also check the
monotonic clock and the same power generation. The
[identity guard](../gpu/gp106/IdentityFence.hpp) separates normal
requests from undo of a command change under the original open.
After a deferred notification, only timely cleanup of that change is
eligible. Expiry, removal or a retired owner stops further access.
Neither this guard nor a deadline can cancel an in-flight transaction.

Host fixtures cover 345 identity interruptions, 897 inventory losses,
1,261 status losses and 1,552 clock reversals. No subsequent config
access was observed after lease loss in the inventory or status tests.
The earlier released Relay status payload remains separate. See the
[combined rehearsal](FUSION.md#combined-rehearsal). No new physical
observation, firmware execution, CUDA device or NVIDIA management API.

##### Single-open power visit

**December 27 follow-up, still isolated.** The service now retains both
objects from enrollment until confirmed cleanup. The caller still owns
its references across the calls and must finish even without a receipt.
An on-state callback pair can arrive while registration is returning.
It cannot authorize inspection before registration succeeds. The
250 ms budget starts before registration, includes the wait, and is
not renewed by the first read. Refuse a missing or expired receipt or
backward clock. An unconfirmed cleanup retains the pins.

Eight additional [registration cases](../tests/gp106_power_visit.cpp)
cover early notifications, failed registration, invalid flags,
expiration, clock reversal, duplicate completion and off-gate cleanup.
Both sanitizer runs passed. Two builds were identical and the original
307 boot imports resolved. Work does not enumerate the GTX; these
are not physical status readings, GPU execution or CUDA results.

**December 27, 2026. Kernel object only.** Ordinary macOS still reported
no 10DE:1C20 endpoint. A separate [IOKit service](../gpu/gp106/PowerVisitService.cpp)
now tests the cold controller in [one open](../gpu/gp106/PowerVisit.cpp)
instead of first opening the device for identity, training memory and
engine inventory. This does not replace the evidence those operations
provide. In particular the result is not a DMA, engine or boot grant.

The serialized owner must hold the service and its provider. The kernel
requires 24G720, the existing audit markers and a new, **absent** power
visit marker. There is no matching personality, user client, boot entry
or automatic request. After enrollment, a matching provider must report
the same on-state transition in both callbacks. [XNU queues power
interest](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOServicePM.cpp#L1268-L1308);
registration alone does not prove the GPU is on. An already powered GPU
may never deliver the pair. Do not request sleep or toggle power to
force it. A registered owner must finish even without a receipt; this
withdraws interest without touching PCI configuration.

Once admitted, require the original private device mapper, idle PCI
command, D0 and verified 16 MiB physical BAR. Temporarily enable PCI
memory decoding, **not bus mastering**. Map four read-only pages.
Check the exact chip ID, cold marker and shadow state before reading
the controller. Inside the synchronous status comparison, an intact
post-check can serve as the next pre-check, with a fresh lease and PCI
check before each read. The 250 ms observation deadline includes open
and final readback. It cannot cancel a stuck bus transaction. Cleanup
after notification is limited to an owned restore and the existing
bounded acknowledgement protocol. A failed cleanup or deregistration
requires retaining the owner. Do not retry the observation.

```sh
bash scripts/build_gp106.sh power-visit
python3 -B tools/gp106_imports.py power-visit "$BUILD/PowerVisitDriver.o"
```

Use the build directory printed by the first command. Two builds matched
byte for byte, including 308 resolved imports on the installed kernel.
The visit now compares BAR0 with its retained physical address immediately
before and after enabling decode, after restoring the command, and after
close. Four address-change cases include a transient relocation that
disappears at close. No stale sample is published. This does not identify
the cause of prior panel blackouts.
The [host tests](../tests/gp106_power_visit.cpp) covered 23 service
scenarios, 910 removals, 910 power interruptions and 1,188 clock faults
under ASan/UBSan and TSan. The quiet fixture went from 1,226 to 906
instrumented PCI accesses, not a measurement of hardware latency.
The earlier power-fenced build reproduced its pinned executable and
personality. No register, VRAM or CUDA result from physical hardware
on this boot. The [system-file hold](references/STALLS.md#after-maintenance)
still applies.

**December 27, HCI follow-up.** The live status driver reported
`state-v11`, waiting for identity. The non-requesting client recognized
the observer. No released result was present. Do not treat those states
as an executed power query. No PCI command was sent during this check.

In the separate single-open object, the serialized owner now polls for
a pending, ready or refused receipt. A clock reversal or expiration while
waiting or after confirmation cancels the transaction permanently. The
first hardware deadline check uses the last successful poll as its floor,
not just the earlier callback timestamp. Even a refused poll still requires
`finish` for an enrolled provider. A delayed callback pair and five clock
faults passed under both sanitizer configurations; rejected cases did not
open the fixture device, read its status or change the output. Both objects
matched, with the same 307 boot imports. No changes to a loaded kext,
no GPU instructions executed and no CUDA or NVML result.

**December 28, single-open worker.** The isolated service now runs
enrollment, waiting and cleanup in one call outside the provider's work
loop. It sleeps for 1 ms between polls, with a separate 250-sleep cap
if the clock stops. Loss of the owner or provider cancels the wait.
A reversed clock or expiry through deregistration withholds the result.
The deadline cannot interrupt blocked hardware.

Ten additional worker cases passed under ASan/UBSan and TSan, alongside
the removal, power and clock fault sweeps. Two builds matched. All 307
previous imports retained their providers; the only addition was
`IOSleep` from the IOKit KPI. The 308 imports resolved against 24G720.
This object was not loaded or included in [Combo](FUSION.md#combo).
No physical status result, GPU workload, CUDA or NVML support follows
from these checks.

**December 28, release timing.** The serialized power visit now carries
the last successful PCI release timestamp into the service cleanup.
Previously a small regression between the final read and deregistration
could remain later than the initial worker poll. A new one-tick rollback
test withholds the sample even when all resources were released. Eleven
worker cases and the fault sweeps passed under both sanitizer builds.
Two kernel objects matched and retained the same 308 verified imports.
This remains an isolated build. The Combo and Twin boot drivers are
unchanged; neither the link speed nor mapped BAR sizes are a compute test.

#### Peer board copies

**Historical route: [Steady](FUSION.md#steady).** This diagnostic
was available without a preboot reader. Before the full USB check the
host identifies the actual loaded station, camera and board helper.
The live path verifies the recovery pair twice and checks the Work and
selected desktop payloads and all menus. Under the shared hardware lock
it requires the same boot, camera and driver identities and checks the
desktop bundle again. It never substitutes a remembered Kingston path
or the archived Peer entry for the loaded driver. A stale match stops
before board submission. This is not a GTX programming or training path.

The [capture helper](../gpu/gp106/request_capture.m) now pins the video
registry identity and output owner. Immediately before and after each
of the four requests it checks for an unlocked foreground session and
an idle [video service](../gpu/gp106/CaptureVideo.h) with no client or
armed exposure. A newly active call, missing service or changed identity
stops the sequence. These are samples, not a lock against a camera
opening during an in-flight request. Close video apps first. The kernel
driver and its request budget are unchanged.

**Physical Peer attempt, December 21:** the USB status record passed
length, checksum and repeated readback. Firmware provided no cached
ROM (zero payload). The optional [reader](../tools/gp106_efi_cache.cpp)
returned `EFI_NOT_FOUND`, which GRUB displayed as `r = 14`. This is not
a result from the later macOS board reader. [Run](FUSION.md#run) omits
the EFI program completely and keeps the attended macOS path. Do not
provision the slot again. No new board image or GPU execution yet.

The user helper asks for a single property, not an enumeration.
[IOKitLib](https://github.com/apple-oss-distributions/IOKitUser/blob/main/IOKitLib.c#L2364-L2432)
uses the binary property request on this path. The matching
[XNU source](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOUserClient.cpp#L3721-L3817)
supports an out-of-line result larger than the initial buffer. Its
[compatibility wrapper](https://github.com/apple-oss-distributions/xnu/blob/xnu-11417.140.69/iokit/Kernel/IOUserClient.cpp#L3408-L3417)
dispatches to the named property getter. The window is not supposed to
appear in a dump of all properties.

The [transport test](../tests/gp106_report.m) on this Mac round-tripped
a generated 576 KiB data object through both binary and XML IOKit
serialization. Changing only the last input byte made both comparisons
fail. This covers the user-space codecs, not kernel copyout, the USB
firmware cache or a physical board read.

**24G720, original GP106 A1, opt-in Kingston only.** The goal is a
private source for comparing the firmware ranges in the [One board
result](#one-board-comparison), not permission to run them. Neither path
flashes the ROM, writes a boot variable or accepts a caller-supplied
hardware address. A byte-for-byte repeat proves consistency, not
provenance. The operating system still has no GTX compute service.

1. The [firmware reader](../tools/gp106_efi_capture.inc) uses the
   existing PCI I/O RAM cache and the filesystem of the loaded image.
   It requires a USB device path and an exact, preallocated
   `SB2ROM.DAT` on that volume. The [host command](../tools/gp106_capture.py)
   verifies the Kingston and the published Peer entry, then creates a
   590,336-byte slot **once** with exclusive creation. Only an armed
   marker and otherwise zero file is eligible. A missing or invalid slot
   is not created, resized or repaired by firmware.
2. Only a repeatable Surface metadata match can include ROM bytes. The
   other recorded outcomes carry no payload. The reader flushes and
   compares the file after writing. The host checks length, CRC, status,
   signature, zero padding and two reads. The CRC detects torn writes;
   it does not identify firmware. A completed slot survives another boot.
   The **FAT copy is not private from anyone holding the drive**.
3. The optional macOS [capture target](../gpu/gp106/BoardCapture.hpp)
   reuses One's attended identity, 12 **host** pages, inventory and
   double-read sequence only when a complete USB image is missing.
   It requires the clear initialization marker, already disabled shadow,
   two matching 144-page passes, exact extension signature, family,
   optional product word, version, 2/1 tails and 63/89 bounds. It does
   not reopen the BAR for PMU samples. A match remains unrecognized by
   the ordinary firmware loader.
4. After unmap, decode restoration, provider close and owner checks,
   the driver copies the image, wipes scratch, and checks the final
   power transition before making the copy available. No ROM property
   is inserted in the registry. The [foreground helper](../gpu/gp106/request_capture.m)
   must be the same privileged task and PID and fetch once within ten
   seconds. Power change or detach cancels the handoff. The registry
   getter cannot trigger a read. The helper checks the digest and writes
   only to an empty, private regular file opened by the signed-in user;
   [host readback](../tools/gp106_board_copy.py) checks the digest and
   release again before publishing a local `board.rom`. Before recording
   a pending test, the host verifies the empty output, open mode, single
   link, owner, permissions and available space. It keeps the descriptor
   open while verifying file identity, full length, private permissions
   and content before and after publication. An interrupted request is
   not a retry opportunity. A full-volume preflight failure is different:
   the helper has not submitted a hardware request.

On the original checkout **before** the first [Peer boot](FUSION.md#peer),
after publishing the new entry:

```sh
./orchard gpu-rom --usb "$KINGSTON" --provision
```

After that boot, confirm the current Kingston mount. Read the result,
then copy a positive result to an owner-only folder under `private/`:

```sh
./orchard gpu-rom --usb "$KINGSTON"
./orchard gpu-rom --usb "$KINGSTON" --save
```

**Only if the full cache is absent:** with the recovery drive verified,
work saved, the Surface screen visible, base and charger connected,
independent en1 primary and both camera lights off, use the local
Terminal. A GTX request has previously coincided with a black panel.
Do not run unattended or while typing into a remote session.

```sh
sudo -v
./orchard gpu-rom --usb "$KINGSTON" --board
```

The helper confirms before issuing hardware requests; no automatic
command runs at login. A blocked or partial result is not a ROM.
Do not repeat a failed transaction. Never publish a slot, image or
private digest. Compare successful results offline as described below.

**Tests, December 21.** The two independent capture builds matched.
All 328 kernel imports resolved on this build. The host fixtures cover
the last changed word, release faults, wrong metadata, expiry, duplicate
claim and cancellation races. For the virtual boot command above, add
`--capture --peer-boot "$MOD_ARCHIVE" "$UBUNTU_BOOT"` to the geometry
and packing test with QEMU. Missing reader, missing device, short cache,
generated 512 KiB and repeat boot all reached OpenCore. No physical
image, engine start, GPU completion, NVML or CUDA result is implied.

#### Compare a saved driver cache

For a privately saved cache, the [offline comparison](../tools/check_gp106_vbios.py)
uses the same strict and survey readers as the wireless boot, without
needing a firmware SDK. On macOS with the developer tools:

```sh
python3 -B tools/check_gp106_vbios.py --shadow --image "$SAVED_ROM"
```

For the **macOS board copy only**, keep all 576 KiB and run:

```sh
./orchard gpu-review "$SAVED_BOARD"
```

Use a regular private file owned by the current user, not a link. The
small [standalone reader](../tools/gp106_saved_window.cpp) builds with
the local developer tools. It reads only that copy, not PCI, the USB
or the network. A zero exit requires the historical Surface metadata,
consistent versions, 63/89 block estimates and no detected packing
conflicts. That is stricter than the legacy survey, not an approval to
execute firmware. Run the longer survey separately for comparison:

```sh
python3 -B tools/check_gp106_vbios.py --shadow --board-window --image "$SAVED_BOARD"
```

This option never supplies a missing byte. If the final 64 KiB repeat
the beginning of a 512 KiB image, all 65,536 bytes must agree, and the
first 512 KiB cannot themselves be two identical halves. The diagnostic
then bounds both readers to the first bank, so a record cannot cross
into the repeated header. A non-repeating window follows the full
chain checks. A separate second header with different bytes is refused.
An ordinary cache check does not opt into this interpretation.

Both saved-image checks now print the independent BIOS record status
and specific transfer concerns from the same packing code as the preboot
reader. An unavailable comparison is not a zero-conflict result. The
exit status still describes **only** agreement with the historical
estimate. It never selects a bank for the GPU. Five generated 512 KiB
banks with repeated prefixes passed; five shorter periods and 35 changes
in the repeated bytes failed.

**PRE_OS partial words.** The [GP106 uploader](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L53-L74)
reads a whole final word from its source; the Orchard host model
supplies zero for missing bytes. The offline and uninstalled cold
readers now flag a misaligned PRE_OS data origin, nonzero tail or
rounded end beyond the stored program, even when the next object
starts with zeros. The byte range is relative to that program's
[descriptor](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L564-L576),
not the end of the whole aperture. Eight generated matching windows
passed and eleven negative cases were refused. The two host builds
produced the same 20 objects. The Run capture driver is unchanged;
neither the EFI reader nor that driver executes PRE_OS.

This reads an existing **regular file** only. No PCI access, live
registry lookup or firmware upload. The source can be a previously
saved display cache, including one from an already running Nouveau
installation. Linux [prints its in-memory copy](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nouveau_debugfs.c#L35-L44)
as `vbios.rom`, using [the cached size](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nouveau_bios.c#L1895-L1905).
The PCI [shadow reader](https://github.com/torvalds/linux/blob/v6.12/drivers/gpu/drm/nouveau/nvkm/subdev/bios/shadow.c#L48-L100)
can fetch header-sized ranges and stop at the last image. Do not
assume a complete backing ROM or an independently trusted source.
There is no need to switch Linux drivers or reboot for this command.

The strict reader must refuse the product mismatch. Only the separate
survey reader compares the Surface chain. The command never extends
the input. A declared span beyond the file fails even if the private
chain fits. A complete short chain may produce a metadata report,
but never a bank count or sizing. Only 512 or 576 KiB permit estimates.
Exit 0 requires agreement with the historical **63/89 estimate**, not
measured memory, provenance or permission to start the PMU. Exit 77
means no such comparison was confirmed. Neither result authorizes an
installation. Do not publish a saved image.

With no `--image`, the same command tests generated inputs only. Add
`--reference "$NOUVEAU"` for a comparison against the pinned Linux
v6.12 readers on those fixtures. The tests cover one to five E0 banks,
five short chains, eleven complete windows and 36 refusals. Linux
code is never given a user's ROM. A separate host check passed a
generated 63/89 case through the command input and rejected an
oversized image, a differing estimate and three shorter samples.

On 2026-12-21, a read-only search across 253 installed Windows
Surface and NVIDIA package files, Windows firmware and Ubuntu GP106
firmware files found no literal PCIR or NPDS header with vendor
10DE and product 1C00 or 1C20. That does not exclude compressed or
otherwise packaged data. No independent physical cache was obtained.

**December 29, installed packages only.** As a follow-up to the
[Microsoft firmware inventory](https://www.microsoft.com/en-us/download/details.aspx?id=56261),
read both installed Surface UEFI capsules (394.651.768 and 394.779.768)
from the Windows volume. Parsed firmware volumes, including nested
volumes, exposed 274 and 275 files respectively (919 and 923 sections).
A separate in-memory check covered 300 entries of the NVIDIA add-on
installer and 340 members of its nested Samples, NvContainer and NvCpl
archives. Two Visual C++ redistributables were not expanded recursively.
Neither search found the NVIDIA PCIR/NPDS vendor markers, BIT signature,
GP106 string or the expected version string. This is limited to the
payloads inspected; it does not exclude other encodings or firmware in
another device. No installer was run, material published or alternate
board identity accepted. The saved image remains a single source.

#### Compare a saved Surface extension

The strict expansion reader rejects a present BIT i v2 product of zero.
An absent or short field is not the same observation. The numeric word
is interpreted as in [envytools](https://github.com/envytools/envytools/blob/master/nvbios/info.c#L46-L57);
do not substitute the old [BIT B](https://nvidia.github.io/open-gpu-doc/BIOS-Information-Table/BIOS-Information-Table.html)
board ID for it. The old One signature does not determine the number of
homogeneous E0 records. Count them in a separate reviewed source first.

If you have an independent local reference and its trusted digest, run
the offline comparison with the reviewed E0 count (1 to 5). Choose
`--reference-bank` instead for a 512 KiB bank with a hypothesized 64 KiB
repeated tail. Do not upload the file or its digest.

```sh
python3 -B tools/compare_board.py --offline-surface "$E0_COUNT" --reference-rom "$KNOWN_BOARD_ROM" --reference-sha256 "$APPROVED_SHA256"
```

The [comparison](../gpu/gp106/BankAgreement.inc) requires the 1C20
primary, EFI span, 1C00 extension chain, terminal NVIDIA image, version
and OEM, an explicit zero, two- and one-byte table and script tails,
and unambiguous addresses. Both ordinary readers must still refuse.
Success means only the host computed lower bounds on memory requirements;
no programming layout, byte offsets or firmware payload leave the reader.
This command does not contact the GPU. It is not a way to enroll a ROM.

On 24G720, two reference parsers agreed on 150 **generated** structures,
including examples reproducing the 63/89-block estimate, with 1,020
negative checks. The command accepted full and repeated-bank fixtures
and refused the wrong count; strict mode rejected the same long zero
record. The cold job object retained its original hash and 34 imports.
There is still no independent physical reference or demonstrated GPU
execution.

#### Checking both BIOS version records

**2026-12-21, offline and non-boot cold worker only.** The two cached
macOS PCI snapshots had no ROM property or large data block at the
GTX or RP05 service. The corresponding device-tree branch had no large
property either. These are observations about this boot, not the
contents of the card or the preboot cache.

Orchard reads the lowercase `i` information token.
[NVIDIA's BIT specification](https://download.nvidia.com/open-gpu-doc/BIOS-Information-Table/1/BIOS-Information-Table.html)
also describes a separate uppercase `B` record, BIOSDATA.
[nvgpu](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/common/vbios/bios.c#L361-L371)
uses a fixed 22-byte read for that record. The
[bank reader](../gpu/gp106/BankAgreement.inc) now checks both version
and OEM bytes when `B` is present. It requires a single version 1 or 2
record covering the entire read, in the primary image, disjoint from
the other parsed regions. Neither record can substitute for the other
or establish board identity. Missing `B` supplies no corroboration.

The [generated comparison](../tests/gp106_directory.inc) checked two
record revisions and both aperture sizes. Four matches passed. Flipping
each bit of the five BIOSDATA version bytes in turn gave 160 mismatches
between nvgpu and the unchanged information record. The reader also
refused 128 malformed or ambiguous records.
The same checks with the Surface's zero product and partial words never
yielded a programming layout. Only well-formed generated images entered
the unbounded upstream parser. Both cold-bank sanitizer builds produced
the same non-boot object. Only the VBIOS unit changed; all 34 imports
matched the installed kernel libraries. No firmware was obtained or run.

#### Comparing DEVINIT transfers

**Host only, 2026-12-21.** `--offline-surface` now also reports categories
of possible disagreement: word tails in the primary, data alignment,
status word, source pointers, table span and short instruction or data
transfers. This uses the bounded Orchard reader alone. A missing concern
is **not** evidence of board identity, free PMU resources or a safe load.
An unexpected image still produces no report. The ordinary check is
unchanged. No independent image was available on this Surface.

The distinction matters for the two- and one-byte final words observed
on One. [NVIDIA's GP106 path](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L52-L71)
reads whole source words. Orchard zero-fills the unused bytes.
[nvdriver's packer](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L443-L596)
uses the distance between table and script destinations, separate
source pointers and a clear at boot status + 8. Its
[GP104 caller](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/kernel/devinit_bringup.rs#L770-L799)
stages the reported sizes, not all scratch space. Do not transpose a
GP104 result to this mobile GP106. Confirm the end of every transfer,
not just a total byte count or allocation size.

To compare these behaviors, use the pinned Nouveau and linux-nvgpu
sources as above plus nvdriver at `e4159100d7148f62c53b6d48fc6e8174446b7f57`
and a local Rust compiler (tested with 1.77.2). From that checkout only
`src/nvidia/src/le.rs` and `src/nvidia/src/gpu/vbios_devinit.rs` are
needed. This [test](../tests/gp106_nvdriver.inc) accepts generated inputs
only. It checks both source digests and builds just a parser and packer
with a [temporary Rust adapter](../tests/gp106_nvdriver.rs). It does not
build or load a Linux driver.

```sh
python3 -B tools/check_gp106_vbios.py --reference "$NOUVEAU" --nvgpu "$NVGPU" --dmem-words --nvdriver "$NVDRIVER"
```

The three paths agreed over the directly written bytes in 12 control
cases. All 180 deliberate differences were detected. The separate
Surface reader classified 128 combinations, including transfers shorter
than their addressed data. Four generated full/bank command-line reports
passed and twelve mismatched combinations returned 77. The reviewed-bank
kernel object and all 34 imports were unchanged. No PMU, VRAM, CUDA
or NVML execution follows from these comparisons.

#### Comparing sources before the transfer

The same `--nvdriver` command compares the **addresses** of code, data,
tables and scripts. A staged payload can match byte for byte even when
its source differs. [nvdriver's image map](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L261-L307)
can locate the first extension from the primary and EFI lengths without
validating the subsequent NVIDIA NPDS chain. Its [DEVINIT interface](https://github.com/nvdriver/nvdriver/blob/e4159100d7148f62c53b6d48fc6e8174446b7f57/src/nvidia/src/gpu/vbios_devinit.rs#L440-L456)
supplies table and script pointers. The direct path takes them from the
BIOS initialization token. Neither correct bytes nor a matching offset
confirms the product ID.

On 240 generated Surface-shaped images, the Rust reader agreed with
Nouveau and nvgpu on code and data across three EFI lengths, both
public last-image values, one through five E0 records and both PRE_OS
variants. The tables and scripts matched by content in all 240. Only
60 also matched by address. All 180 redirects to identical copies in
the extension raised the separate `sourcePointers` concern. No case
produced a programming layout. This does not resolve the Surface's
physical ROM identity or change any firmware used by the machine.

#### Surface cold service

**2026-12-21. Development only, not in Ready or daily startup.**
[envytools](https://github.com/envytools/envytools/blob/master/nvbios/info.c#L370-L371)
only prints the auxiliary product word for a nonzero BR02 value. A
present zero is not a second PCI identity. It does not vouch for a
board image either. The ordinary bank reader still refuses this case.

```sh
bash scripts/build_gp106.sh cold-surface
bash scripts/build_gp106.sh cold-surface-tsan
python3 -B tools/gp106_imports.py cold-surface "$BUILD/ColdSurfaceDriver.o"
```

Use the build directory printed by the script. This target compiles the
whole [cold service](../gpu/gp106/ColdService.cpp) with a separate
[empty catalog](../gpu/gp106/BankCatalog.cpp). A generic pin cannot
select it. There is no live enrollment. Only the host fixture has a pin.
In addition to a complete reference digest, exact mirror where applicable,
primary 10DE:1C20 and EFI checks, this path requires homogeneous 1C00
extensions, a zero terminal, an explicit zero in BIT i v2, an independent
B version matching 86.06.62.00.01, the observed 2/1 tails, both 63/89
block estimates and no source or packing conflict. It still requires
the ordinary reader to reject the image. These are conservative test
conditions, not claims that all the fields exist in this Surface's ROM.

On generated inputs, four cases passed and 72 newly digested conflicts
failed. A change in any of 144 pages failed. At the model's memory
limit both programs completed in 10,034 operations. Removing one block
of either kind refused the sequence before its first operation. The
combined service completed four host jobs through copy. Both sanitizer
builds produced the same object. Its 322 imports resolved on 24G720.
No service was packaged or loaded.

An in-memory check of three installed Windows NVIDIA archives, including
nested 7-Zip members and 62 SZDD expansions, found no matching primary,
E0 or BIT marker. This does not rule out unrecognized compression or
fragments. Separately, the installed Ubuntu GP106 engine files still
matched the 15 expected digests. They are not the board image. No
independently approved board image, hardware transfer or CUDA run yet.

#### Comparing a Run capture with the cold reader

The diagnostic window from [Run](FUSION.md#run) is not a reference.
With no independent reference, use only the metadata survey above.
If a separately reviewed reference, digest and E0 count are available,
the [host comparison](../tools/compare_board.py) can now check a saved
private window on **any boot**, without reopening the device:

```sh
python3 -B tools/compare_board.py --captured-window "$BOARD" \
  --reference-bank "$INDEPENDENT_BANK" --reference-sha256 "$REVIEWED_SHA256" \
  --offline-surface "$COUNT"
```

Use `--reference-rom` instead of `--reference-bank` for an independent
576 KiB image. The capture must always contain 576 KiB. The 512 KiB
case compares the last 64 KiB against the reference prefix, never fills
it in. A second check uses the complete capture and independent pin on
stdin in the sanitizer build of the cold Surface parser. No service,
memory-transfer code or executable firmware is linked. The built-in
catalog remains empty. Two files alone do not prove provenance.

On 24G720 both generated cases matched; changes to the first byte,
byte at 512 KiB and last byte in each were refused. Altering the B
version and recalculating both the checksum and pin still failed.
The cold service object matched 322 imports. This did not test an
actual board image, installed memory capacity or NVIDIA computation.

#### Comparing a saved nested window

The generic cold Surface reader assumes a different image order.
For the [nested chain](#nested-surface-devinit) the host tool has a
separate explicit mode, with exactly two E0 images. It never falls
back to the other parser after a rejection.

```sh
python3 -B tools/compare_board.py --offline-nested --captured-window "$BOARD" \
  --reference-bank "$INDEPENDENT_BANK" --reference-sha256 "$REVIEWED_SHA256"
```

Use `--reference-rom` instead for an independent 576 KiB reference.
The capture, reference and pin have the same requirements as above.
The host-only reader checks the complete window with the same
[nested structural checks](../gpu/gp106/NestedBank.inc) as the
driver. It returns only agreement, not a parsed program, and cannot
authorize an upload. A matching reference must come from outside the
capture. Do not use two copies from the same acquisition.

The [generated comparison](../tests/gp106_saved.py) exercises the
compiled reader with both lengths, the wrong chain and a changed B
version with repaired checksums and recomputed pin. The nested
catalog remains empty. No independent board reference or successful
execution on a GPU is implied.

#### Transfer coverage at the Surface bounds

The physical One result estimated **63 instruction and 89 data
blocks**, not the origins or lengths of individual sections. To
exercise this distinction, the same `--nvdriver` comparison now
constructs 63 layouts with those high-water marks and the observed
two- and one-byte tails. It varies instruction origin, padding and
the gap between DMEM data and the first table. The contents, including
all table locations, are generated. These counts are not probabilities
or a measurement of what the Surface stores.

Orchard's direct write sequence matched NVIDIA's GP106 port transcript
in all 63 cases. One block less in either array was refused before
the first operation. The Rust packer's scratch bytes agreed where
direct writes occurred, but its reported sizes reached the final word
of both regions in only 12 cases. In nine of those, the contiguous
transfer also covered an interior region the direct sequence left
untouched. Only three covered both ends without that difference.
Zero-filled scratch space is not evidence of a prior DMEM value.

The offline comparison now flags **gap before tables** independently
of **data transfer**. It rounds up the last direct word before deciding
whether a hole remains. A four-byte hole counts even if the whole
image fits the rounded transfer size. The matching Surface-shaped
variants of these cases returned no programming layout. The comparison
does not register a firmware image, change the kernel acceptance rules
or access a PCI device.

#### Transient completion during controller startup

The [GP106 firmware sequence](https://github.com/OE4T/linux-nvgpu/blob/25bddffbfa3c9716111aa6971e4e75046ad3ce6c/drivers/gpu/nvgpu/gp106/bios_gp106.c#L77-L135)
checks for a halt and a completion marker. In our previous host test,
one could appear, disappear, then be observed again before the deadline.
No intervening clear or reset by this worker explained that transition.
The [replay](../gpu/gp106/Devinit.cpp) now rejects loss of either signal
during polling. The [port](../gpu/gp106/PmuPort.hpp) also observes TOP
on each existing guard read, refusing an early marker before launch or
a falling marker between explicit samples. There are no new device reads,
writes, retries or extensions to the deadline.

The [four replay cases](../tests/gp106_devinit.inc) and [four port
interruptions](../tests/gp106_pmu_port.inc) stop before a halt clear or
second program. The original code failed both new tests. Two builds of
all 13 affected relocatable objects matched byte for byte. Their
undefined symbols and largest static stack frames were unchanged, and
the individual import checks passed against 24G720. This is a host
result, not evidence of a transient on this GTX. There is no qualified
board image, live launch, NVIDIA result or change to an installed driver.

#### Readback after controller completion

`pmu-post` is a separate **host experiment and relocatable object**.
It is not in the Kingston or normal boot. A firmware completion flag
does not show that the graphics, copy and memory domains are ready.
The [cold worker](../gpu/gp106/PmuDecode.hpp) now has a variant that
checks the resulting state before closing PCI memory decode. The
independently approved board image is still required. Nothing here
produces that image, runs a kernel or establishes CUDA support.

1. Finish polling, mask the interrupt routes and surrender the programming
   mappings. Do not carry write authority into the survey. Keep the
   original PCI capability snapshot, provider, generation and deadline.
2. With Command still `0x402` (bus mastering off), use fresh read-only
   mappings for identity and TOP. Require the **same** posted marker
   observed by the polling worker, with both pending words and both
   interrupt routes clear. Recheck the binding across each mapping and
   read sequence. No lock spans an IOKit map or unmap.
3. Use the [inventory reader](../gpu/gp106/InventoryProbe.inc) to check
   engine registration and enable words twice. A stable incomplete table
   or disabled memory path can return `UnknownTable` **without** mapping
   the capacity register. Only an eligible path can read that third page.
4. Publish the survey only after the original command has been restored
   and verified. On ambiguous state, leave the caller's output untouched
   and require isolation. A complete survey is history, not permission
   to allocate VRAM, start DMA or submit work.

The [synthetic tests](../tests/gp106_pmu_post.inc) include changed words
between reads, mapping aliases, lost ownership, expired time, revocation,
reduced capacity and the two incomplete cases. They deliberately keep
the command and controller writes observable on the host. These are not
measurements of installed memory.

```sh
bash scripts/build_gp106.sh pmu-post-tsan
bash scripts/build_gp106.sh pmu-post
python3 -B tools/gp106_imports.py pmu-post "$BUILD/PmuPostTrace.o"
```

Use the second build's directory as `BUILD`. The post object adds
the two stack-protection symbols and the registry ID getter to the
cold worker's import set. Check the object, all 23 symbols and their
providers separately from the host tests. The post build explicitly
uses strong stack protection even after the inventory reader started
using the caller's table instead of a second 256-byte stack buffer.

#### Finding a copy route after initialization

The [route survey](../gpu/gp106/PostRoutes.hpp) is an optional,
**non-boot** extension of `pmu-post`. A caller with separate authority
to inspect PFIFO supplies a distinct, aligned generation word kept
alive throughout the call. Without that word there is no PFIFO read.
There is no source of that grant in the USB driver.

* Keep PCI Command at `0x402`, with bus mastering off and interrupt
  delivery masked. Recheck pending and routing words without clearing
  events. A complete memory survey with stable enable words is required
  before opening the additional read-only window.
* Compare two new snapshots with each other and with the preceding TOP
  and power observations. Exclude shared reset, interrupt or fault
  domains, ambiguous or shared queues and disabled paths. A valid
  observation can return **zero** candidates.
* Publish the private candidate set only after verified command
  restoration. It is historical evidence. It cannot reserve an engine,
  map a channel slot or authorize DMA. A later transaction still needs
  fresh observations and an independent assignment.

```sh
bash scripts/build_gp106.sh pmu-routes-tsan
bash scripts/build_gp106.sh pmu-routes
python3 -B tools/gp106_imports.py pmu-routes "$BUILD/PmuRoutesTrace.o"
```

On 24G720 both sanitizer runs completed the
[fixture](../tests/gp106_post_routes.inc): one candidate, six exclusions,
four refusals before entry and 72 interruptions. Two builds of the
relocatable survey matched, with all 24 imports checked against the
installed kernel collection. The largest of 111 static stack frames
was 840 bytes. Rebuilding without the extra survey preserved the
original `PmuPostTrace.o` digest. No controller operation was issued.

#### From initialization to a host copy

A successful power-controller run does not establish that a later copy
will use the same GPU or mapper. The private [record](../gpu/gp106/AfterInit.hpp)
links two **non-boot** builds. It can reject an independently authorized
job, never issue one. No kernel pointer in this record may cross into
userspace, the registry or a file. The caller keeps the original mapper
lease alive through both operations.

* Before the first PCI write, check the exact retained mapper and two
  distinct registry entries. Check again on the programming and survey
  paths. Only after a complete survey and verified PCI command restoration
  may the worker return the binding and the last clock observation.
* The [copy owner](../gpu/gp106/CopyProvider.cpp) takes a value copy.
  Require the same lease, registry IDs, epoch, BAR and ordinal before
  reopening. Bound admission, including publication, to **less than
  150 ms from the original observation**, not from creating a new job.
  A late job still has to release its mappings or remain isolated.
* Before mapping a channel, compare the two fresh capacity and routing
  surveys with the prior identity, memory size, posted marker, enable
  words and all 64 TOP words. The new surveys must supply the PFIFO data
  and match a separate assignment. An unchanged table alone is not one.

The [controller](../tests/gp106_pmu_post.inc) and
[copy](../tests/gp106_copy_dispatch.inc) fixtures exercise these checks
independently. A real initialization, DMA copy and verified kernel result
are still separate, outstanding tests.

#### One build for initialization and copy

`cold-copy` is a relocatable kernel object, **not a boot profile**.
It builds the programming worker, survey, scheduler, mapper and copy
provider with a single definition of the device, lease and fence.
The post-programming survey still cannot inspect channel storage.
The new [single-use handoff](../gpu/gp106/ColdTicket.hpp) is private
wired storage, not a user-supplied report.

* A worker reserves an empty ticket before claiming the command lock.
  Reject overlaps with the output, owner, epoch, mapper lease, image
  or mapped windows. An incomplete survey or a failed return to PCI
  command zero never seals a ticket. A premature claim consumes it
  without reading the producer's fields.
* A dispatcher takes the ticket exactly once, **without closing and
  reopening PCI**. Apple's [close path](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L2041-L2077)
  can remove mapper settings. A second open by the same service does
  not prove uninterrupted ownership. The programming owner must revoke
  the ticket before abandoning the original open, and keep the wired
  ticket and provider alive through the last callback.
* Retiring the [programming worker](../gpu/gp106/PmuDecode.hpp) also
  revokes its reserved ticket, including after publication and during
  the copy. The command lock orders retirement against the handoff.
  A retirement before binding is recorded and applied at binding; a
  worker that failed to reserve another worker's ticket cannot cancel
  it. Keep this storage wired through the last power callback, even if
  the copy has already consumed the ticket. Revocation signals lost
  ownership, **not** confirmation that the device stopped writing.
* **One power observer for both workers.** Bind the ticket to the
  retained PCI device and service before starting. Route
  [will-change](https://developer.apple.com/documentation/kernel/ioservice/1810597-powerstatewillchangeto)
  to the ticket throughout, including the gap between workers. The
  callback uses the same [power window](../gpu/gp106/PowerDrain.hpp) as
  the dispatcher. Never take the sleeping programming lock from a
  power callback. A wrong owner cannot reserve the window. A notification
  before reservation prevents PCI access; during programming it cancels
  authorization. The copy side can still attempt bounded cleanup in a
  deferred notification, not acquire a new grant. Only confirmed closure
  can acknowledge a deferred change. On a refused adoption the original
  owner keeps the open, must retire the ticket and remains responsible
  for release. An unconfirmed write or detach still requires isolation.
* Require the same off-gate worker context (same work loop, not running
  on its thread), PCI and service objects, epoch storage, BAR, mapper
  lease and interrupt controls. A refusal before adoption leaves close
  to the programming owner. After adoption the copy provider owns close
  or isolation. This build rejects the ordinary copy entry point.
  It still needs the board owner's independent FIFO, power, route and
  DMA grants. A ticket cannot create those grants.
* Revalidate the original disabled interrupt controls and PCI status
  at adoption, across memory decode, at **both edges** of bus mastering
  and at close. A change during an ambiguous switch leaves the job
  isolated until a separate reset receipt. Do not free its mappings.
  The [route scratch](../gpu/gp106/CopySession.hpp) is per reservation,
  not a large temporary on the kernel stack.
* Restrict the [copy command](../gpu/gp106/ColdTicket.hpp) to the
  16-bit PCI Command register. Apple's
  [masked helpers](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1243-L1271)
  can write back the adjacent Status word. Neither the programming
  nor the copy half of this combined object uses those helpers.
  Check the whole expected command and the grant before writing, then
  require an exact readback. A refused route may follow `0 -> 2 -> 0`.
  Only a separate DMA grant can extend this to `0 -> 2 -> 6 -> 2 -> 0`.
  A missing write response does not license a second attempt or
  another owner. These transitions are not part of identification.

```sh
bash scripts/build_gp106.sh cold-copy-tsan
bash scripts/build_gp106.sh cold-copy
python3 tools/gp106_imports.py cold-copy "$BUILD/ColdCopy.o"
```

The [combined fixture](../tests/gp106_cold_start.inc) carries the same
emulated device objects, epoch and monotone clock through both workers.
It checks four mappings overlapping the outputs, four completed jobs,
four spent-ticket rejections and 180 interruptions, including a revoked
close/reopen, lost ownership, changed worker, MSI changes and retirement
during submission, drain or shutdown. Separate races cover retirement
before PCI access and while polling the controller, via both the
programming lock and the nonblocking notification path. Additional
checks reject four wrong-owner or retired grants and require the
original window to stay active on refused adoption. The
[command test](../tests/gp106_copy_dispatch.inc) compared 262,144 initial
word and transition combinations. It then suppressed each of the four
writes in turn. Every lost response kept the provider pinned until
the modeled external reset. This does not replace the
hardware owner or prove a firmware load, physical copy, CUDA or training.
No bytes or entry point from this object are in `max.cfg`.

On 24G720, the ASan/UBSan and TSan builds produced identical x86-64
kernel objects. Both host processes reported falling back from the
malloc nano zone. Both completed their assertions. The largest of the
282 static frames reported by Clang was 632
bytes, **not** a cumulative call-depth bound. The
[import check](../tools/gp106_imports.py) resolved all 31 names and
their exact libraries in the installed boot collection. Rebuilding the
two separate objects above preserved their original hashes and import
counts (23 and 27 respectively). No extension was installed or loaded.

#### Taking the first PCI open

The previous combined worker starts with an *already open* provider.
The separate `cold-open` object adds
[`ColdJob::openAndRun`](../gpu/gp106/ColdOpen.inc) for a closed
provider. [Apple's PCI open](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L1987-L2028)
can change mapper selection. Do not treat configuration before that
call as evidence of the mapping after it.

* Require the original retained objects, independently held mapper
  lease, device and scheduler grants, immutable approved image, and a
  serialized off-gate worker. Check the original job's full admission
  rules, except require **no client** including the same service.
  This check cannot create exclusive rights to the device.
* Hold additional references to the owner, PCI endpoint, mapper and
  BAR. Enter the single power interval **before** asking for an open.
  Validate the closed provider, mapper object, CPU physical BAR
  segment, configuration and disabled interrupt controls. Open once,
  recheck object identities and the original controls, and consume
  the same power interval at programming. Never repeat an unsuccessful
  mapper check to justify continuing.
* If the request failed, never close an unrelated client. A deferred
  power change or withdrawn scheduler grant during a successful open
  permits closing only the same, strictly unchanged PCI state. A
  change of mapper, aperture, command, power epoch, or interrupts
  leaves an uncertain open isolated. An ordinary rejection returns
  no open to the caller. Keep the grants, objects and storage wired
  on isolation or failed closure. Only a copy-side isolation can use
  the existing, separately confirmed reset release path.

```sh
bash scripts/build_gp106.sh cold-open
bash scripts/build_gp106.sh cold-open-tsan
python3 -B tools/gp106_imports.py cold-open "$BUILD/ColdOpen.o"
```

The [opening tests](../tests/gp106_cold_open.inc) include a changed
disabled MSI configuration, missing mapper on the first or second
read and a replacement BAR with the same geometry. Four combinations
of private/registered mapper and direct/buffered memory completed
through the copy model. There were 84 refusal cases before any
command write, and 16 copy-side reset exercises. The temporary test
objects used to model irrecoverable opens are not a reset API.
Both sanitizer builds produced the same x86-64 kernel object. All 34
imports matched the 24G720 boot collection. The maximum individual
static frame was 840 bytes, not a bound on total stack usage.

This object has no kext personality, launch service or user-client
entry. It does not supply an approved Surface ROM, PMU capacity,
sole engine ownership or a verified board power/reset service. The
boot drivers do **not** run it. No physical programming, device copy
or GPU computation follows from the host results.

#### Waiting for PCI power

`cold-watch` adds [power interest](../gpu/gp106/ColdWatch.inc) to
the non-boot PCI owner above. The return from
[registration in XNU](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOServicePM.cpp#L1275-L1308)
can be `kIOPMDeviceUsable` even when the request has not reached
the power work loop. Do not treat it as permission to read registers.

1. Give a retained service with no existing interest one wired job.
   Start with a zero power epoch. Serialize registration, claiming
   and removal outside the work loop and all notification gates.
2. Forward the original
   [will and did callbacks](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOServicePM.cpp#L3977-L3998)
   to `watchWill` and `watchDid`; return the requested wait from the
   former. Require a matching on transition from the same PCI
   endpoint, ordinal and flags. The
   [PCI table](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIBridge.cpp#L1138-L1176)
   distinguishes **index 2** from the higher numbered paused state.
   A quiet endpoint stays closed. Never force a power cycle.
3. The owner must `claimWake` exactly once while the grant is still
   zero. Publish the independent matching board epoch only after the
   claim. A change before execution invalidates the job. During
   execution the first will-change goes to the existing bounded drain,
   not a second acknowledgement path. Invalidate on detach.
4. Never unregister a running or isolated job. Even a successful
   [removal request](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOServicePM.cpp#L1314-L1357)
   is not a callback barrier. Keep the storage and all referenced
   objects wired through service teardown.

```sh
bash scripts/build_gp106.sh cold-watch
bash scripts/build_gp106.sh cold-watch-tsan
python3 -B tools/gp106_imports.py cold-watch "$BUILD/ColdWatch.o"
```

The [fixture](../tests/gp106_cold_watch.inc) adds 31 refusals per
mapper and buffer combination, including simultaneous duplicate
notifications, a removal race and callbacks after removal. None
reached PCI open. The object matches 36 imports on 24G720; the two
new ones are interest registration and removal. Its largest single
static frame is 840 bytes. These are host tests, not a loaded power
service, a measured transition, or a successful device operation.
The empty board firmware catalog and all other prerequisites remain.

#### Power callback service

`cold-service` builds an actual x86-64 [IOService subclass](../gpu/gp106/ColdService.hpp)
with the cold job and no matching personality, start action, power
request or user client. It is a relocatable object, not a boot driver.
Use the build directory printed by the script as `$BUILD`.

```sh
bash scripts/build_gp106.sh cold-service
bash scripts/build_gp106.sh cold-service-tsan
python3 -B tools/gp106_imports.py cold-service "$BUILD/ColdServiceDriver.o"
```

The board owner must retain the attached service, original job and
all backing storage until the last callback and service teardown.
It serializes enrollment, execution and withdrawal outside the work
loop. [Enrollment](../gpu/gp106/ColdService.cpp) publishes one job
before registering interest. It cannot replace that job, even on
failure. Termination and stop revoke the ticket before calling the
superclass. If termination wins before publication, enrollment itself
revokes the ticket. Withdrawal cannot release a running, isolated or
uncertain job. No callback is a license to program the GPU.

The [lifecycle tests](../tests/gp106_cold_service.inc) add 14 refusals
per combination, including an inline notification, registration racing
termination, a late callback, removal failure and a different sender.
None issued a command. Four host copies exercise the virtual callbacks
through the full worker. The service translation unit's largest static
stack frame was 24 bytes, the combined maximum still 840. The object
resolved all 322 imports on macOS 24G720. The [import check](../tools/gp106_imports.py)
pins the 36 existing names and the 286 additional names with their
providers, including the libkern implementation of `IOService::Dispatch`.
The firmware and physical board prerequisites have **not** been met.
No actual PCI power transition, VRAM copy or CUDA dispatch was tested here.

#### Losing power during the command change (2026-12-18)

The combined object originally checked that the owner and epoch still
matched when undoing decode. During a deferred will-change, both can
outlive the [250 ms cleanup window](../gpu/gp106/PowerDrain.hpp). A late
worker could therefore attempt a PCI store after it should have stopped.
The [copy provider](../gpu/gp106/CopyProvider.cpp) now checks that window
when confirming the open, around the state checks, and before confirming
release. A deferred callback cannot grant a new enable. An expired or
duplicate notice cannot authorize even the final decode undo.

The [word transition](../gpu/gp106/ColdTicket.hpp) separately checks
access before and after every Command and Status operation. Require the
capability bit, no pending INTx, no latched PCI error, and the exact
Command. Write only Command. A loss after the store cannot trigger a
second write. If it happened before close, keep the provider pinned until
an independent reset. A failure to verify the already closed device is
not a successful release or an acknowledged power change.

On this Surface, the [dispatch tests](../tests/gp106_copy_dispatch.inc)
ran under TSan and separately under ASan/UBSan. Both checked 262,144
initial command combinations, 524,288 status combinations, 24 access
cutoffs, four revocations and **204** interruptions. Both reported the
malloc nano-zone fallback and completed. The two 24G720 kernel objects
matched byte for byte. The largest of 284 static frames was 632 bytes.
The new [cold-copy pin](../tools/gp106_imports.py) retained all 31 exact
kernel providers; no bootable GPU binary or loader changed. This does
not supply the board ROM or establish that a GPU copy or CUDA ran.

#### Who closes the original PCI open? (2026-12-18)

The [single job](../gpu/gp106/ColdJob.hpp) now drives both workers in
one call. Start with the original service open, Command zero, private
mapper, independently approved ROM and both sets of grants. Require the
same target, generation, device, work loop, BAR and lead word. A caller
cannot substitute an ordinal for a queue allocation, or a queue allocation
for permission to program the controller. A second invocation on this
object, including one racing the first, cannot begin another transaction.

* If admission fails, the caller retains the open. No PCI close.
* After programming, adopt the ticket only with a complete inventory.
  An unadopted open goes back to the programming worker for a verified
  park, close and drain. Otherwise the copy worker owns the one close.
* Check Command and ownership separately from
  [IOPCIDevice::handleClose](https://github.com/apple-oss-distributions/IOPCIFamily/blob/main/IOPCIDevice.cpp#L2041-L2077).
  Its DriverKit-specific cleanup is not a guarantee for this client.
  A deferred [power acknowledgment](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/IOKit/IOService.h#L1667-L1674)
  after cleanup is not evidence that data was copied.
* On uncertain release, do not run either worker again. Only the copy
  isolation path can accept independent proof of reset to retire pinned
  resources. A programming failure has no such local recovery path.

The [range check](../gpu/gp106/ColdRanges.hpp) protects the live worker,
immutable image, grants, locks and readbacks against overlapping CPU
mappings during admission and allocation. This supplements, not replaces,
the physical-page and mapper checks. The service must keep those objects
alive through the last callback even after a failed job.

```sh
bash scripts/build_gp106.sh cold-job-tsan
bash scripts/build_gp106.sh cold-job
python3 tools/gp106_imports.py cold-job "$BUILD/ColdJob.o"
```

This is a separate relocatable object, not a service or a boot driver.
It still needs an independent owner of the board and queue grants. It
does not change PCI state on the Surface or supply an approved ROM.

**Local check on 24G720.** Both TSan and ASan/UBSan completed
[four whole jobs and 112 interruptions](../tests/gp106_cold_job.inc)
with one open apiece, including competing callers, overlapping mappings,
lost writes, deferred power and a reset after isolation. Both host
processes reported the malloc nano-zone fallback. The resulting kernel
objects matched; all 31 imports resolved to the expected providers.
The largest of 304 static stack frames was 632 bytes, not a call-depth
bound. No device operation was requested.

**Deferred power follow-up.** The combined job rechecks the deadline
and ownership around the last provider check. A late check, a duplicate
notification or a new owner cannot complete the old acknowledgment.
The updated TSan run completed four jobs and 124 interruption cases.
The rebuilt object has 31 imports and 304 static frames, maximum 632
bytes. This does not clear a failed PCI release on a live boot.

**Detachable base.** Microsoft lists the
[Surface Base 2 update](https://support.microsoft.com/en-us/surface/updates/surface-book-2-update-history)
separately from display driver 27.21.14.6140. In the installed Windows
package 1.91.137.0, a read-only PE resource inspection found ten 16-byte
offers and ten payloads in `SurfaceBase2FwUpdate.dll`. Compare Microsoft's
[component update format](https://learn.microsoft.com/en-us/windows-hardware/drivers/cfu/cfu-firmware-implementation-guide).
The payloads parse as a sequence of 32-bit little-endian addresses, byte
counts and data. Each offer was segment zero, with separate banks and
component IDs. The largest contained 241,664 data bytes. None of the
ten data streams contained a raw PCIR marker. Do not concatenate banks
or treat this as a reference image. No updater was run.

#### Rejecting a stale copy route while parked

On 2026-12-18 the combined [cold job](../gpu/gp106/ColdJob.hpp) was
changed to compare its independent grant against the two-pass TOP
inventory before handing the open to the copy worker. A missing or
shared engine, different engine number, runlist or reset mask, or
disabled copy path vetoes the grant without another PCI Command change.
The programming worker still has to close and drain. This is a rejection
test only: the later PFIFO, channel ownership and power checks still run
on the accepted path. No new MMIO read or reset write is needed.

The wrong-engine case used to enter the copy worker and change Command
twice. It and the new wrong-list and wrong-reset cases now make zero
copy-side writes. ASan/UBSan and TSan each completed four whole jobs
and 132 interrupted jobs in the host fixture. The two x86_64 objects
matched, including 31 verified boot imports and 306 static stack frames
(largest 632 bytes). This non-boot object cannot start the GTX, establish
a trusted ROM, run CUDA or supply NVML. It is not in the Kingston image.

### Device and address checks (2026-12-13)

On the lab boot the GP106 A1 was still present as a 3D controller.
The firmware DMAR matched, but no device mapper was available. An
enumerated PCI function with BARs is not an executing GPU. The [audit](../tools/check_gpu.py)
now requires the recorded revision and class on the actual endpoint even
if a service reports a successful memory check.

The [manual qualification driver](../gpu/gp106/OrchardGP106Qualification.cpp)
checks for a stable, initialized system mapper across identification
and mapping. A non-null value is insufficient: [XNU](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IOMapper.cpp#L134-L156)
and the SDK define transient non-pointer states. The driver does not wait
for initialization. Once a dedicated device mapper is retained, the PCI
provider must still be open by this client and its `iommu-parent` must
still refer to the same active 4 KiB mapper at the pre/post checks.
The host test covered 65,536 system and endpoint mapper combinations.

The [DMA walk](../gpu/gp106/DmaWalk.hpp) uses the prepared IOKit command,
not physical addresses. [Starting at offset zero](https://github.com/apple-oss-distributions/xnu/blob/xnu-11215.81.4/iokit/Kernel/IODMACommand.cpp#L1219-L1239)
restarts segment enumeration. The training object records each IOVA
privately. After inbound synchronization, it compares every page to that
record before returning the VM root. The root itself has no parent PTE,
so comparing buffer bytes alone cannot verify its address. The offline
queue repeats this check, including its separate FIFO mapping, before
binding and before every publication. A discrepancy invalidates the run.
This does not measure the IOMMU or address translation on hardware.

`bash scripts/build_gp106.sh memory` passed 32 simulated runs of 24
steps and rejected 139 fault cases. New cases changed individual page
addresses while leaving the contents intact. Neither the queue nor a
GPU command port is part of the qualification kext.

Two clean builds per variant matched with the same 323 import providers
per driver as before. Historical Mach-O SHA-256 (supersedes the previous
memory trial hashes, no change to the historical aperture probe):

* Manual qualification before physical-v2: `2b07e906f3e93eafbaea4ef4a6b3e9056302525d91385dc45e04e411213ffa21`
* Older two-driver mapper variant rebuilt with the new walk: `a38d977114b4d1f66259b410e966c1ec3244080b4266fc2925df407be6947ef3`

The [boot review](../tools/review_gpu_mapper.py) retains the raw validator
comparison. It also checks temporary stock-schema copies of each input:
omit only the two false Mod quirks and the identical inherited two-byte
security record. A missing, changed or unexpected field is an error.
These extra validator inputs are never booted or written back. They do
not repair the three original findings. No EFI, USB or firmware settings
changed during these checks.

### Virtual boot regression

The earlier profile allowed `boot-args` in `LegacySchema`. The
[OpenCore variable loader](https://github.com/acidanthera/OpenCorePkg/blob/79ea932f19509df9ebde7c5612b8919a57695897/Library/OcMainLib/OpenCoreNvram.c)
imports saved variables before applying additions. In a disposable guest
both a saved `/NVRAM/nvram.plist` **and** a lone `/NVRAM/nvram.fallback`
reintroduced `dart=0`. Simply removing it from the new configuration
was insufficient. With the revised, empty schema neither file supplied
the argument. ForceOcWriteFlash must also be false. No production variable
deletion or firmware reset is needed for this experiment.

The [VM fixture](../tools/check_mapper_vm.py) uses the same variable policy
as the private review. It writes one synthetic record into an exact, empty
[EDK II variable store](https://github.com/tianocore/edk2/blob/edk2-stable202505/MdeModulePkg/Include/Guid/VariableFormat.h)
in a temporary directory. The August Mod loader, OpenRuntime and
OpenVariableRuntimeDxe run under TCG with an isolated FAT16 disk, no
network and no device passthrough. A [read-only observer](../tests/oc_vm_observer.c)
runs as an ordinary driver [after the NVRAM phase](https://github.com/acidanthera/OpenCorePkg/blob/79ea932f19509df9ebde7c5612b8919a57695897/Application/OpenCore/OpenCore.c#L136-L149).
It recognizes three synthetic values, reports the variable attributes and
exits the VM before OS selection. It cannot set a variable.

| Virtual boot | Observed `boot-args` source | Nonvolatile attribute |
|---|---|---|
| Control, no emulation | Original synthetic value with `dart=0` | Yes |
| Revised candidate, no import file | Configuration without `dart=0` | No |
| Old allowlist, primary then fallback (two boots) | Distinct file value with `dart=0` | Yes |
| Empty allowlist, primary then fallback (two boots) | Configuration without `dart=0` | No |
| Return without emulation | Original synthetic value with `dart=0` | Yes |

All seven boots shared the virtual variable store; each fresh sample
configuration passed stock ocvalidate. This is **not** the Surface plist.
The variable driver created an empty root `/NVRAM` directory when absent.
The regression pre-creates it and requires the FAT image to remain
byte-identical after each run. This is not proof that the entire firmware
store is unchanged. Only the tested argument was checked on return.

Reproduce as a regular user with [QEMU 11.1.4](https://www.qemu.org/download/)
(x86_64 system emulation with TCG, its matching `pc-bios` directory),
the pinned Mod archive above, LLVM 17 clang and lld-link, and stock 1.0.6
ocvalidate at `build/opencore-1.0.6/Utilities/ocvalidate/ocvalidate`.
The script checks the archive, validator and decompressed firmware hashes.
Use trusted local tools. No physical disk paths or private EFI are inputs.

```sh
python3 -m venv build/mapper-vm
build/mapper-vm/bin/python -m pip install --only-binary=:all: setuptools==80.9.0 pyfatfs==1.1.0
build/mapper-vm/bin/python -Es tools/check_mapper_vm.py \
  "$QEMU_SYSTEM_X86_64" "$QEMU_PC_BIOS" "$MOD_ARCHIVE" "$LLVM_BIN"
```

#### GRUB path check (2026-12-14)

The optional second route uses the exact Ubuntu 24.04.2 amd64 release
loader pair observed on the Kingston. Point `UBUNTU_BOOT` at a local
directory containing the original `bootx64.efi` and `grubx64.efi`. Only
those two files are read. The fixture checks their lengths and SHA-256
hashes, rejects symlinks and never imports the machine's GRUB config.

```sh
build/mapper-vm/bin/python -Es tools/check_mapper_vm.py \
  "$QEMU_SYSTEM_X86_64" "$QEMU_PC_BIOS" "$MOD_ARCHIVE" "$LLVM_BIN" \
  --grub-dir "$UBUNTU_BOOT"
```

The test disk contains **two** synthetic OpenCore installations. The
[GRUB chainloader](https://www.gnu.org/software/grub/manual/grub/grub.pdf#page=85)
is selected through a second configuration file, as on the recovery
drive. The control uses `EFI/OC`; the alternate uses a virtual-only
subdirectory under `SB2`. Neither directory comes from a real EFI.
Each has a different observer marker. The expected value under the wrong
marker fails. This is not a new Kingston shortcut.

Both paths passed all seven cases above. The GRUB route reported the
control marker on the first and last boots and the alternate marker on
the five intervening boots. All 14 FAT images remained byte-identical
after guest execution. After **every** run the raw synthetic boot argument
record remained intact at its original offset with exactly one occurrence
of its UTF-16 name. The test rejects a change to any of its 105 bytes,
duplicate names and truncation. Other firmware variables may change.

The local qualification rebuild matched the previous hash and 323
imports, and the private rehearsal matched all 383 temporary files. The
three inherited stock validator findings remain. On the running Wi-Fi
lab, the read-only request helper returned 77: DMAR matched, but this
was not a mapper boot. No device request. None of these checks exercises
Surface firmware handoff, XNU remapping, display stability or NVIDIA
execution. A VM pass is not authorization to make this the default boot.

#### Mod schema comparison (2026-12-14)

The manual qualification rehearsal also checks the two sample property
lists in the pinned Mod archive. It reads them as data, never executing a
validator from the archive. The normal sample describes the fixed fields;
the custom sample supplies the inherited serial subdictionary. The original
profile omits `SkipCustomEntryCheck`; the trial must also omit it. All
driver entries including disabled ones are checked, and the complete
candidate must match the generated manual changes including scalar types.
Both [Mod-specific options](https://github.com/wjz304/OpenCore_Patch_Build/blob/1.0.6_79ea932f/mod.patch)
remain false.

The private 383-file rehearsal passed, with 323 imports for qualification
and 299 for the earlier aperture build. The three original stock findings
remain. The stock sample with a synthetic two-byte zero security record
failed validation, while four zero bytes passed. This is not a reason to
rewrite the actual inherited record. No GPU profile was installed, and the
read-only helper refused the live non-mapper boot. No GPU command was sent.

## Legacy driver check on 24G720

Static inspection of NVIDIA's [387.10.10.10.40.140 web driver](https://www.nvidia.com/en-us/drivers/details/167084/)
found that its startup personality requires build `17G14042`, not `24G720`.
Its Pascal HAL matches a nub supplied by NVIDIA's own stack, not a bare
Surface PCI device. Comparing GeForceWeb's 1,030 imports with symbols in this
machine's two kernel collections and the package's Resman, Startup and Pascal
HAL binaries left 96 unresolved. This is a static comparison, not a load test.
No vendor package, binary patch or signature bypass was installed.
[NVIDIA's CUDA 10.2 Mac guide](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
specifies High Sierra, not Sequoia. Editing a build string therefore does
not provide the missing graphics stack. The isolated GP106 trial instead
tests a narrower prerequisite: identifying the powered silicon independently
of the legacy driver, without making it the display GPU.
