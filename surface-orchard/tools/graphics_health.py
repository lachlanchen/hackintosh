"""Observe KBL Surface graphics and veto unsafe trials without asking the GPU for work."""
import json
import subprocess
import time

SECONDS = 12
NS = 1_000_000_000
ACCEL = "IOAcceleratorFamily2"
INTEL = "AppleIntelKBLGraphics"
PANEL = INTEL + "Framebuffer"
IMAGES = {f"/System/Library/Extensions/{name}.kext/Contents/MacOS/{name}": name
          for name in (ACCEL, INTEL, PANEL)}
PREDICATE = "processID == 0 AND (" + " OR ".join(
    f'senderImagePath == "{path}"' for path in IMAGES) + ")"
FAULTS = ("Signaling hardware error on channel", "GPURestart", "no channel associated with stamp_idx",
          "a graphics error occurred", "GPU Hang", "GPU Reset")
UNAVAILABLE = "Incomplete Intel graphics sample. No clearance for hardware tests."
UNSTABLE = "Graphics recovery error. Save work and stop hardware tests on this boot."


class RecoveryFault(ValueError):
    """Positive recovery evidence, distinct from a missing trace."""


def recovery_message(message):
    # Display pipe change notifications can also have log level Fault.
    # Channel 22 was observed here, not a fixed GPU ID.
    return any(key in message for key in FAULTS)


def validate(raw, start, end):
    """Require live kernel events on this Intel Mac's mach_absolute_time clock."""
    lines = raw.splitlines()
    if lines and lines[0].startswith(b"Filtering the log data using "):
        lines.pop(0)
    if len(lines) < 3 or not 10*NS <= end-start <= (SECONDS+3)*NS:
        raise ValueError(UNAVAILABLE)
    try:
        trailer = json.loads(lines.pop())
        if (trailer != {"count": len(lines), "finished": 1} or
                any(type(n) is not int for n in trailer.values())):
            raise ValueError(UNAVAILABLE)
        last = start
        gap = False
        for line in lines:
            event = json.loads(line)
            name = IMAGES[event["senderImagePath"]]
            message = event["eventMessage"]
            tick = event["machTimestamp"]
            if (event["eventType"] != "logEvent" or event["processImagePath"] != "/kernel"
                    or type(event["processID"]) is not int or event["processID"] != 0
                    or type(tick) is not int or not start <= tick <= end or not isinstance(message, str)):
                raise ValueError(UNAVAILABLE)
            if recovery_message(message):
                raise RecoveryFault(UNSTABLE)
            if name == PANEL:
                gap |= tick-last > 2*NS
                last = max(last, tick)
        if gap or end-last > 2*NS:
            raise ValueError(UNAVAILABLE)
    except (KeyError, TypeError, UnicodeError, json.JSONDecodeError):
        raise ValueError(UNAVAILABLE) from None


def check():
    # log show can take minutes after a wall clock adjustment. Never poll
    # IOAccelerator for counters: ioreg itself blocked behind WindowServer.
    print(f"Observing Intel graphics for {SECONDS}s. No hardware requests.", flush=True)
    start = time.monotonic_ns()
    try:
        sample = subprocess.run(["/usr/bin/log", "stream", "--style", "ndjson", "--no-backtrace",
                                 "--timeout", str(SECONDS), "--predicate", PREDICATE],
                                check=True, capture_output=True, timeout=SECONDS+3)
    except (OSError, subprocess.SubprocessError):
        raise ValueError(UNAVAILABLE) from None
    validate(sample.stdout, start, time.monotonic_ns())


def trial_check(session):
    """Only attended requests use the existing private, per-boot trial stop."""
    import bluetooth_health
    from check_stall import observe
    from trial_fusion import stopped
    if not bluetooth_health.check(session):
        raise ValueError("System file integrity not confirmed. No hardware trial.")
    try:
        check()
    except RecoveryFault:
        stopped({"boot_session": session}, record=True)
        raise
    # The attended commands already require admin authorization. This never prompts.
    print("Intel graphics sample complete. Checking thermal limits; no device request.", flush=True)
    if observe(2) != 0:
        raise ValueError("Thermal preflight did not pass. No device request.")
    print("Thermal sample complete. No device request yet.", flush=True)


def report():
    try:
        check()
    except ValueError as error:
        print(error)
        return 77
    print("No graphics restart signal in this sample. Physical display and future stability not tested.")
    return 0


def before_compute():
    # The GPU examples are also used on Macs without this framebuffer.
    build = subprocess.check_output(["/usr/bin/sw_vers", "-buildVersion"], timeout=4).strip()
    if build != b"24G720":
        return 0
    cpu = subprocess.check_output(["/usr/sbin/sysctl", "-n", "machdep.cpu.brand_string"], timeout=4)
    return report() if b"i7-8650U" in cpu else 0


if __name__ == "__main__":
    raise SystemExit(before_compute())
