"""Check the installed macOS service separately from the Surface USB transport."""
import json
import os
from pathlib import Path
import signal
import subprocess
from uuid import UUID

SERVICE = "/usr/sbin/bluetoothd"
REPORTS = Path("/Library/Logs/DiagnosticReports")
UNVERIFIED = "Cannot verify Apple's bluetoothd. Save work, check backups and pause hardware trials."


def signature():
    """Verify every architecture on the mounted system. Never modify the file or trust settings."""
    try:
        result = subprocess.run(["/usr/bin/codesign", "--verify", "--strict", "--all-architectures",
                                 "-R=anchor apple", SERVICE], capture_output=True, timeout=12)
    except (OSError, subprocess.SubprocessError):
        return "unavailable"
    if not result.returncode:
        return "valid"
    return "invalid" if b"invalid signature" in result.stderr else "unverified"


def crash_count(boot, folder=REPORTS):
    """Only count distinct, current-boot reports. Do not print paths, stacks or identities."""
    crashes, pageins, mismatches = set(), set(), set()
    paths = sorted(folder.glob("bluetoothd-*.ips"), reverse=True)[:64]
    for path in paths:
        try:
            if path.is_symlink() or not path.is_file():
                continue
            with path.open("rb") as src:
                raw = src.read(2_097_153)
            if len(raw) > 2_097_152:
                continue
            record = json.loads(raw.split(b"\n", 1)[1])
            if (not isinstance(record, dict) or record.get("procPath") != SERVICE or
                    UUID(str(record.get("bootSessionUUID"))) != boot):
                continue
            exception = record.get("exception")
            info = record.get("ktriageinfo")
            if not isinstance(exception, dict) or exception.get("signal") != "SIGBUS":
                continue
            ident = UUID(str(record.get("incident")))
            crashes.add(ident)
            if isinstance(info, str) and "APFS -" in info:
                if "Pagein of compressed inode failed" in info:
                    pageins.add(ident)
                if "compressed data hash mismatch" in info:
                    mismatches.add(ident)
        except (OSError, ValueError, IndexError, RecursionError):
            continue
    return len(crashes), len(pageins), len(mismatches)


def check(boot=None):
    status = signature()
    print("Apple bluetoothd signature:", status)
    crashes = pageins = mismatches = 0
    if boot is not None:
        try:
            crashes, pageins, mismatches = crash_count(UUID(str(boot)))
        except (OSError, ValueError):
            print("Bluetooth crash history not available.")
            return False
        print(f"This boot, recent reports: SIGBUS={crashes}, APFS compressed page-in failures={pageins}, "
              f"data mismatches={mismatches}.")
    if status != "valid":
        print(UNVERIFIED)
    if pageins or mismatches:
        print("APFS read failure reported on this boot. Do not retry firmware or run hardware trials.")
    elif crashes:
        print("Bluetooth bus error on this boot. No APFS cause confirmed. Pause hardware trials.")
    return status == "valid" and not (crashes or pageins or mismatches)


def profiler_ready():
    """A launchd PID alone can also mean the service is in a crash loop."""
    if signature() != "valid":
        return False
    try:
        boot = UUID(subprocess.check_output(["/usr/sbin/sysctl", "-n", "kern.bootsessionuuid"],
                                            text=True, timeout=4).strip())
        return bool(boot.int) and not any(crash_count(boot))
    except (ValueError, OSError, subprocess.SubprocessError):
        return False


def system_profile(*sections, timeout):
    # system_profiler itself spawns a per-section reader. A timeout on the
    # parent alone left copies blocked in Bluetooth after a daemon crash.
    from check_bluetooth import parse

    def service():
        raw = subprocess.check_output(["/bin/launchctl", "print", "system/com.apple.bluetoothd"],
                                      stderr=subprocess.DEVNULL, timeout=4)
        return parse(raw.decode())

    if not profiler_ready():
        raise ValueError("Bluetooth system verification failed. No profiler started.")
    before = service()
    if not before.running or before.pid <= 1:
        raise ValueError("Bluetooth service is not running. No profiler started.")
    args = ["/usr/sbin/system_profiler", "-json", *sections]
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                          start_new_session=True) as child:
        try:
            data, _ = child.communicate(timeout=timeout)
        except subprocess.TimeoutExpired:
            try:
                os.killpg(child.pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
            child.wait()
            raise
        if child.returncode:
            raise subprocess.CalledProcessError(child.returncode, args)
        if service() != before:
            raise ValueError("Bluetooth service changed during inspection.")
        return data
