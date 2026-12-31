"""Add an independent radio trial to a verified predecessor. Never replace a boot entry."""
import argparse
from hashlib import sha256
from pathlib import Path
import plistlib
import subprocess
from uuid import UUID

from fusion_state import ONE_GPU_UUID, require
from independent_devices import (CAPTURE_UUID, HOME_UUID, PASSIVE_UUID, PEER_UUID, READY_UUID, RUN_UUID,
                                 POWER_UUID, RELAY_UUID, SHARE_UUID, STEADY_UUID, VISIT_UUID, WIRELESS_UUID)
from gp106_imports import CAPTURE, ONE, POWER_STATE
from boot_imports import nm
from stage_front_id import PrimaryTrial, Trial
import stage_home as home
from stage_home import auto, lease, pace


WIRELESS = PrimaryTrial("wifi", lease.base.MANUAL, "Independent devices, IEEE 802.11, passive cache", "-1")
BINARY = "bf8ef332524e7cb9fe7569cb5b97701becda67f3eb4ece2c4c5199df2129683a"
TREE = "f5c96a512d54e206d962321fc8965f278c0e12de765b09e93be735b865550e9b"
SHARE = PrimaryTrial("share", lease.base.MANUAL, "Independent devices, early peer, passive cache", "-1")
SHARE_BINARY = "1d8a54339bd9c814ef1b5b530a2157670eb8c17bc3f66865e1b74eff5dbb5d70"
SHARE_TREE = "13bed73f4c5ea9e361bd83e2df2decb6a4e30091c14ed5747a082da627abfcf2"
READY = PrimaryTrial("ready", lease.base.MANUAL, "Independent devices, peer setup, passive comparison", "-1")
READY_CACHE = (20480, "4c1be11f1adb09a2926f7683a3ee38664e8408620e80bb3c9e394cedc9d12532")
READY_BINARY = "fdc822ef15b64461c39f25443dfcea3b1fedc13cf7a35f01be86590cbc490c2f"
READY_TREE = "5d58a892e5c202914a3ea2ac4e52e2af4913d0c6ee242a1bc8b07fd693236f6e"
PEER = PrimaryTrial("peer", lease.base.MANUAL, "Independent devices, peer startup and optional board copies", "-2")
RUN = Trial("run", lease.base.MANUAL, "Independent devices, direct boot, peer and GTX on request", "-2")
VISIT = Trial("visit", lease.base.MANUAL, "Independent devices, short peer windows and GTX on request", "-2")
STEADY = Trial("steady", lease.base.MANUAL, "Independent devices, staged peer and GTX on request", "-2")
RELAY = Trial("relay", lease.base.MANUAL, "Independent devices, deferred peer and GTX status on request", "-2")
GPU_BIN = lease.board.KEXT + "/Contents/MacOS/" + lease.base.MANUAL
PEER_CACHE = (22528, "6bafd84018c37e49883f448c93fe7481386094fee6d1678bcfd18d4dfd30c677")
PEER_BINARY = "981d68edda5979218dbfd1c164ee649b1aaf0d2efd870b1e67c52c7b6ab0474a"
PEER_TREE = "1a3742f0a888c1cc1f4b9c81640e9774dc982b62f7a8e98f964ee3174d852923"
RUN_BINARY = "b50ea4dcb6558a4312efb3c00c1f9bad83354d28e9bbf2f306f4d30617cdfc9f"
RUN_TREE = "af58ee84d64bc2cdc6104c99f77c8367dbd43b487d282c1b6f17d049649fd656"
VISIT_BINARY = "d562884cde411f9806dee7b3f5cf475b8d883caee2b822c27dc9f7b86048045b"
VISIT_TREE = "01a288e5f236a4c0e3f1dc2fe444d4decf093ed4ea29caf191a3a1a223c3d5d7"
STEADY_BINARY = "41c8c2e83fcd78af420a63f6b739eb5d9444e8a4b4e49f88498df139a0d024fc"
STEADY_TREE = "4e5c54167b9f0f7616fd9873baf366a5f7483acd30083467fb56e4279b2923c9"
RELAY_BINARY = "3eadfdc60c76e3870f66ba95acfdc542826f6909fcb4879e2240eaf58b3bd9d0"
RELAY_TREE = "bfe9921bcd0cd6f5166c1220355aa94c7307cafc11a1b2dc583d5cec04863917"
CONTROLLER = {"__ZN17IO80211Controller16getAwdlInterfaceEv",
              "__ZN17IO80211Controller16setAwdlInterfaceEP23IO80211VirtualInterface"}


