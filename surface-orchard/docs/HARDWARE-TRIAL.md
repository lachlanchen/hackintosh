# Surface Book 2: wireless trial

This was the trial procedure. For actual outcomes and the subsequently
installed normal-boot configuration, see [the field guide](FIELD-GUIDE.md).

The owner reported PASS from the independent Ubuntu UEFI recovery check. The
USB still boots the original Ubuntu menu by default. An additional OpenCore
tree is private to this machine and stick. Do not publish it or use it on another
machine. No firmware transfer, macOS driver attachment, or radio test is implied
by a successful readback.

1. Save work, shut down and boot the Kingston stick with Volume Down + Power.
2. At the original Ubuntu GRUB menu, press **c**, type
   `configfile /SB2/trial.cfg`, and press Return. In OpenCore choose **macOS**.
   Do not set a default. If chainloading is refused, do not change Secure Boot.
3. Return to this project and run `python3 tools/wireless_status.py` or tell
   the agent you are back. Check attachment before making any firmware request.
   For a failure or panic, shut down, remove the stick and boot normally.

The USB picker also includes primary entries for installed Ubuntu and Windows.
The trial disables OpenCore launcher registration, forbids setting a default,
and waits for an explicit OS selection. The internal configuration and original
Ubuntu GRUB files were not replaced. The custom OpenCore baseline has three
pre-existing validation findings; the USB candidate adds none.

## AirDrop acceptance

AirDrop is not Bluetooth file transfer. Apple describes BLE discovery followed
by Apple peer-to-peer Wi-Fi. The older Ethernet-style driver and the current
[native station](NATIVE-WIFI.md) are distinct. Neither implements the full
peer path. USB enumeration, a successful WPA2 connection or an unrelated
`awdl0` does not demonstrate AirDrop.

Run `./orchard airdrop` on a station boot. The [registry check](../tools/check_airdrop.py)
follows the assigned `awdlN` under the Marvell controller. For the experimental
Orchard pair it requires both the hidden BSD port and its Skywalk interface,
different registry identities and a matching name, prefix and unit. The
[macOS probe](../tools/apple_wifi_preflight.m) checks that same BSD index and
link-local IPv6 before and after the AppKit eligibility check. An unrelated
system interface cannot take its place. There is no discovery or send request.

On 24G720, AppKit offered AirDrop even for the loopback negative control
with no verified peer. The probe rejected it and a missing interface. The
stopped GPU trial returned 77 before attempting a radio operation. Changed
ports, ambiguous units and a nonzero assigned name are covered by
[host fixtures](../tests/test_check_airdrop.py), not a hardware result.

Track Marvell-specific progress separately: PCI attach, firmware-ready, actual
traffic bound to the built-in adapter, Bluetooth USB enumeration and a working
BLE controller, peer Wi-Fi capability, then discovery in Finder. For acceptance,
exchange a test file in both directions with a consenting nearby Apple device,
compare SHA-256, and repeat after sleep/wake. Do not log peer identities or
claim a working transfer on the basis of discovery alone.

- [Apple Platform Security: AirDrop](https://support.apple.com/guide/security/airdrop-security-sec2261183f4/web)
- [XNU: out-of-line IOKit inputs](https://github.com/apple-oss-distributions/xnu/blob/main/iokit/Kernel/IOUserClient.cpp)
- [NVIDIA: CUDA on macOS](https://docs.nvidia.com/cuda/archive/10.2/cuda-installation-guide-mac-os-x/index.html)
