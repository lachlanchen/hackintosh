"""Read published SB2 battery telemetry, without serials, adapter IDs or hardware writes."""
import json
from pathlib import Path
import plistlib
import subprocess
import sys
import time


def number(value, *, smbus=False):
    if type(value) is not int or value < 0 or value >= 0xffffffff or (smbus and value >= 0xffff):
        return None
    return value


def percent(a, b):
    return None if a is None or not b else round(100 * a / b, 1)


def hub_snapshot(hubs, uptime_ns):
    if len(hubs) != 1:
        return None
    hub, = hubs
    stamp = hub.get("OrchardPackSampleNS")
    rows = hub.get("OrchardPacks")
    if (hub.get("CFBundleIdentifier") != "com.xavier.BigSurface" or
            hub.get("OrchardSB2BatteryTrial") is not True or hub.get("OrchardPackState") != "complete" or
            type(stamp) is not int or stamp <= 0 or not 0 <= uptime_ns - stamp <= 30_000_000_000 or
            type(rows) is not list or len(rows) != 2):
        return None
    packs = []
    totals = [0, 0, 0]
    for instance, row in enumerate(rows, 1):
        if (not isinstance(row, dict) or type(row.get("Instance")) is not int or row["Instance"] != instance or
                type(row.get("Present")) is not bool):
            return None
        pack = {"instance": instance, "present": row["Present"]}
        if row["Present"]:
            unit, mv, remaining, full, design, state = (number(row.get(k)) for k in
                ("Unit", "DesignMV", "Remaining", "Full", "Design", "State"))
            if (unit not in (0, 1) or not full or not design or max(full, design) > 250000 or
                    remaining is None or remaining > full or state not in (0,1,2,4,5,6) or
                    (unit == 1 and (mv is None or not 1000 <= mv <= 30000))):
                return None
            scale = 1000 if unit == 0 else mv  # mWh*1000 or mAh*mV = uWh
            energies = [x * scale for x in (remaining, full, design)]
            totals = [a+b for a,b in zip(totals, energies)]
            pack.update(energy_basis="reported mWh" if unit == 0 else "estimated using design voltage",
                        remaining_uwh=energies[0], full_uwh=energies[1], design_uwh=energies[2],
                        reported_charge_pct=percent(remaining, full), cycle_count=number(row.get("CycleCount")),
                        reported_full_to_design_pct=percent(full, design), state_bits=state)
        packs.append(pack)
    both = all(p["present"] for p in packs)
    return {"pack_slots": packs, "whole_device_charge_pct": percent(*totals[:2]) if both else None,
            "whole_device_health_pct": percent(*totals[1:]) if both else None}


def mac_report(rows, drivers, hubs=(), uptime_ns=None):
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
    result = {"source": "macOS AppleSmartBattery", "visible_packs": packs,
            "driver_battery_count": number(drivers[0].get("BatteryCount")) if len(drivers) == 1 else None,
            "whole_device_charge_pct": None, "whole_device_health_pct": None,
            "note": "Per published pack only. No verified energy-weighted dual-pack provider on this boot."}
    sample = hub_snapshot(hubs, time.monotonic_ns() if uptime_ns is None else uptime_ns)
    if sample is not None:
        result.update(sample, source="macOS AppleSmartBattery + SB2 EC snapshot",
                      note="Slot telemetry is separate from Apple's battery service. Totals require both packs.")
    return result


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
        result = mac_report(nodes("AppleSmartBattery"), nodes("SurfaceBatteryDriver"), nodes("SurfaceSerialHubDriver"))
    elif sys.platform.startswith("linux"):
        result = linux_report(Path("/sys/class/power_supply"))
    else:
        raise SystemExit("Run on macOS, or on this Surface's Ubuntu as a reference")
    print(json.dumps(result, indent=2, allow_nan=False))
