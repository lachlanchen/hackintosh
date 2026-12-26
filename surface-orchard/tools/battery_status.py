"""Read published SB2 battery telemetry, without serials, adapter IDs or hardware writes."""
import argparse
from datetime import datetime, timedelta, timezone
import json
from pathlib import Path
import plistlib
import struct
import subprocess
import sys
import time


def number(value, *, smbus=False):
    if type(value) is not int or value < 0 or value >= 0xffffffff or (smbus and value >= 0xffff):
        return None
    return value


def percent(a, b):
    return None if a is None or not b else round(100 * a / b, 1)


def windows_reference(rows, now):
    """Summarize the last recorded two-pack day. Do not mix these totals into live telemetry."""
    latest = None
    values = []
    for index, row in enumerate(rows):
        if index >= 500_000:
            raise ValueError("Windows battery history exceeds the reader limit")
        raw = [row.get(key) for key in ("BatteryCount", "DesignedCapacity", "FullChargedCapacity",
                                        "EventTimestamp", "TimeStamp")]
        if not all(isinstance(v, int) and type(v) is not bool for v in raw):
            continue
        count, design, full, ticks, ole = map(int, raw)
        if (count != 2 or not 0 < design < 0x7fffffff or not 0 < full < 0x7fffffff
                or not 10**17 < ticks < 2**58 or not 0 < ole < 2**63):
            continue
        # EventTimestamp is a FILETIME; the database write uses a later OLE date
        # encoded as the bits of a double. Don't reinterpret another schema as this one.
        days, = struct.unpack("<d", struct.pack("<q", ole))
        if not 36000 < days < 80000:
            continue
        when = datetime(1601, 1, 1, tzinfo=timezone.utc) + timedelta(microseconds=ticks//10)
        written = datetime(1899, 12, 30, tzinfo=timezone.utc) + timedelta(days=days)
        if when > now or abs(when - written) > timedelta(days=2):
            continue
        day = when.date()
        if latest is None or day > latest:
            latest = day
            values.clear()
        if day == latest:
            values.append((design, full))
    if not values:
        raise ValueError("No usable two-pack Windows samples")
    if len({design for design, _ in values}) != 1:
        raise ValueError("Inconsistent Windows design capacity on the last day")
    design = values[0][0]
    low, high = min(v for _, v in values), max(v for _, v in values)
    return {"source": "Windows SRUM energy usage", "day_utc": latest.isoformat(),
            "battery_count": 2, "samples": len(values), "reported_design": design,
            "reported_full_range": [low, high],
            "full_to_design_pct_range": [percent(low, design), percent(high, design)],
            "note": "Historical combined capacities only. Not live charge or a current health measurement."}


def read_windows(volume):
    try:
        from dissect.esedb import EseDB
        from dissect.esedb.exceptions import Error as EseError
    except ImportError:
        raise ValueError("Optional Windows reader needs dissect.esedb; see docs/BATTERY.md") from None
    root = volume.resolve(strict=True)
    path = root / "Windows/System32/sru/SRUDB.dat"
    if (path.resolve(strict=True) != path or not path.is_file()
            or not 0 < path.stat().st_size <= 512*1024*1024):
        raise ValueError("Expected a local, regular Windows energy database")
    with path.open("rb") as handle:
        # Never resolve application/user identifiers, open the ID map, or export rows.
        try:
            table = EseDB(handle).table("{FEE4E14F-02A9-4550-B5CE-5FA2DA202E37}")
            return windows_reference(table.records(), datetime.now(timezone.utc))
        except (EseError, EOFError, IndexError, KeyError, struct.error):
            raise ValueError("Unreadable or unsupported Windows energy table") from None


def hub_snapshot(hubs, uptime_ns):
    if len(hubs) != 1 or not isinstance(hubs[0], dict):
        return None
    hub, = hubs
    stamp = hub.get("OrchardPackSampleNS")
    rows = hub.get("OrchardPacks")
    if (hub.get("CFBundleIdentifier") != "com.xavier.BigSurface" or
            hub.get("OrchardSB2BatteryTrial") is not True or hub.get("OrchardPackEvents") is not True or
            hub.get("OrchardPackState") != "complete" or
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
    driver = drivers[0] if len(drivers) == 1 and isinstance(drivers[0], dict) else {}
    packs = []
    for node in rows:
        if not isinstance(node, dict) or node.get("BatteryInstalled") is not True:
            continue
        # CurrentCapacity / MaxCapacity can be normalized percentages on Apple drivers.
        now, full, design, cycles = (number(node.get(k), smbus=True) for k in (
            "AppleRawCurrentCapacity", "AppleRawMaxCapacity", "DesignCapacity", "CycleCount"))
        # BigSurface's missing-battery path supplies a fixed SP7 sample.
        # AppleSmartBattery can still show the earlier design capacity.
        # In that case require the fallback's zero-rate AC charging state too.
        dummy = 43200 * 1000 // 7570
        fallback_state = (number(driver.get("BatteryCount")) == 1 and
                          node.get("ExternalConnected") is True and node.get("IsCharging") is True and
                          number(node.get("Amperage")) == 0)
        if (driver.get("CFBundleIdentifier") == "com.xavier.BigSurface" and
                (now, full, cycles, number(node.get("Voltage"))) == (dummy, dummy, 1, 7570) and
                (design == dummy or fallback_state)):
            packs.append({"possible_placeholder": True, "reported_charge_pct": None,
                          "reported_full_to_design_pct": None, "cycle_count": None,
                          "ExternalConnected": None, "IsCharging": None, "FullyCharged": None})
            continue
        packs.append({"reported_charge_pct": percent(now, full) if now is not None and full and now <= full else None,
                      "reported_full_to_design_pct": percent(full, design) if full else None,
                      "cycle_count": cycles,
                      **{k: node.get(k) if type(node.get(k)) is bool else None for k in
                         ("ExternalConnected", "IsCharging", "FullyCharged")}})
    result = {"source": "macOS AppleSmartBattery", "visible_packs": packs,
            "driver_battery_count": number(driver.get("BatteryCount")),
            "whole_device_charge_pct": None, "whole_device_health_pct": None,
            "note": "Per published pack only. No verified energy-weighted dual-pack provider on this boot."}
    # ACID::readAccess uses a fixed record on external power. Compare
    # non-identifying fields only, never copy adapter details to the report.
    if driver.get("CFBundleIdentifier") == "com.xavier.BigSurface":
        for node in rows:
            if not isinstance(node, dict) or node.get("ExternalConnected") is not True:
                continue
            details = node.get("AdapterDetails")
            if (isinstance(details, dict) and number(details.get("FamilyCode")) == 0xba and
                    number(details.get("Watts")) == 0x3c):
                result["possible_adapter_placeholder"] = True
                break
    sample = hub_snapshot(hubs, time.monotonic_ns() if uptime_ns is None else uptime_ns)
    if sample is not None:
        result.update(sample, source="macOS AppleSmartBattery + SB2 EC snapshot",
                      note="Slot telemetry is separate from Apple's battery service. Totals require both packs.")
    return result


def read_mac():
    def nodes(cls):
        data = subprocess.check_output(["/usr/sbin/ioreg", "-arc", cls, "-d", "1"], timeout=10)
        rows = plistlib.loads(data) if data.strip() else []
        if not isinstance(rows, list) or not all(isinstance(row, dict) for row in rows):
            raise ValueError("Unexpected battery registry data")
        return rows
    return mac_report(nodes("AppleSmartBattery"), nodes("SurfaceBatteryDriver"), nodes("SurfaceSerialHubDriver"))


def check():
    """Read previously published data only. Never initiate a pack request."""
    def pct(value):
        return "unknown" if value is None else f"{value:.1f}%"

    def summary(pack):
        charge = pct(pack["reported_charge_pct"])
        ratio = pct(pack["reported_full_to_design_pct"])
        cycles = pack["cycle_count"]
        return f"charge {charge}; full/design {ratio}; cycles {cycles if cycles is not None else 'unknown'}"

    report = read_mac()
    if report.get("possible_adapter_placeholder"):
        print("AC: 60 W matches BigSurface placeholder data. Actual charger power unknown.")
    if not report["visible_packs"]:
        print("macOS: no installed battery published.")
    for index, pack in enumerate(report["visible_packs"], 1):
        label = f"macOS battery {index}:"
        if pack.get("possible_placeholder"):
            print(label, "matches BigSurface fallback data; readings withheld.")
            continue
        power = {True: "external power", False: "battery power", None: "power source unknown"}
        state = {True: "charging", False: "not charging", None: "charging state unknown"}
        print(label, summary(pack) + f'; {power[pack["ExternalConnected"]]}, {state[pack["IsCharging"]]}.')

    slots = report.get("pack_slots", [])
    for pack in slots:
        label = f'EC slot {pack["instance"]}:'
        if not pack["present"]:
            print(label, "absent.")
            continue
        bits = pack["state_bits"]
        state = ("idle", "discharging", "charging")[bits & 3]
        if bits & 4:
            state += ", critical"
        print(label, summary(pack) + f"; {state}.")
    if report["whole_device_charge_pct"] is None or report["whole_device_health_pct"] is None:
        print("Combined charge and capacity unavailable: need a fresh reading from both packs.")
        return 77
    basis = "estimated with design voltage" if any(p["energy_basis"] != "reported mWh" for p in slots) else "energy-weighted"
    print(f'Combined ({basis}): charge {pct(report["whole_device_charge_pct"])}; '
          f'full/design {pct(report["whole_device_health_pct"])}.')
    return 0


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
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--windows-volume", type=Path, help="also show separate historical two-pack totals")
    args = parser.parse_args()
    if sys.platform == "darwin":
        result = read_mac()
    elif sys.platform.startswith("linux"):
        result = linux_report(Path("/sys/class/power_supply"))
    else:
        raise SystemExit("Run on macOS, or on this Surface's Ubuntu as a reference")
    if args.windows_volume:
        try:
            result["historical_windows"] = read_windows(args.windows_volume)
        except (OSError, ValueError, KeyError, struct.error) as exc:
            raise SystemExit(f"Windows comparison unavailable: {exc}") from None
    print(json.dumps(result, indent=2, allow_nan=False))
