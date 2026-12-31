"""One optional USB boot: guarded peer station, native USB HCI selection, fenced GTX and passive IR."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
from uuid import UUID

import check_defaults as defaults
import independent_devices as devices
import rehearse_station as review
import stage_clean
import surface_bluetooth as bt
import update_menu
from fusion_state import require
from stage_compute import APPLE, VARIABLE
from stage_daily import add_profile, fingerprint
from stage_front_id import Trial
from stage_wireless import GPU_BIN, RELAY, check_relay, lease
from update_camera_app import exchange
from usb_gpu_visibility import inventory

MESH = Trial("mesh", RELAY.driver, "Guarded peer, native USB Bluetooth and fenced power status", "-1")
HCI = Trial("hci", MESH.driver, "Mesh with HS06 internal Bluetooth matching", "-1")
START = Trial("start", HCI.driver, "HS06, stable AC startup and peer child identity", "-1")
COMBO = Trial("combo", START.driver, "Start with native HS06 composite USB setup", "-1")
TWIN = Trial("twin", START.driver, "Combo with both HS06 registry views", "-1")
TWIN_TREE = "5009ca8ff2fcd29aba988d09276b4d76864fb4e4a8688e5c646874bd8f066400"
PORT = Trial("port", START.driver, "HS06 legacy generic USB HCI transport trial", "-1")
PORT_TREE = "4f60ac6bac1123a730ffca60c9eb957a1f95cac6b7d9bd8f3fc7fb58fcb12334"
HOST = Trial("host", START.driver, "HS06 USB host transport compatibility", "-1")
HOST_TREE = "ff4f00c3515d66db1f6cfd259caae439404cc2dc892a571c050c32cc8a363459"
WAKE = Trial("wake", HOST.driver, "Host with station handoff and GP106 scrub observation", "-1")
JOIN = Trial("join", WAKE.driver, "Wake with verified Wi-Fi joins and GP106 capacity checks", "-1")
JOIN_TREE = "0fa3870653cc8cb0b1a62f2c89f653e70ef158a1d6f6fa62cca259f56bfadf04"
FLOW = Trial("flow", JOIN.driver, "Join with early peer addressing and GP106 line status", "-1")
FLOW_TREE = "3e994fe774741c87d09a22ee9ec32e6ddff2a30157df338477f6bf5ed41d7c62"
REPLY = Trial("reply", FLOW.driver, "Flow with immediate replies and complete peer turns", "-1")
REPLY_TREE = "322a323c1eb4430b14d52b747021687982aaccac94e8d76e80d1df6e5d3aaae7"
BURST = Trial("burst", REPLY.driver, "Reply with bounded two-frame peer traffic", "-1")
BURST_TREE = "25af3ed73118c40a3b8880e58279dad09ce97f115308586b1d1faefd203b5af2"
SEND = Trial("send", BURST.driver, "Burst with matched peer TX completion", "-1")
SEND_TREE = "5b961417979b3902f58472345a8ecb3b4326c0f895ee07be8caec4af2aaec647"
NEAR = Trial("near", SEND.driver, "Send with bounded first peer admission and verified RX envelope", "-1")
NEAR_TREE = "c6823795be3f9f10bd031b1e713bc099d1f0afa3402743a83c9d6738263df1a5"
WAVE = Trial("wave", NEAR.driver, "Near with bounded peer turns and radio metadata", "-1")
WAVE_TREE = "caefa45a5cc22e2203fd189be627c822d673121bf7c62322a8728e952854be90"
CARRY = Trial("carry", WAVE.driver, "Wave with matched concurrent peer transmit", "-1")
CARRY_TREE = "aefba1fa3631309fd156764a28f0ee2460e1445c3af55e06b81d8cc8124d57fb"
SIGNAL = Trial("signal", CARRY.driver, "Carry with measured direct peer timing", "-1")
SIGNAL_TREE = "05e831ec220846f75b4c0c1860beedb335cb97181213ae2b087ad0ada3a395a3"
RETRY = Trial("retry", SIGNAL.driver, "Signal with repeat-safe peer selection", "-1")
RETRY_TREE = "7784ea64395f5342cfb40cd739bf61da0587cb61b7a6346d9dfc3de9b3e32a12"
PULSE = Trial("pulse", RETRY.driver, "Retry with direct embedded schedules", "-1")
PULSE_TREE = "a026f6aee92cc501b561be5c12dbfef6bffd8d80e9fd6015a247b473c77ed6a6"
RECEIPT = Trial("receipt", PULSE.driver, "Pulse with delayed peer receipts", "-1")
RECEIPT_TREE = "bd14dd12a50663386423ccca4d97633c49993b197845c4d23d91d3fb2f5fbdca"
WAKE_TREE = "d27078c5b0cf2670ee05fcbe040449649d99b0b04cdbf275cce6fddc586bca6c"
COMBO_TREE = "2d9f1142c81b3e22e6d55fc27a8e79b5a3f781c93d8a44ab68d3de9781c7c6ee"
START_TREE = "3c08add4d6afec208b1c5e9556c9c2148343b94fc7b8883de7b961687250853f"
HCI_TREE = "a1c36e1bc2fcfcb3731ea6d8bcddd8ceb9398f471d66a3a2014b7f5f70ab4bd1"
TREE = "0cf51e1c4ba192f4b8d18cc94e825c04403f98d8bf9be54877ffbaf73c9086c7"
TRANSPORT = "bt-transport-override=0"


def config(data):
    cfg = plistlib.loads(data)
    lease.check_picker(cfg)
    variables = cfg["NVRAM"]
    args = variables["Add"][APPLE]["boot-args"]
    drivers = [(row["Path"], row["Enabled"], row["Arguments"])
               for row in cfg["UEFI"]["Drivers"] if row["LoadEarly"]]
    require(drivers == [(VARIABLE, True, ""), ("OpenRuntime.efi", True, "")]
            and variables["WriteFlash"] is False and cfg["UEFI"]["Quirks"]["ForceOcWriteFlash"] is False
            and not any(variables["Delete"].values()) and not variables["LegacySchema"]
            and variables["LegacyOverwrite"] is False and "bt-transport" not in args
            and not any(arg.startswith("dart=") for arg in args.split()),
            "Require volatile boot variables, unchanged mapper and no transport override")
    kernel = cfg["Kernel"]
    rows = [row for row in kernel["Add"] if "bluetoolfixup" in row["BundlePath"].lower()]
    require(not kernel["Force"] and len(rows) == 1 and rows[0]["BundlePath"] == "BlueToolFixup.kext"
            and rows[0]["Enabled"] is True and rows[0]["Comment"] == "V2.6.9",
            "Expected the recorded Bluetooth plugin")
    rows[0]["Enabled"] = False
    variables["Add"][APPLE]["boot-args"] = args + " " + TRANSPORT
    return plistlib.dumps(cfg, sort_keys=False)


def project(original, raw):
    require(devices.MESH_UUID == review.STATION, "Unexpected desktop station identity")
    candidate = review.projection(original, review.STATION_DIGEST)
    require(fingerprint(candidate) == review.PROJECTION and sha256(raw).hexdigest() == original["config.plist"],
            "Changed base profile or reviewed station")
    encoded = config(raw)
    files = candidate | {"config.plist": sha256(encoded).hexdigest()}
    require(fingerprint(files) == TREE and len(files) == 391 and
            {k for k in original if original[k] != files[k]} == {"config.plist", review.WIFI_BIN, GPU_BIN},
            "Unexpected Mesh changes")
    return files, encoded


def helper(name):
    require(name in review.HELPERS, "Unknown station helper")
    path = review.private_folder()/review.KIT/"helpers"/name
    info = update_menu.owned(path)
    require(info.st_mode & 0o100 and review.digest(path) == review.HELPERS[name], "Changed station helper")
    return path


def check(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 391 and
            fingerprint(files) == TREE and inventory(folder) == files, "Unexpected Mesh payload")


def verify(folder, files):
    check(folder, files)
    lease.base.validation(folder)
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", folder/lease.receipt.HID],
                   check=True, timeout=30)
    review.verify_gpu(folder/review.GPU, power_fenced=True)
    require(review.peer.verify(folder/review.RADIO, peer=True, independent=True, **review.peer.POLICY) == 1084,
            "Unexpected radio dependencies")
    image = review.peer.Image(folder/review.WIFI_BIN, 11)
    review.peer.check_linked_subtypes(image, peer_subtype=True)
    review.peer.check_bind_symbols(image.symbols, relay=True, bind_guard=True, hotspot=True,
                                   late_notice=True, tx_yield=True)
    require(str(UUID(bytes=review.peer.uuid(image))).upper() == devices.MESH_UUID and
            subprocess.check_output(["/usr/bin/xcrun", "dwarfdump", "-u", folder/GPU_BIN],
                                    text=True, timeout=20).split()[:3] == ["UUID:", devices.FENCED_UUID, "(x86_64)"],
            "Wrong radio or GTX identity")
    check(folder, files)


def prepare(kit, files, data):
    target = MESH.profile
    require(not target.is_symlink(), "Refuse linked Mesh directory")
    if not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest = Path(tmp)/"OC"
            for key in files:
                path = dest/key
                path.parent.mkdir(parents=True, exist_ok=True)
                if key == "config.plist":
                    path.write_bytes(data)
                else:
                    source = kit if key in (review.WIFI_BIN, GPU_BIN) else RELAY.profile
                    shutil.copyfile(source/key, path, follow_symlinks=False)
            verify(dest, files)
            exchange(dest, target, exclusive=True)
    check(target, files)


def hci_project(original, raw):
    require(len(original) == 391 and fingerprint(original) == TREE and bt.PLIST not in original and
            sha256(raw).hexdigest() == original["config.plist"], "Need the complete reviewed Mesh source")
    changes = {"config.plist": bt.extend(raw, mesh=True), bt.PLIST: bt.payload()}
    result = original | {k: sha256(v).hexdigest() for k, v in changes.items()}
    require(fingerprint(result) == HCI_TREE, "Unexpected HCI projection")
    return result, changes


def check_hci(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == HCI_TREE and inventory(folder) == files, "Unexpected HCI payload")


def check_start(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == START_TREE and inventory(folder) == files, "Unexpected Start payload")


def check_combo(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == COMBO_TREE and inventory(folder) == files, "Unexpected Combo payload")


def check_twin(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == TWIN_TREE and inventory(folder) == files, "Unexpected Twin payload")


def check_port(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == PORT_TREE and inventory(folder) == files, "Unexpected Port payload")


def check_host(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == HOST_TREE and inventory(folder) == files, "Unexpected Host payload")


def check_near(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == NEAR_TREE and inventory(folder) == files, "Unexpected Near payload")


def check_receipt(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == RECEIPT_TREE and inventory(folder) == files, "Unexpected Receipt payload")


def check_pulse(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == PULSE_TREE and inventory(folder) == files, "Unexpected Pulse payload")


def check_retry(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == RETRY_TREE and inventory(folder) == files, "Unexpected Retry payload")


def check_signal(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == SIGNAL_TREE and inventory(folder) == files, "Unexpected Signal payload")


def check_carry(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == CARRY_TREE and inventory(folder) == files, "Unexpected Carry payload")


def check_wave(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == WAVE_TREE and inventory(folder) == files, "Unexpected Wave payload")


def check_send(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == SEND_TREE and inventory(folder) == files, "Unexpected Send payload")


def check_burst(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == BURST_TREE and inventory(folder) == files, "Unexpected Burst payload")


def check_reply(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == REPLY_TREE and inventory(folder) == files, "Unexpected Reply payload")


def check_flow(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == FLOW_TREE and inventory(folder) == files, "Unexpected Flow payload")


def check_join(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == JOIN_TREE and inventory(folder) == files, "Unexpected Join payload")


def check_wake(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 392 and
            fingerprint(files) == WAKE_TREE and inventory(folder) == files, "Unexpected Wake payload")


def hci_trial(action, original):
    # The radio, GTX and camera executables are identical to Mesh. Do not
    # allow a new plugin or an unreviewed driver into this codeless test.
    source, target = MESH.profile, HCI.profile
    files, changes = hci_project(original, (source/"config.plist").read_bytes())
    require(not target.is_symlink(), "Refuse linked HCI directory")
    if action == "prepare" and not target.exists():
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            dest = Path(tmp)/"OC"
            for key in files:
                path = dest/key
                path.parent.mkdir(parents=True, exist_ok=True)
                if key in changes:
                    path.write_bytes(changes[key])
                else:
                    shutil.copyfile(source/key, path, follow_symlinks=False)
            check_hci(dest, files)
            lease.base.validation(dest)
            exchange(dest, target, exclusive=True)
    check_hci(target, files)
    lease.base.validation(target)
    if action == "prepare":
        print("Private HCI profile: Mesh plus the HS06 personality. No USB write.")
        return
    require(action in ("publish", "check") and defaults.menu(mesh=True), "Need Mesh menu")
    identity = stage_clean.paired()
    mounts = identity[0]
    usb = mounts[0]
    require(defaults.check(usb=usb, mesh=True, hci_staging=True) == 0 and stage_clean.paired() == identity,
            "Verify Mesh, recovery and current system first")
    if action == "publish":
        add_profile(*mounts, HCI, files, check_hci)
        require(defaults.check(usb=usb, mesh=True, hci_staging=True) == 0, "USB verification failed")
    lease.checked_entry(usb, HCI, files, check_hci)
    require(stage_clean.paired() == identity, "Recovery media changed")
    print("HCI readback passed. No reboot or hardware activation.")


def main(action, *, hci=False):
    if hci:
        require(action in ("prepare", "publish", "check"), "HCI does not change the menu")
        lease.platform(hci_staging=True)
    else:
        lease.platform()
    source = inventory(RELAY.profile)
    check_relay(RELAY.profile, source)
    files, data = project(source, (RELAY.profile/"config.plist").read_bytes())
    kit = review.private_folder()/review.KIT
    review.check_kit(kit, review.projection(source, review.STATION_DIGEST))
    if hci:
        verify(MESH.profile, files)
        return hci_trial(action, files)
    if action == "prepare":
        prepare(kit, files, data)
        print("Private Mesh profile ready. No boot or startup changes.")
        return
    verify(MESH.profile, files)
    if action == "menu":
        require(defaults.check() == 0 and defaults.menu(relay=True), "Current services not confirmed")
        update_menu.install(helper("OrchardWiFi"), restart=False)
        require(defaults.menu(mesh=True), "Next-login menu verification failed")
        return
    require(action in ("publish", "check") and defaults.menu(mesh=True), "Need the reviewed Mesh menu")
    identity = stage_clean.paired()
    mounts = identity[0]
    usb = mounts[0]
    if action == "publish":
        require(defaults.check() == 0, "Startup or integrity failed")
        defaults.check_usb(usb, recommend=False)
        lease.checked_entry(usb, RELAY, source, check_relay)
        require(stage_clean.paired() == identity, "Recovery media changed")
        add_profile(*mounts, MESH, files, check)
    require(defaults.check(usb=usb, mesh=True) == 0 and stage_clean.paired() == identity,
            "Post-write checks failed; do not use Mesh")
    print("Mesh readback passed. No selection, reboot or device request.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("prepare", "menu", "publish", "check"))
    parser.add_argument("--hci", action="store_true", help="Separate USB HCI matching trial on the Mesh driver set")
    try:
        args = parser.parse_args()
        main(args.action, hci=args.hci)
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
