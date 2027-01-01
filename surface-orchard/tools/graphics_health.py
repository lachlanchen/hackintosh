"""Observe KBL Surface graphics and veto unsafe trials without asking the GPU for work."""
from contextlib import contextmanager
import json
import os
import selectors
import subprocess
from threading import Condition, Event, Thread
import time

SECONDS = 12
NS = 1_000_000_000
GAP = 2*NS
GTX_SETTLE = 30*NS
MAX_LINE = 65536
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


def event(line, start, end):
    try:
        row = json.loads(line)
        name = IMAGES[row["senderImagePath"]]
        message, tick = row["eventMessage"], row["machTimestamp"]
        if (row["eventType"] == "logEvent" and row["processImagePath"] == "/kernel"
                and type(row["processID"]) is int and row["processID"] == 0
                and type(tick) is int and start <= tick <= end and isinstance(message, str)):
            return name, tick, recovery_message(message)
    except (KeyError, TypeError, UnicodeError, json.JSONDecodeError):
        pass
    raise ValueError(UNAVAILABLE)


def validate(raw, start, end, *, complete=True):
    """Require live kernel events on this Intel Mac's mach_absolute_time clock."""
    lines = raw.splitlines()
    if lines and lines[0].startswith(b"Filtering the log data using "):
        lines.pop(0)
    # A bad trailer or a short capture can never clear a trial, but must
    # not hide an authentic fault that made it out before the stream died.
    last, count, missing = start, 0, False
    for line in lines[:-1]:
        try:
            name, tick, fault = event(line, start, end)
        except ValueError:
            missing = True
            continue
        if fault:
            raise RecoveryFault(UNSTABLE)
        count += 1
        if name == PANEL:
            missing |= tick-last > GAP
            last = max(last, tick)
    try:
        trailer = json.loads(lines[-1]) if lines else None
    except (UnicodeError, json.JSONDecodeError):
        trailer = None
    if isinstance(trailer, dict) and "eventType" in trailer:
        if event(lines[-1], start, end)[2]:
            raise RecoveryFault(UNSTABLE)
    if (not complete or missing or count < 2 or not 10*NS <= end-start <= (SECONDS+3)*NS or
            end-last > GAP or trailer != {"count": count, "finished": 1} or
            any(type(n) is not int for n in trailer.values())):
        raise ValueError(UNAVAILABLE)


def command(seconds):
    return ["/usr/bin/log", "stream", "--style", "ndjson", "--no-backtrace",
            "--timeout", str(seconds), "--predicate", PREDICATE]


def check():
    # log show can take minutes after a wall clock adjustment. Never poll
    # IOAccelerator for counters: ioreg itself blocked behind WindowServer.
    print(f"Observing Intel graphics for {SECONDS}s. No hardware requests.", flush=True)
    start = time.monotonic_ns()
    try:
        sample = subprocess.run(command(SECONDS), check=True, capture_output=True, timeout=SECONDS+3)
    except (subprocess.TimeoutExpired, subprocess.CalledProcessError) as error:
        validate(error.output or b"", start, time.monotonic_ns(), complete=False)
    except OSError:
        raise ValueError(UNAVAILABLE) from None
    else:
        validate(sample.stdout, start, time.monotonic_ns())


