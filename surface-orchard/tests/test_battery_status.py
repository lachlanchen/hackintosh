from datetime import datetime, timezone
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from battery_status import hub_snapshot, linux_report, mac_report, windows_reference


class BatteryTests(unittest.TestCase):
    def test_separate_historical_energy_only(self):
        now = datetime(2025, 1, 4, tzinfo=timezone.utc)
        def record(day, full):
            event = datetime(2025, 1, day, tzinfo=timezone.utc)
            ticks = (event-datetime(1601, 1, 1, tzinfo=timezone.utc)).days * 864_000_000_000
            days = (event-datetime(1899, 12, 30, tzinfo=timezone.utc)).days
            written, = struct.unpack("<q", struct.pack("<d", days + 1/24))
            return dict(TimeStamp=written, EventTimestamp=ticks, BatteryCount=2, DesignedCapacity=80000,
                        FullChargedCapacity=full, AppId="private", UserId="private")
        current = record(2, 35000)
        class Limited(dict):
            def get(self, key):
                if key in ("AppId", "UserId"):
                    raise AssertionError("unnecessary identity query")
                return self[key]
        invalid = [current | {field: value} for field, value in (
            ("BatteryCount", 1), ("DesignedCapacity", 0), ("FullChargedCapacity", 0xffffffff),
            ("FullChargedCapacity", -1), ("DesignedCapacity", False), ("TimeStamp", 2**63),
            ("TimeStamp", 0x7ff8000000000000), ("EventTimestamp", 2**63-1),
            ("TimeStamp", record(6, 100)["TimeStamp"]))]
        invalid.append(record(5, 38000))
        with self.assertRaises(ValueError):
            windows_reference(invalid, now)
        with self.assertRaises(ValueError):
            windows_reference([current, current | {"DesignedCapacity": 79000}], now)
        rows = [record(1, 48000), current, record(1, 47000), record(2, 36000)] + invalid
        history = windows_reference(map(Limited, rows), now)
        self.assertEqual(history["day_utc"], "2025-01-02")
        self.assertEqual(history["samples"], 2)
        self.assertEqual(history["full_to_design_pct_range"], [43.8, 45.0])
        self.assertNotIn("whole_device_health_pct", history)
        self.assertNotIn("private", str(history))

    def test_native_snapshot_units_freshness_and_slots(self):
        a = dict(Instance=1, Present=True, Unit=0, Remaining=1000, Full=2000, Design=3000, State=2)
        b = dict(Instance=2, Present=True, Unit=1, DesignMV=8000, Remaining=500, Full=500, Design=1000, State=0)
        hub = dict(CFBundleIdentifier="com.xavier.BigSurface", OrchardSB2BatteryTrial=True,
                   OrchardPackState="complete", OrchardPackSampleNS=1000, OrchardPacks=[a,b])
        r = mac_report([], [], [hub], 1000)
        self.assertEqual(r["whole_device_charge_pct"],83.3)
        self.assertEqual(r["whole_device_health_pct"],54.5)
        self.assertEqual(r["pack_slots"][1]["remaining_uwh"],4000000)
        for change in (dict(OrchardPacks=[a,a]),dict(OrchardPacks=[b,a]),dict(OrchardPacks=[a]),
                       dict(OrchardPacks=[a,b|dict(DesignMV=0)]),dict(OrchardPacks=[a|dict(Remaining=2001),b]),
                       dict(OrchardPackState="pending"),dict(OrchardSB2BatteryTrial=False)):
            self.assertIsNone(hub_snapshot([hub|change],1000))
        for ns in (999, 30_000_001_001):
            self.assertIsNone(hub_snapshot([hub],ns))
        r=hub_snapshot([hub|dict(OrchardPacks=[a,dict(Instance=2,Present=False)])],1000)
        self.assertIsNone(r["whole_device_charge_pct"])
        self.assertFalse(r["pack_slots"][1]["present"])

    def test_mac_scope_and_redaction(self):
        raw = dict(AppleRawCurrentCapacity=649, AppleRawMaxCapacity=649, DesignCapacity=3064,
                   CycleCount=251, BatteryInstalled=True, Serial="private")
        result = mac_report([raw], [{"BatteryCount": 1}])
        self.assertEqual(result["visible_packs"][0]["reported_full_to_design_pct"], 21.2)
        self.assertEqual(result["visible_packs"][0]["reported_charge_pct"], 100)
        self.assertIsNone(result["whole_device_health_pct"])
        self.assertNotIn("private", str(result))
        for value in (0, 0xffff, None, True):
            result = mac_report([raw | {"AppleRawMaxCapacity": value}], [])
            self.assertIsNone(result["visible_packs"][0]["reported_charge_pct"])

    def test_linux_energy_weighting_and_missing_pack(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            def create(label, props):
                p = root / label
                p.mkdir()
                for key, val in dict(type="Battery", present="1", **props).items():
                    (p / key).write_text(str(val))
            create("BAT1", dict(energy_now=0, energy_full=1000000, energy_full_design=2000000))
            self.assertIsNone(linux_report(root)["whole_device_charge_pct"])
            create("BAT2", dict(charge_now=500000, charge_full=500000, charge_full_design=500000,
                                  voltage_min_design=6000000))
            r = linux_report(root)
            self.assertEqual((r["whole_device_charge_pct"], r["whole_device_health_pct"]), (75,80))
            (root / "BAT2/voltage_min_design").unlink()
            self.assertIsNone(linux_report(root)["whole_device_health_pct"])
