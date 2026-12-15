"""Check system file headroom and Intel power limits without logging or changing settings."""
import ctypes
import errno
import re
import subprocess
import time


def _headroom(used, maximum, per_process):
    if not 0 < min(used, maximum, per_process) or max(used, maximum, per_process) > 0x7fffffff:
        raise ValueError("Invalid file counters; no conclusion")
    available = max(0, maximum - used)
    return available, used * 10 >= maximum * 9 or available < 256


def _reader():
    # During ENFILE a new child or pipe can fail. Read fixed integers in-process.
    read = ctypes.CDLL("/usr/lib/libSystem.B.dylib", use_errno=True).sysctlbyname
    read.argtypes = (ctypes.c_char_p, ctypes.c_void_p, ctypes.POINTER(ctypes.c_size_t),
                     ctypes.c_void_p, ctypes.c_size_t)
    read.restype = ctypes.c_int

    def counter(key):
        value = ctypes.c_int()
        size = ctypes.c_size_t(ctypes.sizeof(value))
        if read(key, ctypes.byref(value), ctypes.byref(size), None, 0):
            raise OSError(ctypes.get_errno(), "Unable to read system file counter")
        if size.value != ctypes.sizeof(value):
            raise ValueError("Unexpected file counter size; no conclusion")
        return value.value

    return lambda: (counter(b"kern.num_files"), counter(b"kern.maxfiles"), counter(b"kern.maxfilesperproc"))


def pressure_window(seconds):
    if type(seconds) is not int or not 1 <= seconds <= 30:
        raise ValueError("Select a pressure window from 1 to 30 seconds")
    start = None
    peak = alerts = 0
    longest_gap = 0.0
    try:
        read = _reader()
        for i in range(10 * seconds + 1):
            if i:
                delay = start + i / 10 - time.monotonic()
                if delay > 0:
                    time.sleep(delay)
            used, maximum, per_process = read()
            now = time.monotonic()
            available, low = _headroom(used, maximum, per_process)
            if not i:
                start, limits = now, (maximum, per_process)
            elif limits != (maximum, per_process):
                raise ValueError("File limits changed during sampling; repeat the check")
            else:
                longest_gap = max(longest_gap, now - previous)
            if used > peak:
                peak, peak_free, at = used, available, now - start
            alerts += int(low)
            previous = now
            # Do not fill gaps caused by a stall with a burst of duplicate readings.
            if longest_gap >= 0.25:
                break
    except OSError as exc:
        if exc.errno != errno.ENFILE:
            raise
        print("System file table full (ENFILE) during sampling.")
        return 2
    print(f"Peak system files: {peak} of {maximum} at +{at:.2f}s; slots available: {peak_free}. "
          f"Per-process ceiling: {per_process}.")
    print(f"Samples: {i+1} over {now-start:.2f}s; low headroom: {alerts}. Longest gap: {longest_gap:.3f}s.")
    if longest_gap >= 0.25:
        print("Sampling was interrupted. The gap itself does not identify the cause.")
        return 2 if alerts else 1
    if alerts:
        print("System file pressure observed. Pause large builds and check for a custom startup limit.")
        return 2
    print("No file pressure in the samples. Shorter spikes and other causes are possible.")
    return 0


def file_pressure():
    # Read aggregate counters only. Listing every open path can be costly
    # during a stall and would expose unrelated user activity.
    try:
        result = subprocess.run(["/usr/sbin/sysctl", "-n", "kern.num_files", "kern.maxfiles",
                                 "kern.maxfilesperproc"], capture_output=True, timeout=5)
    except OSError as exc:
        if exc.errno != errno.ENFILE:
            raise
        print("System file table full (ENFILE). Cannot start the counter reader.")
        return 2
    fields = result.stdout.splitlines()
    if result.returncode or len(fields) != 3 or any(not n.isdigit() or len(n) > 10 for n in fields):
        raise ValueError("Incomplete file counters; no conclusion")
    used, maximum, per_process = map(int, fields)
    available, low = _headroom(used, maximum, per_process)
    print(f"System files: {used} of {maximum}; {available} slots available. Per-process ceiling: {per_process}.")
    if used >= maximum:
        print("System file limit reached. New opens can fail even in apps below their own limits.")
        return 2
    if low:
        print("Low system file headroom. Pause large builds and check for a custom startup limit.")
        return 2
    print("No system file pressure in this sample. This does not rule out an earlier peak.")
    return 0


def summarize(output):
    samples = []
    for block in output.split("*** Sampled system activity")[1:]:
        def number(expr):
            found = re.findall(expr, block, re.MULTILINE | re.IGNORECASE)
            if len(found)!=1 or not re.fullmatch(r"\d+(?:\.\d+)?",found[0]):
                return None
            return float(found[0])
        mhz = number(r"^System Average frequency [^\n(]+\(([\d.]+) Mhz\)")
        if mhz is None or not 0 < mhz < 10000:
            continue
        watts = number(r"^Intel energy model derived package power [^\n:]+: ([\d.]+)W")
        temp = number(r"^CPU die temperature: ([\d.]+) C")
        # Never forward other powermetrics output or unrelated process data.
        limits = set(re.findall(r"^CPU LIMIT (THERMAL|PROCHOT|PL2_PL3|PL1|RATL)\s*$", block, re.MULTILINE))
        samples.append((mhz, temp, watts, limits))
    return samples


def observe(seconds):
    if type(seconds) is not int or not 1 <= seconds <= 15:
        raise ValueError("Select a sample count from 1 to 15")
    result = subprocess.run(["/usr/bin/sudo", "-n", "/usr/bin/powermetrics", "--samplers", "cpu_power,smc",
                             "-n", str(seconds), "-i", "1000"], capture_output=True, timeout=seconds + 15)
    if result.returncode:
        raise ValueError("No powermetrics access. Check local admin authorization; no setting was changed.")
    samples = summarize(result.stdout.decode(errors="replace"))
    if len(samples) != seconds:
        raise ValueError("Incomplete Intel frequency samples; no conclusion")
    print("CPU MHz    Die C    Package W    Reported limit flags")
    for mhz, temp, watts, limits in samples:
        t = "n/a" if temp is None else f"{temp:.1f}"
        w = "n/a" if watts is None else f"{watts:.2f}"
        print(f"{mhz:7.1f}    {t:>5}    {w:>9}    {', '.join(sorted(limits)) or '-'}")
    slow = sum(mhz < 500 and "PROCHOT" in flags for mhz, _, _, flags in samples)
    if slow:
        print(f"Below 500 MHz with PROCHOT in {slow}/{seconds} samples. The source of the limit is unknown.")
    if any("PROCHOT" in flags or "THERMAL" in flags for _, _, _, flags in samples):
        print("Protective limit reported. Reduce load and check cooling; do not disable thermal protection.")
        return 2
    if any(temp is not None and temp >= 100 for _, temp, _, _ in samples):
        print("At or above the i7-8650U junction limit. Pause heavy work and check cooling.")
        return 2
    if any(temp is None or temp <= 0 for _, temp, _, _ in samples):
        print("Incomplete die temperature readings. No thermal conclusion.")
        return 1
    print("No THERMAL or PROCHOT flag in this short window. This cannot rule out an intermittent stall.")
    return 0
