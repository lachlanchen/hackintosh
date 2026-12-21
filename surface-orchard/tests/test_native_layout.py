import os
from pathlib import Path
import plistlib
import struct
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import native_layout as layout
import check_peer_build as peer
import peer_controller as controller
import peer_layout
import peer_setup as setup


class LayoutTests(unittest.TestCase):
    def test_mapper_callbacks_must_be_all_local_or_all_inherited(self):
        for mapped in (False, True):
            slots = [0]*463
            links, symbols = {}, {}
            for i, inherited in layout.MAPPER_CALLBACKS.items():
                if mapped:
                    local = "__ZN22MarvellW8897Controller" + layout.SERVICE_SIGNATURES[inherited]
                    slots[i] = symbols[local] = 4096+i
                else:
                    links[1024+i*8] = inherited
            driver = Mock(symbols=symbols)
            driver.table.return_value = (1024, slots)
            driver.bindings.return_value = links
            layout.check_mapper_callbacks(driver, mapped=mapped)
            for wrong in (not mapped, int(mapped), None):
                self.assertRaises(ValueError, layout.check_mapper_callbacks, driver, mapped=wrong)
            for i in (128, 257, 258):
                old, slots[i] = slots[i], slots[i]+1
                self.assertRaisesRegex(ValueError, str(i), layout.check_mapper_callbacks, driver, mapped=mapped)
                slots[i] = old
                with patch.dict(links, {1024+i*8: "wrong"}):
                    self.assertRaisesRegex(ValueError, str(i), layout.check_mapper_callbacks, driver, mapped=mapped)

    def test_peer_host_digest_covers_controller_and_included_station_code(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            code = root/peer.WIFI
            code.mkdir(parents=True)
            includes = root/"orchard"
            includes.mkdir()
            controller = code/"MarvellW8897Controller.cpp"
            controller.write_bytes(b"station")
            pin = peer.host_sources(root)
            # Firmware is never compiled in the relocatable link.
            (code/"MarvellW8897EmbeddedFirmware.cpp").write_bytes(b"fixture")
            self.assertEqual(peer.host_sources(root), pin)
            controller.write_bytes(b"changed")
            self.assertNotEqual(peer.host_sources(root), pin)
            controller.write_bytes(b"station")
            mapper = code/"RadioMapper.inc"
            mapper.write_bytes(b"mapped")
            self.assertNotEqual(peer.host_sources(root), pin)
            mapper.unlink()
            self.assertEqual(peer.host_sources(root), pin)
            extra = includes/"StationToggle.inc"
            extra.write_bytes(b"changed")
            self.assertNotEqual(peer.host_sources(root), pin)
            extra.unlink()
            extra.symlink_to(controller)
            with self.assertRaises(ValueError):
                peer.host_sources(root)

    def test_peer_relocatable_link_needs_both_sides_and_no_image(self):
        baseline = {f"_input{i}" for i in range(930)}
        bindings = peer.PROBES
        imports = baseline | {peer.IMAGE_SYMBOL}
        peer.check_link(baseline, bindings, bindings, imports)
        mapped = {f"_input{i}" for i in range(941)}
        peer.check_link(mapped, bindings, bindings, mapped | {peer.IMAGE_SYMBOL}, 18)
        for version, wrong in ((12,mapped), (18,baseline), (19,mapped)):
            with self.assertRaises(ValueError):
                peer.check_link(wrong, bindings, bindings, wrong | {peer.IMAGE_SYMBOL}, version)
        for name in bindings:
            for host, provided in ((bindings - {name}, bindings), (bindings, bindings - {name})):
                with self.assertRaises(ValueError):
                    peer.check_link(baseline, host, provided, imports)
        for bad in (baseline, imports | {"_extra"}, imports - {"_input0"}):
            with self.assertRaises(ValueError):
                peer.check_link(baseline, bindings, bindings, bad)
        for unwanted in (peer.IMAGE_SYMBOL, "_kmod_info", "_MarvellW8897_start", "_MarvellW8897_stop"):
            with self.assertRaises(ValueError):
                peer.check_link(baseline, bindings, bindings | {unwanted}, imports)

    def test_peer_station_and_firmware_inputs_travel_together(self):
        host = peer.WIFI/"MarvellW8897MlanHost.cpp"
        join = peer.MLAN/"mlan_join.c"
        for revision, digest, expected in (
            (18, peer.FUSION_HOST, peer.RECOVERY_JOIN),
            (12, peer.RECOVERY_HOST, peer.RECOVERY_JOIN),
            (11, peer.SESSION_HOST, peer.SESSION_DELTA[join.name]),
            (7, peer.INPUTS[host], peer.PROTOCOL_INPUTS[join.name]),
        ):
            version, files = peer.station_inputs(digest)
            self.assertEqual((version, files[host], files[join]), (revision, digest, expected))
        self.assertEqual(len(set(peer.TREES.values())), 4)
        for name, digest in peer.FUSION_DELTA.items():
            self.assertEqual(peer.station_inputs(peer.FUSION_HOST)[1][peer.MLAN/name], digest)
            self.assertNotEqual(peer.station_inputs(peer.RECOVERY_HOST)[1][peer.MLAN/name], digest)
        with self.assertRaisesRegex(ValueError, "Unexpected station host"):
            peer.station_inputs("0" * 64)

    @unittest.skipUnless(os.getenv("ORCHARD_NATIVE_BINARY"), "needs local 24G720 kernel")
    def test_peer_receive_time_chain(self):
        kernel = layout.Image(layout.KERNEL, 12)
        peer.verify_action_layout(kernel)
        read = kernel.read
        for name, offset in (
            (controller.ACTION_EVENT, 788), (controller.ACTION_EVENT, 1659),
            (controller.ACTION_INPUT, 73), (controller.PEER_INPUT, 580),
            ("__ZN22IO80211AWDLPeerManager23actionFrameProcessInputEP13IO80211BufferjPvm", 1168),
            ("__ZN15IO80211AWDLPeer17actionFrameReportEP24actionFrameReportContext", 1051),
            ("__ZN15IO80211AWDLPeer23getFwAFReceiveTimeStampEv", 8),
        ):
            def altered(where, size):
                data = read(where, size)
                if where != kernel.symbols[name]:
                    return data
                return data[:offset] + bytes([data[offset] ^ 1]) + data[offset+1:]

            with self.subTest(name=name, offset=offset), patch.object(kernel, "read", side_effect=altered):
                with self.assertRaisesRegex(ValueError, "action|timestamp"):
                    peer.verify_action_layout(kernel)

    @unittest.skipUnless(os.getenv("ORCHARD_NATIVE_BINARY"), "needs local 24G720 kernel")
    def test_peer_sync_field_readers(self):
        kernel = layout.Image(layout.KERNEL, 12)
        peer.verify_controls(kernel)
        for name in ("IO80211VirtualInterface", "IO80211AWDLProtocol"):
            layout.check_class_size(kernel, name, 0x120)
            with self.assertRaisesRegex(ValueError, name):
                layout.check_class_size(kernel, name, 0x128)
        read = kernel.read
        methods = {key for key, _, _ in peer.SYNC_METHODS}
        self.assertEqual(len(methods), 12)
        self.assertIn("__ZN22IO80211AWDLPeerManager18getAwdlSyncEnabledEP28apple80211_awdl_sync_enabled",
                      methods)
        for key, span, _ in peer.SYNC_METHODS:
            def altered(where, size):
                data = read(where, size)
                if where == kernel.symbols[key] and size == span:
                    return data[:-1] + bytes([data[-1] ^ 1])
                return data

            with self.subTest(key=key), patch.object(kernel, "read", side_effect=altered):
                with self.assertRaisesRegex(ValueError, "AWDL control layout"):
                    peer.verify_controls(kernel)

    @unittest.skipUnless(os.getenv("ORCHARD_NATIVE_BINARY"), "needs local 24G720 kernel")
    def test_idle_peer_setup_bodies_and_dispatch(self):
        kernel = layout.Image(layout.KERNEL, 12)
        setup.verify(kernel)
        spans = [(key, n) for key, n, _ in setup.METHODS]
        for num, op, key, payload, _, _, _, n, _, outer in setup.ROUTES:
            ext, internal, _ = setup.targets(num, "AWDL_"+key, "awdl_"+payload, op)
            spans.append((internal, 85))
            if outer:
                spans.append((ext, n))
        self.assertEqual(len(set(spans)), 39)
        read = kernel.read
        for key, n in spans:
            def altered(where, size):
                data = read(where, size)
                if where == kernel.symbols[key] and size == n:
                    return data[:-1] + bytes([data[-1] ^ 1])
                return data
            with self.subTest(key=key), patch.object(kernel, "read", side_effect=altered):
                with self.assertRaises(ValueError):
                    setup.verify(kernel)

    @unittest.skipUnless(os.getenv("ORCHARD_NATIVE_BINARY"), "needs local 24G720 kernel")
    def test_startup_owner_and_role_checks_require_reviewed_methods(self):
        kernel = layout.Image(layout.KERNEL, 12)
        peer_layout.check_peer_start(kernel)
        self.assertEqual(len(set(peer_layout.START_METHODS)), 9)
        read = kernel.read
        for key, n, _ in peer_layout.START_METHODS:
            def altered(where, size):
                data = read(where, size)
                if where == kernel.symbols[key] and size == n:
                    return data[:-1] + bytes([data[-1] ^ 1])
                return data
            with self.subTest(key=key), patch.object(kernel, "read", side_effect=altered):
                with self.assertRaisesRegex(ValueError, "peer controller startup order"):
                    peer_layout.check_peer_start(kernel)

    def test_pure_slots_require_the_concrete_method_and_parameter_types(self):
        pure = {"___cxa_pure_virtual"}
        real = {"__ZN25AppleBCMWLANInfraProtocol10getCHANNELEP23apple80211_channel_data"}
        ours = "__ZN12OrchardInfra10getCHANNELEP23apple80211_channel_data"
        self.assertTrue(layout.match_slot(pure, real, {ours}, None))
        for bad in (ours.replace("CHANNEL", "POWERSAVE"), ours.replace("EP23", "ER23"),
                    ours.replace("__ZN", "__ZNK"), "unknown"):
            self.assertFalse(layout.match_slot(pure, real, {bad}, None))
        self.assertFalse(layout.match_slot(pure, set(), {ours}, None))
        self.assertFalse(layout.match_slot(pure, real, set(), "___cxa_pure_virtual"))

    def test_power_and_termination_service_argument_is_not_the_subclass(self):
        for suffix in ("13willTerminateEPS_j", "22powerStateWillChangeToEmmPS_",
                       "21powerStateDidChangeToEmmPS_"):
            base = {"__ZN9IOService" + suffix}
            override = "__ZN22MarvellW8897Controller" + suffix.replace("PS_", "P9IOService")
            self.assertTrue(layout.match_slot(base, set(), {override}, None))
            for wrong in (override + "j", override.replace("9IOService", "S_"),
                          override.replace("9IOService", "11IOPCIDevice"),
                          override.replace("EP", "EmP").replace("EmmP", "EmP")):
                self.assertFalse(layout.match_slot(base, set(), {wrong}, None))

    def test_inherited_slots_require_exact_links(self):
        method = "__ZN9IOService5probeEPS_Pi"
        override = "__ZN22MarvellW8897Controller5probeEP9IOServicePi"
        self.assertTrue(layout.match_slot({method}, set(), {override}, None))
        self.assertTrue(layout.match_slot({method}, set(), set(), method))
        self.assertFalse(layout.match_slot({method}, set(), set(), override))
        self.assertFalse(layout.match_slot({method}, set(), {override}, method))
        self.assertFalse(layout.match_slot({"unknown"}, set(), {"other"}, None))

    @unittest.skipUnless(os.getenv("ORCHARD_NATIVE_BINARY"), "needs local 24G720 and compiled Marvell executable")
    def test_exact_files_and_bad_in_memory_readbacks(self):
        kernel = layout.Image(layout.KERNEL, 12)
        path = Path(os.environ["ORCHARD_NATIVE_BINARY"])
        driver = layout.Image(path, 11)
        info = plistlib.loads((path.parent.parent/"Info.plist").read_bytes())
        station = info["IOKitPersonalities"]["MarvellW8897-PCIe"]
        mapped = "IOPCIUseDeviceMapper" in station
        if mapped:
            self.assertIs(station["IOPCIUseDeviceMapper"], True)
        layout.check_mapper_callbacks(driver, mapped=mapped)
        self.assertRaises(ValueError, layout.check_mapper_callbacks, driver, mapped=not mapped)
        table, read = driver.table, driver.read
        base = driver.symbols["__ZZN12_GLOBAL__N_114differentClassEvE7classes"]

        def swapped(name, count, exact=True):
            start, slots = table(name, count, exact)
            if name == "OrchardInfra":
                slots = list(slots)
                slots[465], slots[466] = slots[466], slots[465]
            return start, slots

        def wrong_size(where, size):
            value = read(where, size)
            return value[:8] + bytes(8) if where == base and size == 16 else value

        with patch.object(driver, "table", side_effect=swapped), self.assertRaisesRegex(ValueError, "method 465"):
            layout.check_methods(kernel, driver)
        with patch.object(driver, "read", side_effect=wrong_size), self.assertRaisesRegex(ValueError, "IO80211Controller"):
            layout.check_sizes(kernel, driver)
        links = driver.bindings()
        location = driver.symbols["__ZTV11OrchardPort"] + 32
        links[location] = links[location + 8]
        with patch.object(driver, "bindings", return_value=links), self.assertRaisesRegex(ValueError, "OrchardPort virtual method 2"):
            layout.check_methods(kernel, driver)
        layout.check_sizes(kernel, driver)
        layout.check_command_status(kernel, driver)
        self.check_message_mutations(kernel)
        method = driver.symbols["__ZN22MarvellW8897Controller19isCommandProhibitedEi"]
        old = bytes.fromhex("554889e58a875804000024015dc3")
        def stale_width(where, size):
            return old.ljust(size, b"\0") if where == method else read(where, size)
        with patch.object(driver, "read", side_effect=stale_width), self.assertRaisesRegex(ValueError, "32-bit"):
            layout.check_command_status(kernel, driver)
        layout.check_workers(driver)
        _, slots = table("MarvellW8897Controller",463)
        for index in (209,306,395,397):
            broken=list(slots)
            broken[index]=0
            with patch.object(driver, "table", return_value=(0,broken)), self.assertRaisesRegex(ValueError, "worker"):
                layout.check_workers(driver)
        layout.check_binding(driver)
        _, port = table("OrchardPort", 340)
        for index in (208, 270, 308, 309):
            broken = list(port)
            broken[index] = int(not port[index])
            with patch.object(driver, "table", return_value=(0, broken)), self.assertRaises(ValueError):
                layout.check_binding(driver)
        self.assertEqual(layout.check_methods(kernel, driver), (234, 1224) if mapped else (231, 1227))

    def check_message_mutations(self, kernel):
        layout.check_station_messages(kernel)
        read = kernel.read
        event = kernel.symbols["__ZN11IO80211Glue18sendEventAndFilterEP21postMessageQueueEntry"]
        table = event + 211 + struct.unpack("<i", read(event + 207, 4))[0]
        scan = "__ZN14WCLScanManager"
        board = "ER20bulletinBoardMessage"
        cmd = kernel.symbols["__ZN14WCLJoinManager27handleSendCandidateToDriverEPv"] + 759
        req = "__ZN14WCLJoinRequest"
        candidates = "P25apple80211AssocCandidates"
        cases = (
            *((kernel.symbols[key], span-1, "station join path") for key, span, _ in layout.JOIN_PATH),
            (event + 204, 0, "table reference"),
            (kernel.symbols[scan + "11sendRequestEP14WCLScanRequest"] + 52, 1, "message size"),
            (kernel.symbols[scan + "16handleScanResultEPv"] + 17, 3, "message size"),
            (kernel.symbols[scan + "20scanDoneEventHandler" + board] + 26, 4, "message size"),
            (kernel.symbols[scan + "22ScanResultEventHandler" + board] + 26, 3, "result limits"),
            (kernel.symbols[scan + "22ScanResultEventHandler" + board] + 26, 13, "result limits"),
            (kernel.symbols["__ZN16IO80211BSSBeacon20setBeaconDataFromMsgER14BeaconMetaDataPh"],
             128, "beacon fields"),
            (cmd, 2, "join command"),
            (cmd, 10, "join command"),
            (kernel.symbols[req + "23fillAssocCandidatesListE" + candidates +
                            "29apple80211_battery_save_modesR14wnmStateInfo_tb"], 410, "join fields"),
            (kernel.symbols[req + "18addAssocCandidatesEP16WCLJoinCandidate" + candidates],
             153, "join fields"),
            (kernel.symbols[req + "12trimRsnIeLenEv"], 20, "join fields"),
            (kernel.symbols["__ZN18IO80211ScanRequest23getScanRequestForDriverER21apple80211ScanRequestRjRyb"],
             183, "scan request fields"),
            (kernel.symbols["__ZN23AppleBCMWLANScanAdapter14startEventScanEP21apple80211ScanRequest"],
             1998, "scan request fields"),
            (kernel.symbols["__ZN18IO80211ScanRequest12getShortSSIDEv"],
             8, "scan request fields"),
            (kernel.symbols["__ZN18IO80211ScanManager16validateScanDataEP20apple80211_scan_data"],
             114, "scan request fields"),
            (kernel.symbols["__ZN22WCLDeviceConfiguration19setValidChannelInfoEv"],
             149, "scan request fields"),
            (kernel.symbols["__ZN16WCLConfigManager15loadChannelInfoEv"],
             73, "scan request fields"),
        )
        for location, index, message in cases:
            def changed(where, size):
                data = bytearray(read(where, size))
                if where == location:
                    data[index] ^= 1
                return data
            with self.subTest(message=message, index=index), patch.object(kernel, "read", side_effect=changed):
                with self.assertRaisesRegex(ValueError, message):
                    layout.check_station_messages(kernel)
        for code in layout.STATION_EVENTS:
            def swapped(where, size):
                if where == table + code * 8:
                    return read(table + (237 if code == 201 else 201) * 8, size)
                return read(where, size)
            with self.subTest(event=code), patch.object(kernel, "read", side_effect=swapped):
                with self.assertRaisesRegex(ValueError, f"event {code}"):
                    layout.check_station_messages(kernel)
