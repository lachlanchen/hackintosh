import contextlib
from datetime import datetime, timezone
import io
from pathlib import Path
import plistlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import call, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import battery_status
from battery_status import hub_snapshot, linux_report, mac_report, windows_reference


class BatteryTests(unittest.TestCase):
    def test_read_only_command_and_no_stale_or_partial_totals(self):
        import orchard_setup
        apple = dict(AppleRawCurrentCapacity=0, AppleRawMaxCapacity=300, DesignCapacity=1200,
                     CycleCount=0, BatteryInstalled=True, ExternalConnected=False, IsCharging=False,
                     Serial="private", CurrentCapacity=100)
        one = dict(Instance=1, Present=True, Unit=0, Remaining=1000, Full=2000, Design=3000, State=5)
        two = dict(Instance=2, Present=True, Unit=1, DesignMV=8000, Remaining=500, Full=500, Design=1000, State=2)
        sample = dict(CFBundleIdentifier="com.xavier.BigSurface", OrchardSB2BatteryTrial=True, OrchardPackEvents=True,
                      OrchardPackState="complete", OrchardPackSampleNS=1, OrchardPacks=[one, two])
        for hubs, ns, expected in [([], 1, 77), ([sample], 30_000_000_002, 77),
                ([sample | dict(OrchardPacks=[one, dict(Instance=2, Present=False)])], 1, 77),
                ([sample], 30_000_000_001, 0)]:
            rows = ([apple], [dict(BatteryCount=1)], hubs)
            with patch.object(battery_status.subprocess, "check_output", side_effect=map(plistlib.dumps, rows)) as run, \
                    patch.object(battery_status.time, "monotonic_ns", return_value=ns), \
                    contextlib.redirect_stdout(io.StringIO()) as output:
                self.assertEqual(orchard_setup.main(["battery"]), expected)
            self.assertEqual(run.call_args_list, [call(["/usr/sbin/ioreg", "-arc", cls, "-d", "1"], timeout=10)
                              for cls in ("AppleSmartBattery", "SurfaceBatteryDriver", "SurfaceSerialHubDriver")])
            text = output.getvalue()
            self.assertIn("charge 0.0%; full/design 25.0%; cycles 0", text)
            self.assertNotIn("private", text)
            if expected:
                self.assertIn("unavailable", text)
                self.assertNotIn("83.3%", text)
            else:
                self.assertIn("discharging, critical", text)
                self.assertIn("estimated with design voltage", text)
                self.assertIn("charge 83.3%; full/design 54.5%", text)

    def test_adapter_placeholder_is_not_a_charger_measurement(self):
        driver = {"CFBundleIdentifier": "com.xavier.BigSurface"}
        data = {"Watts": 60, "FamilyCode": 0xba, "SerialNumber": "private-marker"}
        node = {"AdapterDetails": data, "ExternalConnected": True}
        report = mac_report([node], [driver])
        self.assertTrue(report["possible_adapter_placeholder"])
        self.assertNotIn("private-marker", str(report))
        with patch.object(battery_status, "read_mac", return_value=report), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(battery_status.check(), 77)
        self.assertIn("Actual charger power unknown", out.getvalue())
        self.assertNotIn("private-marker", out.getvalue())
        for details in (None, [], {}, data | {"Watts": 95}, data | {"FamilyCode": 1},
                        data | {"Watts": "60"}, data | {"Watts": 60.0}):
            self.assertNotIn("possible_adapter_placeholder",
                             mac_report([node | {"AdapterDetails": details}], [driver]))
        for drivers in ([], [{}], [driver, driver]):
            self.assertNotIn("possible_adapter_placeholder", mac_report([node], drivers))
        for state in (False, None, 1):
            self.assertNotIn("possible_adapter_placeholder",
                             mac_report([node | {"ExternalConnected": state}], [driver]))

    def test_bigsurface_placeholder_is_not_a_measurement(self):
        driver = dict(CFBundleIdentifier="com.xavier.BigSurface", BatteryCount=1)
        raw = dict(AppleRawCurrentCapacity=5706, AppleRawMaxCapacity=5706, DesignCapacity=5706,
                   CycleCount=1, Voltage=7570, BatteryInstalled=True, ExternalConnected=True)
        report = mac_report([raw], [driver])
        self.assertIsNone(report["visible_packs"][0]["reported_charge_pct"])
        with patch.object(battery_status, "read_mac", return_value=report), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(battery_status.check(), 77)
        self.assertIn("fallback", output.getvalue())
        self.assertNotIn("%", output.getvalue())
        for node, drivers in ((raw, []), (raw | dict(Voltage=7600), [driver]), (raw | dict(CycleCount=0), [driver])):
            self.assertEqual(mac_report([node], drivers)["visible_packs"][0]["reported_charge_pct"], 100)
        for value in ({}, [0], ["private"]):
            with patch.object(battery_status.subprocess, "check_output", return_value=plistlib.dumps(value)), \
                    self.assertRaisesRegex(ValueError, "registry data"):
                battery_status.read_mac()

    def test_bigsurface_fallback_with_retained_design_capacity(self):
        driver = dict(CFBundleIdentifier="com.xavier.BigSurface", BatteryCount=1)
        raw = dict(AppleRawCurrentCapacity=5706, AppleRawMaxCapacity=5706, DesignCapacity=3064,
                   CycleCount=1, Voltage=7570, Amperage=0, BatteryInstalled=True,
                   ExternalConnected=True, IsCharging=True, FullyCharged=False)
        report = mac_report([raw], [driver])
        pack, = report["visible_packs"]
        self.assertTrue(pack.get("possible_placeholder"))
        self.assertIsNone(pack["reported_charge_pct"])
        self.assertIsNone(pack["reported_full_to_design_pct"])
        self.assertIsNone(pack["cycle_count"])
        self.assertIsNone(pack["IsCharging"])
        with patch.object(battery_status, "read_mac", return_value=report), \
                contextlib.redirect_stdout(io.StringIO()) as output:
            self.assertEqual(battery_status.check(), 77)
        self.assertIn("fallback", output.getvalue())
        self.assertNotIn("%", output.getvalue())
        for changed in (dict(Voltage=7571), dict(CycleCount=2), dict(Amperage=1),
                        dict(Amperage=False), dict(IsCharging=1), dict(ExternalConnected=False),
                        dict(AppleRawMaxCapacity=5707), dict(AppleRawCurrentCapacity=5705)):
            result = mac_report([raw | changed], [driver])
            self.assertNotIn("possible_placeholder", result["visible_packs"][0])
        for drivers in ([], [{}], [driver, driver], [driver | {"BatteryCount": 2}]):
            self.assertNotIn("possible_placeholder", mac_report([raw], drivers)["visible_packs"][0])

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
        hub = dict(CFBundleIdentifier="com.xavier.BigSurface", OrchardSB2BatteryTrial=True, OrchardPackEvents=True,
                   OrchardPackState="complete", OrchardPackSampleNS=1000, OrchardPacks=[a,b])
        r = mac_report([], [], [hub], 1000)
        self.assertEqual(r["whole_device_charge_pct"],83.3)
        self.assertEqual(r["whole_device_health_pct"],54.5)
        self.assertEqual(r["pack_slots"][1]["remaining_uwh"],4000000)
        for change in (dict(OrchardPacks=[a,a]),dict(OrchardPacks=[b,a]),dict(OrchardPacks=[a]),
                       dict(OrchardPacks=[a,b|dict(DesignMV=0)]),dict(OrchardPacks=[a|dict(Remaining=2001),b]),
                       dict(OrchardPackState="pending"),dict(OrchardPackState="changed"),
                       dict(OrchardSB2BatteryTrial=False),dict(OrchardPackEvents=1)):
            self.assertIsNone(hub_snapshot([hub|change],1000))
        previous = hub.copy()
        del previous["OrchardPackEvents"]
        self.assertIsNone(hub_snapshot([previous],1000))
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
