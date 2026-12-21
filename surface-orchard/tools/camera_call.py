"""Read recent local Orchard video evidence. Never open a camera or identify a caller."""
from collections import Counter
from datetime import datetime
import json
import re
import subprocess
import time
from uuid import UUID

import camera_runtime as camera
import graphics_health as graphics

SUFFIX = f"/{camera.IDENTIFIER}.systemextension/Contents/MacOS/OrchardFrontExtension"
# Unified logging can name an export path rather than the installed copy.
BUILDS = {UUID("055E301F-75BB-389F-B827-C1ED28FDA3A3"): 11,
          UUID("442A6021-6D24-3913-A2A9-2D06791FEBFE"): 12,
          UUID("438B95FA-4BE6-33F0-B566-987F4CC8A447"): 13}
INSTRUMENTED = (12, 13)
PREDICATE = (f'process == "OrchardFrontExtension" OR ({graphics.PREDICATE} AND '
             '(messageType == fault OR messageType == error))')
POOL = "Orchard color stream: sustained sample allocation or conversion failure"
STATUS = {"idle", "streaming", "stream stopped", "stream idle timeout", "stream shutdown unconfirmed",
          "stream stopped for power transition", "station mapping changed", "watchdog unavailable"}
NORMAL = {"idle", "streaming", "stream stopped"}
ACTIVITY = re.compile(r"^CMIOExtensionProvider\.m:\d+:[^\n]{0,48}CMIOExtensionStream _initWithLocalizedName:")


def recent(raw, boot, start, end):
    counts = Counter()
    # A retained CMIO status block is not a frame or a measured frame rate.
    for line in raw.splitlines():
        try:
            row = json.loads(line)
            if not isinstance(row, dict) or UUID(row["bootUUID"]) != boot:
                continue
            when = datetime.strptime(row["timestamp"], "%Y-%m-%d %H:%M:%S.%f%z").timestamp()
            path, message = row["processImagePath"], row["eventMessage"]
            if not start <= when < end or not isinstance(path, str) or not isinstance(message, str):
                continue
            if path == "/kernel":
                if (type(row["processID"]) is int and row["processID"] == 0 and
                        row["eventType"] == "logEvent" and row["senderImagePath"] in graphics.IMAGES
                        and graphics.recovery_message(message)):
                    counts["graphics"] += 1
                continue
            if not path.endswith(SUFFIX):
                continue
            build = BUILDS[UUID(row["processImageUUID"])]
        except (ValueError, KeyError, TypeError, AttributeError, OverflowError):
            continue
        if build in INSTRUMENTED and message == POOL:
            counts[build,"pool"] += 1
        elif build in INSTRUMENTED and re.fullmatch(r"Orchard color stream ended: read=[0-9a-fA-F]{1,8}", message):
            counts[build,"read"] += 1
        elif row.get("subsystem") == "com.apple.cmio" and ACTIVITY.match(message):
            counts[build] += 1
    return counts


def evidence(minutes):
    if type(minutes) is not int or not 1 <= minutes <= 60:
        raise ValueError("Use a video window of 1 to 60 minutes")
    boot = UUID(camera.run("/usr/sbin/sysctl", "-n", "kern.bootsessionuuid").decode().strip())
    end = int(time.time())
    start = end - minutes * 60
    # One bounded query; do not render chat or remote desktop messages.
    entries = subprocess.run(["/usr/bin/log", "show", "--predicate", PREDICATE,
                              "--style", "ndjson", "--no-backtrace",
                              "--start", str(datetime.fromtimestamp(start)), "--end", str(datetime.fromtimestamp(end))],
                             check=True, capture_output=True, timeout=min(90, 20 + minutes*2))
    return recent(entries.stdout, boot, start, end)


def report(minutes):
    device = camera.camera_report()["front_camera_trial"]
    if device.get("scene_build") != camera.DUAL_VIDEO or device.get("front_scene") != camera.SCENE_ATTACHED:
        print("Current dual-camera driver not confirmed. No capture or restart.")
        return 77
    states = [device.get(key) for key in ("driver_status", "rear_capture")]
    for side, status in zip(("Front", "Rear"), states):
        print(f"{side}: {status if status in STATUS else 'unrecognized driver state'}")
    try:
        found = evidence(minutes)
    except (OSError, ValueError, subprocess.SubprocessError):
        print("Camera or graphics log unavailable. No call or frame assessment.")
        return 77
    print(f"Last {minutes} min, this boot:")
    for build in INSTRUMENTED:
        print(f"Camera {build} activity records {found[build]}, terminal read errors {found[build,'read']}, "
              f"sustained sample failures {found[build,'pool']}.")
    if found[11]:
        print(f"Camera 11 activity records {found[11]}. That release lacks the new error reports.")
    print("Registry status can outlast a call. Activity is not frame delivery. No camera opened.")
    if found["graphics"]:
        print("System graphics recovery messages:", found["graphics"],
              "(not a reset count). Stop hardware tests. Not proof of a camera or call failure.")
    if (any(found[b,"pool"] or found[b,"read"] for b in INSTRUMENTED) or
            any(status not in NORMAL for status in states)):
        print("Local camera issue indicated. Do not restart the extension during a call.")
        return 77
    if found["graphics"]:
        return 77
    if not any(found[b] for b in INSTRUMENTED):
        print("No instrumented stream activity retained. Result unknown.")
        return 77
    print("No local failure identified in these records. App, connection and remote picture not tested.")
    return 0
