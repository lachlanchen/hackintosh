"""Read published SB2 battery telemetry, without serials, adapter IDs or hardware writes."""
import json
from pathlib import Path
import plistlib
import subprocess
import sys


def number(value, *, smbus=False):
    if type(value) is not int or value < 0 or value >= 0xffffffff or (smbus and value >= 0xffff):
        return None
    return value


def percent(a, b):
    return None if a is None or not b else round(100 * a / b, 1)


def mac_report(rows, drivers):
    packs = []
    for node in rows:
        if node.get("BatteryInstalled") is not True:
            continue
        # CurrentCapacity / MaxCapacity can be normalized percentages on Apple drivers.
        now, full, design, cycles = (number(node.get(k), smbus=True) for k in (
            "AppleRawCurrentCapacity", "AppleRawMaxCapacity", "DesignCapacity", "CycleCount"))
        packs.append({"reported_charge_pct": percent(now, full) if now is not None and full and now <= full else None,
                      "reported_full_to_design_pct": percent(full, design) if full else None,
                      "cycle_count": cycles,
                      **{k: node.get(k) if type(node.get(k)) is bool else None for k in
                         ("ExternalConnected", "IsCharging", "FullyCharged")}})
    return {"source": "macOS AppleSmartBattery", "visible_packs": packs,
            "driver_battery_count": number(drivers[0].get("BatteryCount")) if len(drivers) == 1 else None,
            "whole_device_charge_pct": None, "whole_device_health_pct": None,
            "note": "Per published pack only. No verified energy-weighted dual-pack provider on this boot."}


def linux_report(root):
    def read(path):
        try:
            return path.read_text().strip()
        except OSError:
            return None

    def integer(path):
        try:
            return number(int(read(path)))
        except (TypeError, ValueError):
            return None

    packs, energies = [], []
    for path in sorted(root.iterdir()):
        if (path.name not in ("BAT0", "BAT1", "BAT2") or read(path / "type") != "Battery" or
                read(path / "scope") == "Device"):
            continue
        if read(path / "present") != "1":
            continue
        def values(prefix):
            return tuple(integer(path / (prefix + "_" + k)) for k in ("now", "full", "full_design"))
        energy = values("energy")
        basis = "energy"
        if None in energy:
            charge, voltage = values("charge"), integer(path / "voltage_min_design")
            if None not in charge and voltage:
                # Approximate reference only, never mix raw uAh with uWh.
                energy = tuple(q * voltage / 1_000_000 for q in charge)
                basis = "estimated from charge at design voltage"
            else:
                basis = "incomplete energy data"
        now, full, design = energy
        valid_charge = now is not None and full and now <= full
        packs.append({"energy_basis": basis, "reported_charge_pct": percent(now, full) if valid_charge else None,
                      "reported_full_to_design_pct": percent(full, design) if full else None,
                      "cycle_count": integer(path / "cycle_count")})
        energies.append(energy)
    complete = len(energies) == 2
    total_charge = (percent(sum(x[0] for x in energies), sum(x[1] for x in energies))
                    if complete and all(p["reported_charge_pct"] is not None for p in packs) else None)
    total_health = (percent(sum(x[1] for x in energies), sum(x[2] for x in energies))
                    if complete and all(p["reported_full_to_design_pct"] is not None for p in packs) else None)
    return {"source": "Linux power_supply reference", "visible_packs": packs,
            "whole_device_charge_pct": total_charge, "whole_device_health_pct": total_health}


if __name__ == "__main__":
    if sys.platform == "darwin":
        def nodes(cls):
            data = subprocess.check_output(["/usr/sbin/ioreg", "-arc", cls, "-d", "1"], timeout=10)
            return plistlib.loads(data) if data.strip() else []
        result = mac_report(nodes("AppleSmartBattery"), nodes("SurfaceBatteryDriver"))
    elif sys.platform.startswith("linux"):
        result = linux_report(Path("/sys/class/power_supply"))
    else:
        raise SystemExit("Run on macOS, or on this Surface's Ubuntu as a reference")
    print(json.dumps(result, indent=2, allow_nan=False))
