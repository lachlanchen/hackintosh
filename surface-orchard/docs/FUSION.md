# One boot for three attended tests

**2026-12-16, Intel Surface Book 2, Sequoia 15.7.7 (24G720) only.**
The optional Kingston entry is `fusion.cfg`. It is a separate test profile,
not an installer, not a new default and not a claim of CUDA or AirDrop.
The independent adapter has to stay connected for this whole trial.
For automatic onboard Wi-Fi and the proven color-camera setup, use
ordinary macOS with no GRUB command.

## Startup

Save work, keep the base attached and use AC. Stay at the Surface with
a visible display and a verified recovery path. Close Camera and check
both camera indicators are off. Do not do this from a remote-only session.

1. With the checked Kingston attached, hold Volume Down at power-on.
2. In Ubuntu GRUB press `c`, enter `configfile /fusion.cfg` and press Return.
3. Select macOS at the five-second OpenCore picker. Sign in promptly,
   leave Camera closed, and run `./orchard check-fusion-boot` from this checkout.

The first check must report **identify**. It does not open a camera or
request GPU, firmware or radio activity. A missing login observation,
a changed PCI lifetime or a different trial is a stop, not permission
to infer identity from a menu or an icon. Keep the machine awake and
the separate en1 connection primary. Never detach the base in a trial.
A black panel, loss of remote access, thermal warning, light that stays
on or unconfirmed shutdown is reason to stop. Do not repeat a request
or continue to a different device after a fault.

To return to everyday operation, shut down normally, disconnect the
Kingston and power on directly. No internal loader, NVRAM setting, boot
order or existing shortcut has to be restored by this procedure.
If a fallback is needed use the [recorded recovery path](FIELD-GUIDE.md).

## Test order

Only use a local, attended terminal on the qualified host. The manual
entry point is `python3 tools/trial_fusion.py`; no argument reports status.
A named action uses the pinned helper with an existing local administrator
authorization. Never put a password on a command line. Select **one**
action at a time. Check the physical panel, AC, temperature, indicators,
independent link and read-only status between actions. Do not script a
sequence. Some stages intentionally expire.