class LiveWatch:
    """Retain only the framebuffer heartbeat and first recovery classification."""

    def __init__(self, seconds, on_fault):
        self.start = time.monotonic_ns()
        self.last = self.start
        self.seen = False
        self.seconds = seconds
        self.on_fault = on_fault
        self.error = None
        self.changed = Condition()
        self.done = Event()

    def fail(self, error):
        with self.changed:
            first_fault = isinstance(error, RecoveryFault) and not isinstance(self.error, RecoveryFault)
            if self.error is None or first_fault:
                self.error = error
            self.changed.notify_all()
        if first_fault:
            self.on_fault()

    def ingest(self, line, now):
        if line.startswith(b"Filtering the log data using "):
            return
        try:
            name, tick, fault = event(line, self.start, now)
        except ValueError as error:
            self.fail(error)
            return
        if fault:
            self.fail(RecoveryFault(UNSTABLE))
            return
        if name == PANEL:
            with self.changed:
                if tick-self.last > GAP and self.error is None:
                    self.error = ValueError(UNAVAILABLE)
                self.last = max(self.last, tick)
                self.seen = True
                self.changed.notify_all()

    def read(self, stream):
        data = b""
        with selectors.DefaultSelector() as ready:
            ready.register(stream, selectors.EVENT_READ)
            while not self.done.is_set():
                if time.monotonic_ns()-self.start > (self.seconds+1)*NS:
                    break
                if not ready.select(0.2):
                    continue
                new = os.read(stream.fileno(), 16384)
                if not new:
                    break
                *lines, data = (data + new).split(b"\n")
                for line in lines:
                    if len(line) <= MAX_LINE:
                        self.ingest(line, time.monotonic_ns())
                    else:
                        self.fail(ValueError(UNAVAILABLE))
                if len(data) > MAX_LINE:
                    break
        if not self.done.is_set() and data and len(data) <= MAX_LINE:
            self.ingest(data, time.monotonic_ns())

    def run(self):
        try:
            with subprocess.Popen(command(self.seconds), stdin=subprocess.DEVNULL,
                                  stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as process:
                try:
                    self.read(process.stdout)
                finally:
                    if process.poll() is None:
                        process.terminate()
                    try:
                        process.wait(timeout=1)
                    except subprocess.TimeoutExpired:
                        process.kill()
                        process.wait(timeout=1)
        except (OSError, ValueError, subprocess.SubprocessError):
            self.fail(ValueError(UNAVAILABLE))
        finally:
            if not self.done.is_set():
                self.fail(ValueError(UNAVAILABLE))

    def permit(self, *, fresh=False):
        after = time.monotonic_ns() if fresh else 0
        deadline = time.monotonic_ns()+GAP
        with self.changed:
            while True:
                if self.error is not None:
                    raise self.error
                now = time.monotonic_ns()
                if self.seen and self.last >= after and now-self.last <= GAP:
                    return
                if now >= deadline:
                    raise ValueError(UNAVAILABLE)
                self.changed.wait((deadline-now)/NS)

    def settle_gtx(self):
        """Require continuous framebuffer events through the post-release interval."""
        print(f"Watching Intel graphics for {GTX_SETTLE//NS}s after release. Keep watching the panel.", flush=True)
        until = time.monotonic_ns() + GTX_SETTLE
        with self.changed:
            while True:
                if self.error is not None:
                    raise self.error
                now = time.monotonic_ns()
                remaining = self.last + GAP - now
                if not self.seen or remaining <= 0 or now >= until + GAP:
                    raise ValueError(UNAVAILABLE)
                if self.last >= until:
                    return
                self.changed.wait(min(remaining, until + GAP - now)/NS)


@contextmanager
def live_watch(seconds, *, session=None):
    if type(seconds) is not int or not 3 <= seconds <= 400:
        raise ValueError("Invalid graphics observation duration")
    if session is not None:
        from trial_fusion import stopped
        if stopped({"boot_session": session}):
            raise ValueError("Hardware trials already stopped on this boot.")

    def stop_trial():
        if session is not None:
            stopped({"boot_session": session}, record=True)

    watch = LiveWatch(seconds, stop_trial)
    worker = Thread(target=watch.run, name="orchard-graphics-watch", daemon=True)
    worker.start()
    try:
        watch.permit()
        yield watch
        watch.permit(fresh=True)
    finally:
        watch.done.set()
        worker.join(timeout=3)
        if worker.is_alive():
            raise ValueError(UNAVAILABLE)
    if watch.error is not None:
        raise watch.error


def trial_check(session):
    """Only attended requests use the existing private, per-boot trial stop."""
    import bluetooth_health
    from check_stall import observe
    from trial_fusion import stopped
    if stopped({"boot_session": session}):
        raise ValueError("Hardware trials already stopped on this boot.")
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
    if stopped({"boot_session": session}):
        raise ValueError("Hardware trials stopped during the preflight.")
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
