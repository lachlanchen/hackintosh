"""Check system file headroom and Intel power limits without logging or changing settings."""
import errno
import re
import subprocess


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
    if not 0 < min(used, maximum, per_process) or max(used, maximum, per_process) > 0x7fffffff:
        raise ValueError("Invalid file counters; no conclusion")
    available = max(0, maximum - used)
    print(f"System files: {used} of {maximum}; {available} slots available. Per-process ceiling: {per_process}.")
    if used >= maximum:
        print("System file limit reached. New opens can fail even in apps below their own limits.")
        return 2
    if used * 10 >= maximum * 9 or available < 256:
        print("Low system file headroom. Pause large builds and check for a custom startup limit.")
        return 2
    print("No system file pressure in this sample. This does not rule out an earlier peak.")
    return 0


def summarize(output):
    samples = []
    for block in output.split("*** Sampled system activity")[1:]:
        def number(expr):
            found = re.findall(expr, block, re.MULTILINE | re.IGNORECASE)
            return float(found[0]) if len(found) == 1 else None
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
    if any("PROCHOT" in flags or "THERMAL" in flags for _, _, _, flags in samples):
        print("Protective limit reported. Reduce load and check cooling; do not disable thermal protection.")
        return 2
    print("No THERMAL or PROCHOT flag in this short window. This cannot rule out an intermittent stall.")
    return 0
