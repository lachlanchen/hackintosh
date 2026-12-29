from copy import deepcopy
from hashlib import sha256
from pathlib import Path
import plistlib
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import stage_mesh as mesh
import stage_start as start
import stage_combo as combo
import stage_daily
import stage_wireless


class MeshProfile(unittest.TestCase):
    def test_host_alias_keeps_physical_match_and_only_changes_one_file(self):
        bt = mesh.bt
        source = {str(i): "same" for i in range(391)} | {bt.PLIST: sha256(bt.payload()).hexdigest()}
        raw = bt.payload(composite=True, host=True)
        expected = source | {bt.PLIST: sha256(raw).hexdigest()}
        with patch.object(mesh, "START_TREE", mesh.fingerprint(source)), \
             patch.object(mesh, "HOST_TREE", mesh.fingerprint(expected)):
            self.assertEqual(combo.project(source, host=True), (expected, raw))
            self.assertRaises(ValueError, combo.project, expected, host=True)
            self.assertRaises(ValueError, combo.project, source, host=True, port=True)
        self.assertRaises(ValueError, bt.payload, host=True)
        self.assertRaises(ValueError, bt.payload, host=True, twin=True, composite=True)
        p = plistlib.loads(raw)["IOKitPersonalities"]
        alias = {bt.MARKER:bt.HOST_MARKER, bt.ORIGINAL:bt.MATCH["idVendor"], "idVendor":bt.LEGACY_VENDOR}
        for name in ("internal HCI", "legacy HCI"):
            row = p["Surface Book 2 " + name]
            self.assertTrue(bt.MATCH.items() <= row.items())
            self.assertEqual(row["IOProviderMergeProperties"], alias)
        for name in ("HS06 host configuration", "inherited legacy HCI"):
            row = p["Surface Book 2 " + name]
            self.assertTrue((bt.MATCH | {"idVendor":bt.LEGACY_VENDOR}).items() <= row.items())
            match = bt.PROPERTIES | {"USB Product Name":bt.PRODUCT, "kUSBProductString":bt.PRODUCT}
            if name == "HS06 host configuration":
                match.update(alias)
            self.assertEqual(row["IOPropertyMatch"], match)
        self.assertEqual(stage_wireless.desktop("host.cfg"), (mesh.HOST, mesh.check_host))

    def test_port_changes_legacy_vendor_not_host_or_product(self):
        bt = mesh.bt
        source = {str(i): "same" for i in range(391)} | {bt.PLIST: sha256(bt.payload()).hexdigest()}
        raw = bt.payload(composite=True, port=True)
        expected = source | {bt.PLIST: sha256(raw).hexdigest()}
        with patch.object(mesh, "START_TREE", mesh.fingerprint(source)), \
             patch.object(mesh, "PORT_TREE", mesh.fingerprint(expected)):
            self.assertEqual(combo.project(source, port=True), (expected, raw))
            self.assertRaises(ValueError, combo.project, source, twin=True, port=True)
            self.assertRaises(ValueError, combo.project, expected, port=True)
        self.assertRaises(ValueError, bt.payload, port=True)
        twin = plistlib.loads(bt.payload(composite=True, twin=True))
        p = twin["IOKitPersonalities"]
        p["Surface Book 2 internal HCI"]["IOProviderMergeProperties"] = {bt.MARKER:bt.PORT_MARKER}
        p["Surface Book 2 legacy HCI"]["IOProviderMergeProperties"] = {
            bt.MARKER:bt.PORT_MARKER, "idVendor":0x0a12}
        self.assertEqual(twin, plistlib.loads(raw))
        self.assertEqual(stage_wireless.desktop("port.cfg"), (mesh.PORT, mesh.check_port))

    def test_twin_preserves_usb_descriptors_and_other_files(self):
        bt = mesh.bt
        source = {str(i): "same" for i in range(391)} | {bt.PLIST: sha256(bt.payload()).hexdigest()}
        raw = bt.payload(composite=True, twin=True)
        expected = source | {bt.PLIST: sha256(raw).hexdigest()}
        with patch.object(mesh, "START_TREE", mesh.fingerprint(source)), \
             patch.object(mesh, "TWIN_TREE", mesh.fingerprint(expected)):
            self.assertEqual(combo.project(source, twin=True), (expected, raw))
            self.assertRaises(ValueError, combo.project, expected, twin=True)
        self.assertRaises(ValueError, bt.payload, twin=True)
        twin = plistlib.loads(raw)
        personalities = twin["IOKitPersonalities"]
        legacy = personalities.pop("Surface Book 2 legacy HCI")
        self.assertEqual(legacy["IOProviderClass"], "IOUSBDevice")
        self.assertEqual(legacy["IOProviderMergeProperties"], {"USB Product Name":bt.HCI, bt.MARKER:bt.TWIN_MARKER})
        self.assertEqual(legacy["IOPropertyMatch"], bt.PROPERTIES | {"USB Product Name":bt.PRODUCT,
                                                                  "kUSBProductString":bt.PRODUCT})
        self.assertTrue(bt.MATCH.items() <= legacy.items())
        host = personalities["Surface Book 2 internal HCI"]["IOProviderMergeProperties"]
        self.assertEqual(host[bt.MARKER], bt.TWIN_MARKER)
        host[bt.MARKER] = bt.COMBO_MARKER
        self.assertEqual(twin, plistlib.loads(bt.payload(composite=True)))
        self.assertEqual(stage_wireless.desktop("twin.cfg"), (mesh.TWIN, mesh.check_twin))

    def test_twin_requires_reciprocal_alias_and_correct_labels(self):
        bt = mesh.bt
        child = dict(IOObjectClass="IOUSBHostInterface", bInterfaceNumber=0, bConfigurationValue=1,
                     bInterfaceClass=224, bInterfaceSubClass=1, bInterfaceProtocol=1)
        common = bt.MATCH | bt.PROPERTIES | {"USB Product Name":bt.HCI, bt.MARKER:bt.TWIN_MARKER,
                                            "kUSBCurrentConfiguration":1}
        host = common | dict(IOObjectClass="IOUSBHostDevice", IORegistryEntryID=1,
                             IOServiceLegacyMatchingRegistryID=2,
                             IORegistryEntryChildren=[child,child | {"bInterfaceNumber":1}])
        ports = [dict(IOObjectClass="AppleUSB20XHCIPort", IORegistryEntryName="HS06",
                      UsbConnector=255, locationID=bt.PORT, IORegistryEntryChildren=[host])]
        alias = common | dict(IOObjectClass="AppleUSBDevice", IORegistryEntryID=2,
                              AppleUSBAlternateServiceRegistryID=1, kUSBProductString=bt.PRODUCT)
        self.assertEqual(bt.legacy_label(ports, [alias]), "matched")
        for bad in ([], [alias, alias], [alias | {"AppleUSBAlternateServiceRegistryID":True}],
                    [alias | {"IORegistryEntryID":3}], [alias | {"locationID":1}],
                    [alias | {"kUSBProductString":bt.HCI}], [alias | {"idVendor":0}]):
            self.assertEqual(bt.legacy_label(ports, bad), "unconfirmed")
        variants = [(mesh.COMBO,392,mesh.COMBO_TREE), (mesh.TWIN,392,mesh.TWIN_TREE)]
        with patch("camera_runtime.registry", side_effect=[ports,[alias],ports, [alias,alias]]):
            self.assertEqual(mesh.defaults.start_variant(variants), variants)
            self.assertRaises(ValueError, mesh.defaults.start_variant, variants)
        host[bt.MARKER] = bt.COMBO_MARKER
        self.assertEqual(bt.legacy_label(ports, [alias]), "unconfirmed")
        alias.pop(bt.MARKER)
        alias["USB Product Name"] = bt.PRODUCT
        self.assertEqual(bt.legacy_label(ports, [alias]), "original")
        host.update({bt.MARKER:bt.PORT_MARKER, "USB Product Name":bt.PRODUCT})
        alias.update({bt.MARKER:bt.PORT_MARKER, "idVendor":bt.LEGACY_VENDOR})
        self.assertEqual(bt.legacy_label(ports, [alias]), "legacy-compatible")
        for bad in ({"idVendor":0x1286}, {"idProduct":1}, {"USB Product Name":bt.HCI},
                    {bt.MARKER:bt.TWIN_MARKER}, {"AppleUSBAlternateServiceRegistryID":3}):
            self.assertEqual(bt.legacy_label(ports, [alias | bad]), "unconfirmed")
        with patch("camera_runtime.registry", side_effect=[ports,[alias]] * 3):
            self.assertRaises(ValueError, mesh.defaults.start_variant, variants)
            variants.append((mesh.PORT,392,mesh.PORT_TREE))
            self.assertRaises(ValueError, mesh.defaults.start_variant, variants[::2])
            self.assertEqual(mesh.defaults.start_variant(variants), variants)
        host["idVendor"] = bt.LEGACY_VENDOR
        self.assertNotIn(bt.selection(ports), bt.KNOWN)
        self.assertEqual(bt.legacy_label(ports, [alias]), "unconfirmed")
        self.assertFalse(bt.physical_or_marked(host))
        host.update({bt.MARKER:bt.HOST_MARKER, "kUSBProductString":bt.PRODUCT})
        self.assertTrue(bt.physical_or_marked(host))
        self.assertEqual(bt.selection(ports), "unconfirmed")
        host[bt.ORIGINAL] = 0x1286
        self.assertEqual(bt.selection(ports), "host")
        self.assertEqual(bt.legacy_label(ports, [alias]), "unconfirmed")
        alias.update({bt.MARKER:bt.HOST_MARKER, bt.ORIGINAL:0x1286})
        self.assertEqual(bt.legacy_label(ports, [alias]), "host-compatible")
        for bad in ({bt.ORIGINAL:bt.LEGACY_VENDOR}, {"idVendor":0x1286}, {"Built-In":False},
                    {"USB Product Name":bt.HCI}, {"AppleUSBAlternateServiceRegistryID":2}):
            self.assertEqual(bt.legacy_label(ports, [alias | bad]), "unconfirmed")
        with patch("camera_runtime.registry", side_effect=[ports,[alias]] * 3):
            self.assertRaises(ValueError, mesh.defaults.start_variant, variants)
            variants.append((mesh.HOST,392,mesh.HOST_TREE))
            self.assertRaises(ValueError, mesh.defaults.start_variant, variants[::-1])
            self.assertEqual(mesh.defaults.start_variant(variants), variants)
        ports[0]["UsbConnector"] = 0
        self.assertEqual(bt.selection(ports), "unconfirmed")

    def test_combo_changes_only_one_codeless_plist(self):
        bt = mesh.bt
        original = {str(i): "same" for i in range(391)} | {bt.PLIST: sha256(bt.payload()).hexdigest()}
        raw = bt.payload(composite=True)
        expected = original | {bt.PLIST: sha256(raw).hexdigest()}
        with patch.object(mesh, "START_TREE", mesh.fingerprint(original)), \
             patch.object(mesh, "COMBO_TREE", mesh.fingerprint(expected)):
            self.assertEqual(combo.project(original), (expected, raw))
            self.assertRaises(ValueError, combo.project, original | {"12": "other"})
            self.assertRaises(ValueError, combo.project, expected)
        plist = plistlib.loads(raw)
        self.assertNotIn("CFBundleExecutable", plist)
        merge, configure = (plist["IOKitPersonalities"][k] for k in
                            ("Surface Book 2 internal HCI", "Surface Book 2 HS06 configuration"))
        self.assertEqual(merge["IOProviderMergeProperties"][bt.MARKER], bt.COMBO_MARKER)
        self.assertEqual(configure, bt.MATCH | dict(IOClass="AppleUSBHostCompositeDevice",
                         CFBundleIdentifier=bt.COMPOSITE, IOProviderClass="IOUSBHostDevice",
                         IOPropertyMatch=bt.PROPERTIES))
        self.assertEqual(stage_wireless.desktop("combo.cfg"), (mesh.COMBO, mesh.check_combo))
        self.assertEqual(mesh.COMBO.shortcut, b"if chainloader /SB2/combo/OpenCore.efi; then\n  boot\nfi\n")

    def test_combo_marker_needs_both_interfaces_and_known_recovery(self):
        bt = mesh.bt
        variant = [(mesh.COMBO, 392, mesh.COMBO_TREE)]
        device = bt.MATCH | bt.PROPERTIES | {"IOObjectClass":"IOUSBHostDevice",
                  "USB Product Name":bt.HCI, bt.MARKER:bt.COMBO_MARKER}
        port = dict(IOObjectClass="AppleUSB20XHCIPort", IORegistryEntryName="HS06",
                    UsbConnector=255, locationID=bt.PORT, IORegistryEntryChildren=[device])
        self.assertEqual(bt.selection([port]), "composite")
        with patch("camera_runtime.registry", return_value=[port]):
            self.assertRaises(ValueError, mesh.defaults.start_variant, variant)
            child = dict(IOObjectClass="IOUSBHostInterface", bInterfaceNumber=0, bConfigurationValue=1,
                         bInterfaceClass=224, bInterfaceSubClass=1, bInterfaceProtocol=1)
            device.update(kUSBCurrentConfiguration=1, IORegistryEntryChildren=[child, child | {"bInterfaceNumber":1}])
            self.assertRaises(ValueError, mesh.defaults.start_variant, [])
            self.assertEqual(mesh.defaults.start_variant(variant), variant)
            device["locationID"] += 1
            self.assertRaises(ValueError, mesh.defaults.start_variant, variant)
            device["locationID"] = bt.PORT
            device[bt.MARKER] = "hs06-v1"
            self.assertEqual(mesh.defaults.start_variant(variant), [])

    def test_label_does_not_infer_shortcut_from_executable(self):
        import surface_orchard
        from fusion_state import wifi_status
        self.assertIn("Start/Combo/Twin/Port", wifi_status({"fusion_trial":"auto",
                                                              "auto_station_family":"start.cfg"}))
        with patch("camera_runtime.registry", return_value=[]), patch("surface_bluetooth.selection") as match:
            for kind, label in (("composite","combo.cfg"), ("twin","twin.cfg"), ("port","port.cfg"),
                                ("host","host.cfg"), ("selected","start.cfg")):
                match.return_value = kind
                self.assertTrue(surface_orchard.start_label().startswith(label))
            match.return_value = "selected"
            self.assertTrue(surface_orchard.mesh_label().startswith("hci.cfg"))
            for value in ("absent","original","ambiguous"):
                match.return_value = value
                self.assertIn("not confirmed",surface_orchard.mesh_label())

    def test_staging_never_authorizes_live_or_other_profiles(self):
        import peer_start
        with patch.object(peer_start.lease, "platform") as preflight:
            self.assertRaises(ValueError, peer_start.verified_media, None, profile="mesh.cfg",
                              live=True, hci_staging=True)
            self.assertRaises(ValueError, peer_start.verified_media, None, profile="relay.cfg",
                              hci_staging=True)
            preflight.assert_not_called()
        self.assertRaises(ValueError, mesh.defaults.check, mesh=True, hci_staging=True)
        with patch.object(mesh.defaults, "dispatch", return_value=False), \
             patch("station_update.repaired_inputs", side_effect=ValueError):
            self.assertRaises(ValueError,mesh.defaults.hci_staging_dispatch)

    def setUp(self):
        self.rows = [dict(BundlePath="BlueToolFixup.kext", Enabled=True, Comment="V2.6.9"),
                     dict(BundlePath="USBPorts.kext", Enabled=True)]
        drivers = [dict(Path=name, LoadEarly=True, Enabled=True, Arguments="")
                   for name in (mesh.VARIABLE, "OpenRuntime.efi")]
        self.nvram = {"Add": {mesh.APPLE: {"boot-args": "retained"}}, "Delete": {},
                      "WriteFlash": False, "LegacyOverwrite": False, "LegacySchema": {}}
        self.cfg = {"Misc": {"Boot": {"ShowPicker": True,"Timeout": 5}},
                    "Kernel": {"Add": self.rows, "Force": []}, "NVRAM": self.nvram,
                    "UEFI": {"Drivers": drivers, "Quirks": {"ForceOcWriteFlash":False,
                                                            "RequestBootVarRouting": True}}}

    def test_only_selection_and_volatile_argument_change(self):
        expected = deepcopy(self.cfg)
        expected["Kernel"]["Add"][0]["Enabled"] = False
        expected["NVRAM"]["Add"][mesh.APPLE]["boot-args"] = "retained bt-transport-override=0"
        self.assertEqual(plistlib.loads(mesh.config(plistlib.dumps(self.cfg))), expected)
        self.assertEqual(mesh.MESH.shortcut, b"if chainloader /SB2/mesh/OpenCore.efi; then\n  boot\nfi\n")
        self.assertEqual(stage_wireless.desktop("mesh.cfg"), (mesh.MESH, mesh.check))
        self.assertEqual(stage_daily.direct_profiles()["mesh"], (mesh.MESH, mesh.TREE, mesh.check))
        self.assertEqual(mesh.defaults.MESH_MENU, mesh.review.HELPERS["OrchardWiFi"])

    def test_hci_only_adds_the_internal_match(self):
        raw = mesh.config(plistlib.dumps(self.cfg))
        src = {str(i): "pin" for i in range(390)}
        src["config.plist"] = sha256(raw).hexdigest()
        changed = mesh.bt.extend(raw, mesh=True)
        cfg = plistlib.loads(changed)
        rule = cfg["Kernel"]["Add"].pop()
        self.assertEqual(cfg, plistlib.loads(raw))
        self.assertEqual(rule["ExecutablePath"], "")
        self.assertEqual(rule["BundlePath"], mesh.bt.BUNDLE)
        result = src | {"config.plist":sha256(changed).hexdigest(),
                        mesh.bt.PLIST:sha256(mesh.bt.payload()).hexdigest()}
        with patch.object(mesh, "TREE", mesh.fingerprint(src)), \
             patch.object(mesh, "HCI_TREE", mesh.fingerprint(result)):
            self.assertEqual(mesh.hci_project(src, raw)[0], result)
            self.assertRaises(ValueError, mesh.hci_project, src, raw+b" ")
            self.assertRaises(ValueError, mesh.hci_project, src | {"0":"changed"}, raw)
        self.assertRaises(ValueError, mesh.bt.extend, changed, mesh=True)
        self.assertRaises(ValueError, mesh.bt.extend, plistlib.dumps(self.cfg), mesh=True)
        cfg["NVRAM"]["Add"][mesh.APPLE]["boot-args"] = "retained"
        self.assertRaises(ValueError, mesh.bt.extend, plistlib.dumps(cfg), mesh=True)
        self.assertEqual(mesh.HCI.shortcut, b"if chainloader /SB2/hci/OpenCore.efi; then\n  boot\nfi\n")
        self.assertEqual(stage_wireless.desktop("hci.cfg"), (mesh.HCI, mesh.check_hci))
        self.assertEqual(stage_daily.direct_profiles()["hci"], (mesh.HCI, mesh.HCI_TREE, mesh.check_hci))

    def test_hci_requires_mesh_fallback(self):
        import tempfile
        with tempfile.TemporaryDirectory() as tmp:
            usb = Path(tmp)
            (usb/"hci.cfg").touch()
            self.assertRaises(ValueError, mesh.defaults.direct_entries, usb)
            (usb/"mesh.cfg").touch()
            self.assertEqual(mesh.defaults.direct_entries(usb),
                             [(mesh.MESH,391,mesh.TREE), (mesh.HCI,392,mesh.HCI_TREE)])
            (usb/"start.cfg").touch()
            self.assertEqual(mesh.defaults.direct_entries(usb)[-1], (mesh.START,392,mesh.START_TREE))
            (usb/"combo.cfg").touch()
            self.assertEqual(mesh.defaults.direct_entries(usb)[-1], (mesh.COMBO,392,mesh.COMBO_TREE))
            (usb/"start.cfg").unlink()
            self.assertRaises(ValueError, mesh.defaults.direct_entries, usb)
            (usb/"start.cfg").touch()
            (usb/"hci.cfg").unlink()
            self.assertRaises(ValueError, mesh.defaults.direct_entries, usb)

    def test_start_changes_only_the_hci_station(self):
        radio = mesh.review.WIFI_BIN
        base = {str(i): "pin" for i in range(391)} | {radio: mesh.review.STATION_DIGEST}
        expected = base | {radio: start.RADIO}
        with patch.object(mesh, "HCI_TREE", mesh.fingerprint(base)), \
             patch.object(mesh, "START_TREE", mesh.fingerprint(expected)):
            self.assertEqual(start.project(base, start.RADIO), expected)
            self.assertRaises(ValueError, start.project, base, mesh.review.STATION_DIGEST)
            self.assertRaises(ValueError, start.project, base | {"4": "changed"}, start.RADIO)
        self.assertEqual(stage_wireless.desktop("start.cfg"), (mesh.START, mesh.check_start))
        self.assertEqual(mesh.START.shortcut, b"if chainloader /SB2/start/OpenCore.efi; then\n  boot\nfi\n")
        self.assertRaises(ValueError, mesh.defaults.check, usb=Path("/"), start=True, mesh=True)
        self.assertRaises(ValueError, mesh.defaults.check, usb=Path("/"), start=True, hci_staging=True)

    def test_live_hci_requires_matching_entry(self):
        variant = [(mesh.HCI,392,mesh.HCI_TREE)]
        with patch("camera_runtime.registry", return_value=[]), patch("surface_bluetooth.selection") as match:
            match.return_value = "selected"
            self.assertRaises(ValueError,mesh.defaults.mesh_variant,[])
            self.assertEqual(mesh.defaults.mesh_variant(variant),variant)
            match.return_value = "original"
            self.assertEqual(mesh.defaults.mesh_variant([]),[])
            match.return_value = "ambiguous"
            self.assertRaises(ValueError,mesh.defaults.mesh_variant,variant)

    def test_refuse_flash_or_ambiguous_controls(self):
        for section, override in (
            (self.nvram, {"WriteFlash":True}), (self.nvram, {"Delete":{mesh.APPLE:["boot-args"]}}),
            (self.nvram, {"LegacyOverwrite":True}), (self.cfg["UEFI"]["Quirks"], {"ForceOcWriteFlash":True}),
            (self.cfg["UEFI"], {"Drivers":[]}), (self.cfg["Kernel"], {"Add":self.rows*2}),
            (self.cfg["Kernel"], {"Force":[self.rows[0]]}),
            (self.nvram["Add"][mesh.APPLE], {"boot-args":"bt-transport-override=1"}),
            (self.nvram["Add"][mesh.APPLE], {"boot-args":"dart=0"})):
            with patch.dict(section, override):
                self.assertRaises(ValueError, mesh.config, plistlib.dumps(self.cfg))

    def test_exact_three_file_delta(self):
        raw = plistlib.dumps(self.cfg)
        base = {str(i):"pin" for i in range(388)}
        base.update({mesh.review.WIFI_BIN:mesh.review.RELAY_BINARY, mesh.GPU_BIN:mesh.review.POWER_STATE[1],
                     "config.plist":sha256(raw).hexdigest()})
        with patch.object(mesh.review,"RELAY_TREE",mesh.fingerprint(base)):
            projection = mesh.review.projection(base, mesh.review.STATION_DIGEST)
            data = mesh.config(raw)
            expected = projection | {"config.plist":sha256(data).hexdigest()}
            with patch.object(mesh.review,"PROJECTION",mesh.fingerprint(projection)), \
                    patch.object(mesh,"TREE",mesh.fingerprint(expected)):
                self.assertEqual(mesh.project(base,raw),(expected,data))
                self.assertRaises(ValueError,mesh.project,base,raw+b" ")
                self.assertRaises(ValueError,mesh.project,base | {"0":"changed"},raw)
