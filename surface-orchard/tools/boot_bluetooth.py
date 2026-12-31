"""Stage the Host-only Bluetooth launch helper, never replay it from the installer."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import stat
import subprocess
import tempfile
from uuid import uuid4

import bluetooth_health
from boot_power import admin, prior, swap, verify
from check_airdrop import powered_controller
from check_bluetooth import sample
from fusion_state import require
from orchard_postboot import registry
from surface_bluetooth import legacy_label, port_identity

LABEL = "art.lazying.surface-orchard.boot-bluetooth"
HELPER = Path("/Library/Application Support/SurfaceOrchard/boot-bluetooth")
JOB = Path("/Library/LaunchDaemons") / (LABEL + ".plist")
FIRST = "f846da1194959d46d0036cc7369f71db2014270ae857204e5e2541dbedea66d7"
SECOND = "b2fd784791fad8663c300d26e2a39e3dd1c227b495ba450c529ec929f174c90b"
PIN = "01a9750b1f7234b4e38840d6b3bc8003fa9237688df4a2ffd53cea429d99e8ca"
FLOW_PIN = "50d0c0e514795edfe941548589c066ef5554073b60addd38a3e99fe8a66749cd"
REPLY_PIN = "6541cf09c0d435bfc84c1ad44b3fa843c8a125233bc3cf9d81e3df5cd3dbe7c4"
BURST_PIN = "d323ccde1d2b13dce736d9ae961d10d548ccee8f8e5a5e75c1e11d3973ce091b"
SEND_PIN = "0009240aa33671f1b227eea9b96268cc4809bc906f27af9220fe579c8c19e70f"
NEAR_PIN = "a0fd91fda611e7add44f4f306f4ddcef3ab3ccdd53ed203a5f8a98dd195e5338"
WAVE_PIN = "98c9a68597464b58cf24b4fd7ead53e802ca5f06a022516f13bfe752f6e77a1a"
CARRY_PIN = "9adab33639ef09dfe7113a22b7e4001f1e3dbd65aa538d053a0dc30faed1552f"
SIGNAL_PIN = "9069b3e5145078c6da49bf0937f173f88e77caa5a6fae958ac41da281b7003fd"
RETRY_PIN = "dd98bf863f891b30f83463c5d90381818e0f94c3e174928062f86891cc0dd1b4"
PULSE_PIN = "577e645c9487629a025fe72958ed00e746866bec7e428259c75a5cb15ef1856b"
RECEIPT_PIN = "7d65d1ba274e4eed926d89a7bd095842337dcb21f460ae38d691ffb9c3981f9e"


def job():
    return plistlib.dumps(dict(Label=LABEL, ProgramArguments=[str(HELPER)], RunAtLoad=True,
                               LaunchOnlyOnce=True, ExitTimeOut=20))


def files():
    return [(HELPER, PIN, 0o755), (JOB, sha256(job()).hexdigest(), 0o644)]


def installed(*, join_only=False):
    expected = files()
    if not join_only and HELPER.is_file() and not HELPER.is_symlink():
        pin = sha256(HELPER.read_bytes()).hexdigest()
        if pin in (FLOW_PIN, REPLY_PIN, BURST_PIN, SEND_PIN, NEAR_PIN, WAVE_PIN, CARRY_PIN, SIGNAL_PIN, RETRY_PIN, PULSE_PIN, RECEIPT_PIN):
            expected[0] = (HELPER, pin, 0o755)
    for row in expected:
        verify(*row)
    subprocess.run(["/usr/bin/codesign", "--verify", "--strict", HELPER], check=True, timeout=10)
    return True


def confirmed():
    boot, _, visible, daemon = sample()
    require(visible and daemon.running and daemon.pid > 1 and not daemon.failed and
            bluetooth_health.check(boot) and not os.path.lexists("/private/etc/bluetool"),
            "Need a healthy service and no temporary Bluetooth settings")
    ports = registry("-c", "AppleUSBHostPort", 3)
    require(legacy_label(ports, registry("-c", "IOUSBDevice", 1)) == "host-compatible",
            "Need the physical Host desktop, not a legacy-only alias")
    pair, power = port_identity(ports), powered_controller()
    require(pair and power, "Verify powered USB before installation")
    return boot, daemon, pair, power


def publish(source, row):
    target, pin, mode = row
    stage = target.with_name(".orchard-bt-" + uuid4().hex)
    try:
        admin("/usr/bin/install", "-o", "root", "-g", "wheel", "-m", format(mode, "o"), source, stage)
        verify(stage, pin, mode)
        require(not os.path.lexists(target), "Another file appeared")
        admin("/bin/mv", "-n", stage, target)
        require(not os.path.lexists(stage), "Refusing to replace a startup file")
    finally:
        if os.path.lexists(stage):
            admin("/bin/rm", stage)


def run(action, source=None):
    require(os.getuid() == os.geteuid() != 0 and action in ("check", "enable", "upgrade", "restore", "rollback") and
            (source is not None) == (action in ("enable", "upgrade")),
            "Use the logged-in account; only enable and upgrade take a file")
    for path, _, _ in files():
        for folder in path.parents:
            st = folder.lstat()
            require(stat.S_ISDIR(st.st_mode) and not st.st_uid and not st.st_mode & 0o022,
                    "Untrusted startup folder")
    if source is not None:
        require(source.name == "boot-bluetooth" and source.is_file() and not source.is_symlink() and
                sha256(source.read_bytes()).hexdigest() == PIN, "Need the reviewed Bluetooth helper")
    if action in ("upgrade", "restore"):
        backup, previous = prior(HELPER, "boot-bluetooth", (FIRST, SECOND), action)
        verify(*files()[1])
        if action == "restore":
            verify(backup, previous, 0o755)
            swap(backup, PIN, previous, target=HELPER)
            print("Restored the previous Bluetooth helper. No service restart.")
            return
        verify(HELPER, previous, 0o755)
        before = confirmed()
        if not os.path.lexists(backup):
            publish(HELPER, (backup, previous, 0o755))
        verify(backup, previous, 0o755)
        swap(source.resolve(strict=True), previous, PIN, target=HELPER)
        try:
            installed(join_only=True)
            subprocess.run([HELPER, "--inspect"], check=True, timeout=20)
            require(confirmed() == before, "Controller or service changed during update")
        except BaseException:
            swap(backup, PIN, previous, target=HELPER)
            raise
        print("Updated the next-boot Bluetooth helper. No service restart.")
        return
    if action != "enable":
        installed(join_only=action != "check")
        if action == "rollback":
            for row in reversed(files()):
                verify(*row)
                admin("/bin/rm", row[0])
            print("Removed only the two matching startup files. No service restart.")
        else:
            print("Host Bluetooth next-boot files verified. No power or cold-boot result.")
        return
    require(not any(os.path.lexists(p) for p, _, _ in files()), "Need empty targets")
    before = confirmed()
    with tempfile.TemporaryDirectory() as tmp:
        plist = Path(tmp) / JOB.name
        plist.write_bytes(job())
        subprocess.run(["/usr/bin/plutil", "-lint", plist], check=True, timeout=5)
        created = []
        try:
            for src, row in zip((source.resolve(strict=True), plist), files()):
                publish(src, row)
                created.append(row)
                verify(*row)
                if row[0] == HELPER:
                    subprocess.run([HELPER, "--inspect"], check=True, timeout=20)
            installed(join_only=True)
            require(confirmed() == before, "Controller or service changed during installation")
        except BaseException:
            for row in reversed(created):
                verify(*row)
                admin("/bin/rm", row[0])
            raise
    print("Host Bluetooth helper installed for next boot. No activation, power change or reboot.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("action", choices=("check", "enable", "upgrade", "restore", "rollback"))
    parser.add_argument("helper", nargs="?", type=Path)
    args = parser.parse_args()
    try:
        run(args.action, args.helper)
    except (ValueError, OSError, subprocess.SubprocessError) as exc:
        raise SystemExit("Stopped: " + str(exc))
