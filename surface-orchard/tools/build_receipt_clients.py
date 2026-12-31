"""Build only. Keep experimental station recognition out of daily clients."""
import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile
from uuid import UUID

import rehearse_station as review
from fusion_state import require
from independent_devices import STATIONS
from verify_recovery import digest

IDENTITY = "892C8E59-6D50-3EF8-9BF4-06202D64B815"
RADIO = "27bad5d71951e783b13f5b01f1a1b99bbbec782da956a09ba7d2a40260c4272d"
CLIENTS = {"request-peer": "f9691632fa08d90e1621ce9174c8f7fd11d284502d7a8af98fc9220e1b9535d5",
           "peer-consent": "6b6053868f1b3b3567e182125431757e0d0ffe5ef4e98ed3b701bcf905914a84"}


def build(candidate):
    root = review.ROOT
    candidate = candidate.absolute()
    binary = candidate / Path(review.RADIO).name / "Contents/MacOS/MarvellW8897Kext"
    require(candidate.parent == root / "build" and binary.resolve(strict=True) == binary
            and digest(binary) == RADIO, "Expected reviewed receipt radio")
    image = review.peer.Image(binary, 11)
    require(UUID(bytes=review.peer.uuid(image)) == UUID(IDENTITY), "Wrong radio identity")
    stage = Path(tempfile.mkdtemp(dir=root / "build", prefix="receipt-clients."))
    scripts = ("boot_power", "boot_bluetooth", "hotspot", "menu")
    for pattern in ("menu/*.swift", "menu/Info.plist", "radio/*.swift", "hotspot/*.*",
                    "radio/personal/StationHotspot.inc", "tests/*.swift",
                    "trials/daily-bluetooth.patch", "trials/receipt-catalog.patch",
                    *(f"scripts/build_{kind}.sh" for kind in scripts)):
        for source in root.glob(pattern):
            require(source.resolve(strict=True) == source and source.is_file(), "Unexpected source link")
            target = stage / source.relative_to(root)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
    subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", "trials/receipt-catalog.patch"],
                   cwd=stage, check=True)
    for name, pin in CLIENTS.items():
        review.compile_request(stage, IDENTITY, dialog=name == "peer-consent",
                               wake=True, durable=True, expected=pin)
    for kind in scripts:
        args = ["daily-host"] if kind == "boot_bluetooth" else []
        subprocess.run(["/bin/bash", f"scripts/build_{kind}.sh", *args], cwd=stage,
                       timeout=360, check=True)
    menu = stage / "build/OrchardWiFi"
    review.verify_menu(menu)
    keys = subprocess.check_output([menu, "--test-refresh", "--test-station-keys"],
                                   timeout=30).decode().splitlines()
    require(keys and keys[-1].startswith("PASS: ") and
            sorted(keys[:-1]) == sorted(UUID(k).hex for k in [*STATIONS, IDENTITY]),
            "Unexpected station set")
    for mode in ("native-power", "airpods", "autojoin"):
        subprocess.run([menu, "--test-" + mode], check=True, timeout=30)
    require(digest(binary) == RADIO, "Radio changed during build")
    print("Private clients only, no installation or hardware requests:", stage)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("candidate", type=Path)
    build(parser.parse_args().candidate)
