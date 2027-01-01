"""Manual cross-device checks. No recipient lookup or clipboard reads."""
import os
from pathlib import Path
import secrets
import stat
import subprocess
import sys
import tempfile
import time

import graphics_health
import peer_traffic


def ticket():
    def segment():
        return "".join(secrets.choice("ABCDEFGHJKLMNPQRSTUVWXYZ") for _ in range(4))
    return segment() + "-" + segment()


def _native(source, mode, code, *, before_open=None):
    with tempfile.TemporaryDirectory(prefix="orchard-share-") as folder:
        exe = Path(folder) / "OrchardShare"
        subprocess.run(["/usr/bin/xcrun", "clang", "-fobjc-arc", "-Wall", "-Wextra", "-Werror",
                        Path(__file__).with_name(source), "-framework", "AppKit", "-framework", "CoreGraphics",
                        "-o", exe],
                       check=True, timeout=60)
        if before_open is not None:
            before_open()
        return subprocess.run([exe, mode], input=code.encode("ascii"), timeout=200).returncode


def panel(code, *, available_only=False, returned=None, before_open=None):
    mode = "--available" if available_only else "--panel"
    if returned is not None and not available_only:
        mode = "--return-panel"
        code += returned
    return _native("share_test.m", mode, code, before_open=before_open)


def clipboard_return():
    from check_continuity import observe
    if observe(handoff_only=True) != 0:
        print("Local Handoff prerequisites missing. Clipboard unchanged.")
        return 77
    result = _native("share_clipboard.m", "--return-word", ticket().replace("-", ""))
    if result:
        print({71: "Mac pasteboard write failed. The old contents may have been cleared.",
               72: "Mac copy succeeded. No test text reported on the other device.",
               73: "Mac copy succeeded. No return confirmed before cancellation or timeout.",
               74: "Mac copy succeeded. Returned word did not match.",
               77: "Test stopped before the Mac copy. Clipboard unchanged."}.get(
                   result, "Clipboard helper interrupted. Copy status unknown."))
        return 77
    print("Exact word supplied in the local dialog. Device and transport not independently verified.")
    return 0


def panel_failed(status):
    if not status:
        return False
    reason = {80: "Apple's AirDrop service was unavailable for the test file.",
              81: "Apple reported cancellation; it did not identify which device cancelled.",
              82: "Apple reported a transport timeout.",
              83: "Apple reported a connection failure.",
              84: "Apple reported a sharing failure without a recognized cause.",
              85: "No completion or failure callback from Apple within 180 seconds."}
    print(reason.get(status, "AirDrop helper stopped without a classified result."), "Delivery not confirmed.")
    return True


def _receive(folder, name, expected):
    """Read only a single, new regular file. Never enumerate Downloads."""
    try:
        seen = os.stat(name, dir_fd=folder, follow_symlinks=False)
    except FileNotFoundError:
        return None
    if (not stat.S_ISREG(seen.st_mode) or seen.st_uid != os.getuid() or
            seen.st_nlink != 1 or seen.st_size > len(expected)):
        return False
    if seen.st_size < len(expected):
        return None
    fd = os.open(name, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW, dir_fd=folder)
    try:
        def same(info):
            return (os.path.samestat(seen, info) and info.st_nlink == 1 and
                    info.st_uid == seen.st_uid and info.st_size == seen.st_size and
                    info.st_mtime_ns == seen.st_mtime_ns and info.st_ctime_ns == seen.st_ctime_ns)
        return (same(os.fstat(fd)) and os.read(fd, len(expected) + 1) == expected and
                same(os.fstat(fd)) and same(os.stat(name, dir_fd=folder, follow_symlinks=False)))
    finally:
        os.close(fd)


def round_trip():
    from trial_fusion import device_lock
    with device_lock():
        return _round_trip()


def _transfer_path(live):
    """Do not carry a validated Apple claim across a recycled en/awdl name."""
    import check_airdrop as air
    nodes = air.registry("-c", "MarvellW8897Controller", 6)
    station = air.linked_port(nodes)
    peer = air.peer_identity(nodes)
    if not station or not peer or peer[1] != "OrchardPeerPort":
        return None
    claim = air.claimed_history(nodes[0])
    if claim is None or not air.binding_complete(live, nodes[0]) or not air.peer_boot(live, nodes):
        return None
    # A rejoin can keep both registry IDs. Ignore scan and latency counters.
    joined = None
    if "OrchardJoinTotals" in nodes[0]:
        joined = peer_traffic.join_identity(nodes[0])
        if not joined:
            return None
    controller = air.bluetooth_identity()
    return (station, peer, claim, joined, controller) if controller else None