| Phase | Manual action | Evidence and limits |
|---|---|---|
| GTX | `identify` | Requires exact GP106 A1 BOOT0 and restored PCI state. |
| GTX | `map-and-release` | Prepares, compares and releases the training image in host memory. Not a kernel launch. |
| GTX | `inspect-engines` | A separately bounded [inventory](NVIDIA-RESEARCH.md#firmware-and-engine-inventory). No writes to VRAM, firmware upload or CUDA. |
| Camera | `map-camera` | Opens idle CIO2, checks all five buffer layouts and releases the mappings. No camera light, BAR mapping or sensor request in this step. |
| Optional IR | `ir-pulse` | White indicator only. Physically confirm it came on and went out, and no other light came on. |
| Optional IR | `ir-standby` | Verify standby only after that physical check. |
| Optional IR | `ir-pattern` | Within 60 seconds, verify the OV7251 internal pattern, complete shutdown and lights off. Not an image. |
| Optional IR | `ir-still` | Only with local consent. Follow the on-device prompt and the displayed deadline in [Orchard Camera](CAMERA.md#one-passive-ir-still). One passive image, no IR emitter or authentication. |
| Camera | `seal-camera` | With lights off and no client, close the camera phase for this boot. No automatic transition to Wi-Fi. |
| Wi-Fi | `map-radio` | Native gate checks the 8897 host span under its own open. No firmware upload. |
| Wi-Fi | `attach` | Match the native controller, verify a second dedicated mapping and idle controller. |
| Wi-Fi | `start` | A separate firmware request. Confirm the station, Bluetooth power and a first native menu join before measuring timing. |
| Timing | `measure-clock`, later `clock-status` | A single pair of station clock reads. Inspect the result separately. No peer exchange. |

The inventory helper returns 77 for a clear firmware marker or unknown
engine table **even when PCI state has been restored**. Do not repeat
a GPU operation. Only an independent status read that shows the exact
released state and `map-camera` makes the camera phase eligible. A failed
or uncertain release blocks the other devices.

The RGB paths use the installed signed build 11 extension. Test only
after `map-camera`, while the radio remains detached, with the viewer
and physical lights checked between uses. Opening a color stream cancels
pending IR work. To skip IR, seal directly after the host check or an
idle color check. After a successful pattern it is also possible to seal
without permitting a photo. Do not try to seal partway through an IR test.

For radio checks leave Camera closed. Standard startup flags are absent.
The combined controller uses the [device-mapped station](NATIVE-WIFI.md#device-mapped-station-candidate)
with the [clock trial](NATIVE-WIFI.md#separate-station-clock-trial) and
a separate binding-18 gate. The older `pair.cfg` host-only client is
**not** injected alongside the network controller. The new gate calls the
same [closed-device check](../radio/mapper/RadioMapper.cpp), requires a
successful release and admits one subsequent attachment. The mapped
controller independently qualifies the live mapper before enabling decode.

Use `./orchard airdrop` only after the station is up. A menu item or a
clock value is not evidence of an Apple peer link. This build does **not**
publish an AWDL interface or implement the peer synchronization, channel
schedule and frame exchange. A real iPhone transfer is unverified.
The GPU test does not initialize graphics, run an NVIDIA kernel or enable
`nvidia-smi`. Use ordinary macOS for the daily driver set, not this test.

## Local review

This source tree intentionally excludes machine-specific EFI files,
camera signing identities, firmware blobs and the assembled USB.
The commands below are for reviewing the recorded private inputs on
the same system. They are **not** a general installation recipe.

1. Keep the pinned `compute-inventory` profile, its matching
   `request-qualification` and all the earlier recoverable entries.
   Use the known signed camera extension, Voodoo dependencies and pinned
   OV8865/OV7251 inputs from the camera build. Never use a placeholder team.
2. Build in separate directories. The compiler scripts do not install
   or activate a driver.
3. Prepare a private candidate from those build directories and
   compare it with the reviewed hash set. The stage command with
   `check` only reads the USB. It does not publish or select an entry.

```sh
bash scripts/check_camera_mapper.sh
bash scripts/build_camera.sh mapped-video
bash scripts/build_marvell.sh native-fusion
bash scripts/build_fusion_helper.sh
python3 tools/stage_fusion.py prepare "$GPU_BUILD" "$MAPPED_VIDEO" "$FUSION_RADIO" "$HELPER"
python3 tools/stage_fusion.py review
python3 tools/stage_fusion.py check
```

The separate, explicit `publish` mode refuses an existing target.
It verifies a distinct external Kingston, the installed Ubuntu volume,
an independent route, AC, existing loaders and rollback inputs. It first
copies a temporary folder, checks it, renames it and only then creates
the shortcut with exclusive creation. A failure means stop; never assume
the media is ready from a partial write. The five-second timer belongs
to OpenCore, not to the preceding Surface boot selection or GRUB.

## Evidence

- Two clean builds matched for the new radio, camera and request helper.
  On the recorded host the GPU resolved 321 boot imports, the camera
  386 Apple and three VoodooSerial imports, the radio 941. The radio
  retained the nine class sizes and 1,458 local/inherited virtual slots.
  Static stack reports covered 571 C++ and 862 MLAN functions.
- The [camera checks](../scripts/check_camera_mapper.sh) replay five
  layouts, 123 allocations, 18,233 pages and 54,699 segment checks.
  The mapped capture ABI also passed the five layouts and 24 injected
  failures with simulated PCI. Actual DMA still needs a hardware test.
- [OpenCore validation](../tools/stage_fusion.py) required the same
  inherited MOD diagnostics on the private files and clean validation of
  both stock-schema projections. The candidate keeps the private GPU
  trial's variable policy and adds only five driver files and the
  configuration delta. The daily profile is unchanged.
- All seven [isolated GRUB boots](../tools/check_mapper_vm.py) with
  `--grub-dir "$UBUNTU_BOOT" --fusion` returned the expected observer.
  The synthetic disk remained byte-identical and the original stored
  boot argument was still present after each case, including return to
  the control. The VM uses a sample plist, no physical hardware or macOS.
- The Kingston passed both publication readback and a separate read-only
  verification. All 388 files and the GRUB shortcut matched. The 8,079
  pre-existing files under SB2, 20 other shortcuts and the 1,042-file
  recovery check were unchanged. The disposable rollback rehearsal
  restored the known 401-file daily profile and both daily loaders.
- The old physical-v2 boot refused the fusion preflight. No combined
  hardware result has been recorded yet. Do not promote this profile to
  the internal disk based on build, mock, VM or USB evidence.
