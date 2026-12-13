"""Count fixed airportd failure signatures during one short, read-only observation."""
import argparse
from collections import Counter
import json
import subprocess


def signature(row):
    if not isinstance(row, dict):
        return None
    path = row.get("processImagePath")
    message = row.get("eventMessage")
    if not isinstance(path, str) or path.rsplit("/", 1)[-1] != "airportd" or not isinstance(message, str):
        return None
    msg = message.lower()
    if "no scan done event monitored" in msg:
        return "scan completion not monitored"
    if "apple80211bindtointerfacewithservice" in msg:
        if "driver version query failed" in msg:
            return "driver version query failed"
        if "hardware version query failed" in msg:
            return "hardware version query failed"
        return "other service binding message"
    if "apple80211bindtointerface" in msg:
        return "other interface binding message"
    if "io80211apiuserclient" in msg:
        return "Wi-Fi API client message"
    return None


def measure(seconds):
    if type(seconds) is not int or not 1 <= seconds <= 30:
        raise ValueError("Use a 1 to 30 second observation.")
    command = ["/usr/bin/log", "stream", "--style", "ndjson", "--no-backtrace",
               "--level", "info", "--type", "log", "--timeout", str(seconds),
               "--process", "airportd", "--predicate",
               'eventMessage CONTAINS[c] "Apple80211BindToInterface" OR '
               'eventMessage CONTAINS[c] "IO80211APIUserClient" OR '
               'eventMessage CONTAINS[c] "No scan done event monitored"']
    counts = Counter()
    # Do not collect whole logs, print event parameters or retain raw lines.
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as log:
        for line in log.stdout:
            try:
                label = signature(json.loads(line))
            except (ValueError, RecursionError):
                continue
            if label:
                counts[label] += 1
        if log.wait():
            raise ValueError("Cannot observe airportd on this system.")
    return counts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=5)
    try:
        counts = measure(parser.parse_args().seconds)
    except (OSError, ValueError) as error:
        raise SystemExit(str(error))
    for key, count in sorted(counts.items()):
        print(f"{key}: {count}")
    if not counts:
        print("No matching events observed.")
    print("System-wide diagnostics only. Absence of errors does not establish a successful bind.")


if __name__ == "__main__":
    main()