def _round_trip():
    import check_airdrop as air
    if air.observe() != 0:
        print("Local AirDrop prerequisites missing. No file created or chooser opened.")
        return 77
    live = air.report()
    if not live or live.get("macos_build") != "24G720" or not live.get("boot_session"):
        print("No matching Surface boot for a monitored AirDrop test. No file shared.")
        return 77
    path = _transfer_path(live)
    if not path:
        print("No stable Marvell peer and Bluetooth controller. No file shared.")
        return 77
    code, suffix = ticket(), ticket()
    name = f"Orchard-AirDrop-{suffix}.txt"
    expected = f"Orchard AirDrop check: {code}\n".encode("ascii")
    folder = os.open(Path.home() / "Downloads", os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        try:
            os.stat(name, dir_fd=folder, follow_symlinks=False)
        except FileNotFoundError:
            pass
        else:
            print("Test name already in use. No file shared.")
            return 77
        print("Choose your iPad in AirDrop. Share that same file back to the Mac, unchanged.", flush=True)
        with (peer_traffic.meter() as sample,
              graphics_health.live_watch(400, session=live["boot_session"]) as watch):
            # Compiling the meter and AppKit helper can outlast the original link.
            def before_open():
                watch.permit(fresh=True)
                if _transfer_path(live) != path:
                    raise ValueError("Station, AirDrop peer or Bluetooth changed. No chooser opened.")
                watch.permit()

            before = sample()
            status = panel(code, returned=suffix, before_open=before_open)
            watch.permit(fresh=True)
            after = sample()
            peer_traffic.note("Outbound chooser", before, after)
            if panel_failed(status):
                return 77
            deadline = time.monotonic() + 120
            while time.monotonic() < deadline:
                watch.permit()
                result = _receive(folder, name, expected)
                if result is not None:
                    break
                time.sleep(0.5)
            else:
                result = None
            peer_traffic.note("Return wait", after, sample())
        if result:
            print("Exact test file returned to Downloads. Sender and transport not independently verified.")
            return 0
        print("No matching return file confirmed. Panel completion alone does not prove delivery.")
        return 77
    finally:
        os.close(folder)


def run(method, *, paired=False, return_word=False):
    if method not in ("airdrop", "clipboard"):
        raise ValueError("Select a single sharing test")
    if paired and method != "airdrop":
        raise ValueError("Round trip requires AirDrop")
    if return_word and (method != "clipboard" or paired):
        raise ValueError("The return word is only for Universal Clipboard")
    if (os.geteuid() == 0 or os.getuid() != os.geteuid() or not sys.stdin.isatty()
            or not sys.stdout.isatty() or os.stat("/dev/console").st_uid != os.getuid()):
        raise ValueError("Run this check in Terminal as the signed-in Mac user, without sudo")
    try:
        if paired:
            return round_trip()
        if return_word:
            return clipboard_return()
        if method == "clipboard":
            print("This replaces the Mac clipboard with temporary test text. It does not read the old contents.")
            if input("Type COPY to continue: ").strip() != "COPY":
                print("Cancelled. Clipboard unchanged.")
                return 77
            code = ticket()
            subprocess.run(["/usr/bin/pbcopy"], input=f"Orchard Clipboard check: {code}".encode("ascii"),
                           check=True, timeout=10)
            print("Paste now on the other device, for example in a new note.")
        else:
            code = ticket()
            print("Choose your device in Apple's AirDrop panel. Only a generated test file is shared.", flush=True)
            if panel_failed(panel(code)):
                return 77
            print("Panel closed. Open Orchard-AirDrop-Test.txt on the receiving device.")
        answer = input("Enter the Orchard label shown there (ABCD-EFGH), or Return if missing: ")
        if answer.strip().upper() != code:
            print("Receipt not confirmed. Do not enter an account or login code.")
            return 77
        print("Matching label reported by the operator. This does not verify the reverse direction.")
        return 0
    except (EOFError, KeyboardInterrupt):
        print("Receipt not confirmed.")
        return 77
