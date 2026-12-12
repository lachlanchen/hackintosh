"""Summarize bounded Intel powermetrics samples without writing a log or changing power settings."""
import re
import subprocess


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