def verify_change(previous, candidate):
    """Compare independently compiled images, never patch a binary on disk."""
    require(sha256(previous).hexdigest() == home.BINARY and sha256(candidate).hexdigest() == BINARY,
            "Unexpected source or wireless binary")
    # LC_UUID and the two 32-bit auto-medium arguments, publication and link update.
    ranges = ((0x488, UUID(HOME_UUID).bytes, UUID(WIRELESS_UUID).bytes),
              (0x52bf, bytes.fromhex("bf20000000"), bytes.fromhex("bf80000000")),
              (0x53e7, bytes.fromhex("be20000000"), bytes.fromhex("be80000000")))
    cursor = 0
    for offset, old, new in ranges:
        end = offset + len(old)
        require(previous[cursor:offset] == candidate[cursor:offset] and
                previous[offset:end] == old and candidate[offset:end] == new, "Unexpected medium change")
        cursor = end
    require(previous[cursor:] == candidate[cursor:], "Unexpected code after medium change")


def project(original, config, *, share=False, ready=False, peer=False, run=False, visit=False, steady=False, relay=False):
    key = lease.base.WIFI_BIN
    require(sum((share, ready, peer, run, visit, steady, relay)) <= 1, "Select one predecessor")
    if visit or steady or relay:
        if relay:
            source, binary, expected = STEADY_TREE, STEADY_BINARY, RELAY_TREE
            changes = {key: RELAY_BINARY, GPU_BIN: POWER_STATE[1]}
        else:
            source, binary = (VISIT_TREE, VISIT_BINARY) if steady else (RUN_TREE, RUN_BINARY)
            changes = {key: STEADY_BINARY if steady else VISIT_BINARY}
            expected = STEADY_TREE if steady else VISIT_TREE
        require(len(original) == 391 and "Cache.efi" not in original and
                lease.base.fingerprint(original) == source and original.get(key) == binary and
                original.get(GPU_BIN) == CAPTURE[1] and original.get("config.plist") == sha256(config).hexdigest(),
                "Expected the preceding desktop without preboot tools")
        lease.check_picker(plistlib.loads(config))
        files = original | changes
        require(lease.base.fingerprint(files) == expected, "Unexpected desktop projection")
        return files
    if run:
        source, binary, cache, expected = PEER_TREE, PEER_BINARY, PEER_CACHE, RUN_TREE
        require(original.get(GPU_BIN) == CAPTURE[1], "Unexpected board driver in Peer")
        changes = {key: RUN_BINARY}
    elif peer:
        source, binary, cache, expected = READY_TREE, READY_BINARY, READY_CACHE, PEER_TREE
        require(original.get(GPU_BIN) == ONE[1], "Unexpected board driver in Ready")
        changes = {key: PEER_BINARY, "Cache.efi": PEER_CACHE[1], GPU_BIN: CAPTURE[1]}
    elif ready:
        source, binary, cache, expected = SHARE_TREE, SHARE_BINARY, home.CACHE, READY_TREE
        changes = {key: READY_BINARY, "Cache.efi": READY_CACHE[1]}
    else:
        source, binary = (TREE, BINARY) if share else (home.TREE, home.BINARY)
        cache, expected = home.CACHE, SHARE_TREE if share else TREE
        changes = {key: SHARE_BINARY if share else BINARY}
    require(len(original) == 392 and lease.base.fingerprint(original) == source and
            original.get(key) == binary and original.get("Cache.efi") == cache[1] and
            original.get("config.plist") == sha256(config).hexdigest(), "Unexpected source profile")
    lease.check_picker(plistlib.loads(config))
    files = original | changes
    if run:
        del files["Cache.efi"]
    require(lease.base.fingerprint(files) == expected, "Unexpected Wi-Fi projection")
    return files


def check(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == TREE and
            lease.inventory(folder) == files, "Unexpected Wi-Fi profile")


def check_share(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == SHARE_TREE and
            lease.inventory(folder) == files, "Unexpected Share profile")


def check_ready(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == READY_TREE and
            lease.inventory(folder) == files, "Unexpected Ready profile")


def check_peer(folder, files):
    require(folder.resolve(strict=True) == folder and lease.base.fingerprint(files) == PEER_TREE and
            lease.inventory(folder) == files, "Unexpected Peer profile")


def check_run(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 391 and "Cache.efi" not in files and
            lease.base.fingerprint(files) == RUN_TREE and lease.inventory(folder) == files, "Unexpected Run profile")


def check_visit(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 391 and "Cache.efi" not in files and
            lease.base.fingerprint(files) == VISIT_TREE and lease.inventory(folder) == files, "Unexpected Visit profile")


