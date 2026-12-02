# Project guardrails

- The target is this Surface Book 2 inside macOS. Do not call Linux, remote GPU,
  CPU fallback, or Intel Metal a completed NVIDIA/CUDA implementation.
- Read `docs/INVESTIGATION.md` and local `results/` before continuing. Treat
  historical Linux records separately from current runtime measurements.
- Read `docs/FIELD-GUIDE.md` for the later on-device trial and authorized normal
  installation. Do not reset current firmware, remove a working login service,
  or reinstall a kext merely to repeat the earlier investigation. Do not widen
  kernel/build/UUID bounds without a new isolated test.
- Preserve working mouse, touchpad, Realtek network, and internal EFI settings.
- Build with `scripts/build_marvell.sh`; it applies tracked patches to a fresh
  build tree without changing the pinned upstream submodule.
- Never automatically install a kext, write EFI, disable security, or reboot as
  part of a build. First hardware testing requires an independently verified
  recovery boot path and coordination with the user about saving work.
- Keep private EFI backups, credentials, serials and unreviewed logs out of Git.
- GitHub uses HTTPS or SSH port 443. Pull before pushing an existing branch;
  do not overwrite upstream changes or force push.
- Report build, simulated protocol, real firmware transfer, radio operation,
  Bluetooth enumeration, and actual GPU computation as separate milestones.