def check_steady(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 391 and "Cache.efi" not in files and
            lease.base.fingerprint(files) == STEADY_TREE and lease.inventory(folder) == files, "Unexpected Steady profile")


def check_relay(folder, files):
    require(folder.resolve(strict=True) == folder and len(files) == 391 and "Cache.efi" not in files and
            lease.base.fingerprint(files) == RELAY_TREE and lease.inventory(folder) == files, "Unexpected Relay profile")


def desktop(profile):
    if profile == "receipt.cfg":
        from stage_mesh import RECEIPT, check_receipt
        return RECEIPT, check_receipt
    if profile == "pulse.cfg":
        from stage_mesh import PULSE, check_pulse
        return PULSE, check_pulse
    if profile == "retry.cfg":
        from stage_mesh import RETRY, check_retry
        return RETRY, check_retry
    if profile == "signal.cfg":
        from stage_mesh import SIGNAL, check_signal
        return SIGNAL, check_signal
    if profile == "carry.cfg":
        from stage_mesh import CARRY, check_carry
        return CARRY, check_carry
    if profile == "wave.cfg":
        from stage_mesh import WAVE, check_wave
        return WAVE, check_wave
    if profile == "near.cfg":
        from stage_mesh import NEAR, check_near
        return NEAR, check_near
    if profile == "send.cfg":
        from stage_mesh import SEND, check_send
        return SEND, check_send
    if profile == "burst.cfg":
        from stage_mesh import BURST, check_burst
        return BURST, check_burst
    if profile == "reply.cfg":
        from stage_mesh import REPLY, check_reply
        return REPLY, check_reply
    if profile == "flow.cfg":
        from stage_mesh import FLOW, check_flow
        return FLOW, check_flow
    if profile == "join.cfg":
        from stage_mesh import JOIN, check_join
        return JOIN, check_join
    if profile == "wake.cfg":
        from stage_mesh import WAKE, check_wake
        return WAKE, check_wake
    if profile == "host.cfg":
        from stage_mesh import HOST, check_host
        return HOST, check_host
    if profile == "port.cfg":
        from stage_mesh import PORT, check_port
        return PORT, check_port
    if profile == "twin.cfg":
        from stage_mesh import TWIN, check_twin
        return TWIN, check_twin
    if profile == "combo.cfg":
        from stage_mesh import COMBO, check_combo
        return COMBO, check_combo
    if profile == "start.cfg":
        from stage_mesh import START, check_start
        return START, check_start
    if profile == "hci.cfg":
        from stage_mesh import HCI, check_hci
        return HCI, check_hci
    if profile == "mesh.cfg":
        from stage_mesh import MESH, check as check_mesh
        return MESH, check_mesh
    if profile == "relay.cfg":
        return RELAY, check_relay
    if profile == "steady.cfg":
        return STEADY, check_steady
    require(profile in ("run.cfg", "visit.cfg"), "Unknown desktop profile")
    return (VISIT, check_visit) if profile == "visit.cfg" else (RUN, check_run)


def controller_imports(old, new):
    require(len(old) == 1082 and not old.intersection(CONTROLLER) and new == old | CONTROLLER,
            "Only the two reviewed AWDL controller methods may differ")


def validate(folder, files, *, share=False, ready=False, peer=False, run=False, visit=False, steady=False, relay=False):
    key = lease.base.WIFI_BIN
    require(sum((share, ready, peer, run, visit, steady, relay)) <= 1, "Select one radio")
    verify, radio = (check_share, SHARE_UUID) if share else (check, WIRELESS_UUID)
    if relay:
        verify, radio = check_relay, RELAY_UUID
    elif visit or steady:
        verify, radio = (check_steady, STEADY_UUID) if steady else (check_visit, VISIT_UUID)
    elif run:
        verify, radio = check_run, RUN_UUID
    elif peer:
        verify, radio = check_peer, PEER_UUID
    elif ready:
        verify, radio = check_ready, READY_UUID
    late = run or visit or steady or relay
    manual = peer or late
    gpu = POWER_UUID if relay else CAPTURE_UUID if manual else ONE_GPU_UUID
    lease.validate_bundle(folder, files, verify, (gpu, PASSIVE_UUID, radio),
                          pmu=True, audit=True, pace=True, owner=True, mirror=True, span=True,
                          proof=True, step=True, bridge=True, dock=True, one=True,
                          independent=True, policy=True, clock=True, home36=True, wireless=True,
                          share=share or ready or manual, ready=ready or manual, peer=manual,
                          late=late, visit=visit, steady=steady, relay=relay)
    if ready or manual:
        prior = STEADY if relay else VISIT if steady else RUN if visit else PEER if run else READY if peer else SHARE
        require(nm(prior.profile / key, "-ju") == nm(folder / key, "-ju"), "Unexpected controller imports")
    elif share:
        controller_imports(nm(WIRELESS.profile / key, "-ju"), nm(folder / key, "-ju"))
    else:
        verify_change((home.HOME.profile / key).read_bytes(), (folder / key).read_bytes())


def main():
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    profiles = parser.add_mutually_exclusive_group()
    profiles.add_argument("--share", action="store_true", help="Separate early peer trial based on Wi-Fi")
    profiles.add_argument("--ready", action="store_true", help="Named peer setup and read-only cache comparison")
    profiles.add_argument("--peer", action="store_true", help="Late controller check and optional USB capture")
    profiles.add_argument("--run", action="store_true", help="Direct OpenCore, manual peer start, no EFI reader")
    profiles.add_argument("--steady", action="store_true", help="Direct boot with a staged peer worker")
    profiles.add_argument("--relay", action="store_true", help="Direct boot, deferred BSD binding, GTX power status")
    profiles.add_argument("--visit", action="store_true", help="Run plus paired station receipt and short peer checks")
    cmd = parser.add_subparsers(dest="action", required=True)
    prepare = cmd.add_parser("prepare")
    prepare.add_argument("radios", nargs=2, type=Path, metavar="RADIO_BUILD")
    prepare.add_argument("--readers", nargs=2, type=Path, metavar="Cache.efi", help="Two matching profile readers")
    prepare.add_argument("--gpu", nargs=2, type=Path, metavar="GPU_BUILD", help="Two matching GPU builds")
    for action in ("review", "check", "publish"):
        cmd.add_parser(action)
    args = parser.parse_args()
    if args.action == "prepare" and (args.ready or args.peer) != bool(args.readers):
        parser.error("Only Ready and Peer preparation require --readers")
    if args.action == "prepare" and (args.peer or args.relay) != bool(args.gpu):
        parser.error("Only Peer and Relay preparation require --gpu")
    lease.platform()
    pace.audit.checked_helpers()
    prior, prior_check = (WIRELESS, check) if args.share else (home.HOME, home.check)
    trial, verify = (SHARE, check_share) if args.share else (WIRELESS, check)
    if args.relay:
        prior, prior_check = STEADY, check_steady
        trial, verify = RELAY, check_relay
    elif args.steady:
        prior, prior_check = VISIT, check_visit
        trial, verify = STEADY, check_steady
    elif args.visit:
        prior, prior_check = RUN, check_run
        trial, verify = VISIT, check_visit
    elif args.run:
        prior, prior_check = PEER, check_peer
        trial, verify = RUN, check_run
    elif args.peer:
        prior, prior_check = READY, check_ready
        trial, verify = PEER, check_peer
    elif args.ready:
        prior, prior_check = SHARE, check_share
        trial, verify = READY, check_ready
    source = prior.profile
    original = lease.inventory(source)
    prior_check(source, original)
    config = (source / "config.plist").read_bytes()
    options = dict(share=args.share, ready=args.ready, peer=args.peer, run=args.run, visit=args.visit,
                   steady=args.steady, relay=args.relay)
    files = project(original, config, **options)

    def review(folder, manifest):
        validate(folder, manifest, **options)

    if args.action == "prepare":
        inputs = auto.paired(args.radios, lease.base.RADIO, files)
        if args.peer or args.relay:
            inputs.update(auto.paired(args.gpu, lease.board.KEXT, files))
        if args.ready or args.peer:
            home.verified_app(args.readers, PEER_CACHE if args.peer else READY_CACHE)
            inputs["Cache.efi"] = args.readers[0].absolute()
        auto.assemble(source, trial.profile, inputs, files, config, review, verify)
    else:
        review(trial.profile, files)
    prior_check(source, original)
    if args.action in ("check", "publish"):
        from check_defaults import login_power, menu
        require(menu(visit=args.visit, steady=args.steady, relay=args.relay) and login_power() is not False,
                "Verify the menu and login power before USB use")
        pace.checked_media(files, original, args.action == "publish", trial, verify, prior, prior_check)
    else:
        print(f"Verified private {trial.slug}.cfg profile. No USB, EFI or live device change.")


if __name__ == "__main__":
    try:
        main()
    except (OSError, KeyError, TypeError, ValueError, subprocess.SubprocessError, plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: " + str(exc))
