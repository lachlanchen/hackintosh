import contextlib
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gpu as gpu


class AuditFailure(unittest.TestCase):
    def test_only_matching_failed_reads_are_printed(self):
        import fusion_state as f
        node=dict(IOObjectClass=gpu.MANUAL,CFBundleIdentifier=f.GPU,IORegistryEntryID=23,
                  OrchardAperturePolicy="board-audit-v1",OrchardDomainPolicy="direct-survey-v1",
                  OrchardBoardState="read-not-confirmed",OrchardBoardStep="rom-compare",
                  OrchardBoardFault="deadline",OrchardBoardTransaction="size-not-confirmed",
                  OrchardBoardCleanup="postconditions-observed")
        def device(*rows):
            return f.marks(f.BOARD_KEYS+f.LEASE_KEYS+f.PMU_KEYS+f.AUDIT_KEYS) | {"IORegistryEntryChildren":rows}
        original=device(node)
        message=gpu.audit_failure(original,device(dict(node)))
        self.assertIn("step=rom-compare fault=deadline",message)
        self.assertIn("Do not retry",message)
        for changed in (None,device(),device(node,node),device(node|{"IORegistryEntryID":24}),
                        device(node|{"OrchardBoardFault":"unmap"})):
            self.assertIsNone(gpu.audit_failure(original,changed))
        for key in (*f.AUDIT_FAULT,"OrchardBoardState","OrchardAperturePolicy","CFBundleIdentifier"):
            for value in (None,"not-a-status",[],b"deadline","deadline\nextra"):
                invalid=device(node|{key:value})
                self.assertIsNone(gpu.audit_failure(invalid,invalid))


def header(body):
    data = bytearray(b"DMAR" + struct.pack("<IB", 36 + len(body), 1) + bytes(27) + body)
    data[9] = -sum(data) % 256
    return data


BODY = bytes.fromhex("""
    26 01 00 00 00 00 00 00 00 00 00 00
    0000 1800 0000 0000 0000d9fe00000000   0108 0000 0000 0200
    0000 2000 0100 0000 0010d9fe00000000   0308 0000 02f0 1f00   0408 0000 0000 1f00
    0100 2000 0000 0000 0000008d00000000 ff ff 7f 8f 00 00 00 00 0108 0000 0000 0200
""")


class GpuAudit(unittest.TestCase):
    def test_path_domains_require_complete_correlated_inventory(self):
        node=dict(OrchardAperturePolicy="board-v1", OrchardPathPolicy="domains-v1")
        for phase in ("waiting-for-local-request","awaiting-memory","init-needed-and-released"):
            node["OrchardCapacityState"]=phase
            self.assertIsNone(gpu.path_summary(node,paths=True))
            with self.assertRaises(ValueError):
                gpu.path_summary(node|{"OrchardEnginePaths":0xa1ffa444},paths=True)
        node.update(OrchardCapacityState="unknown-table-and-released",OrchardEnginePaths=0xa12fa000)
        result=gpu.path_summary(node,paths=True)
        with contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(gpu.report_inventory(gpu.verified_inventory(node,board=True),result),77)
        self.assertIn("Framebuffer disabled",out.getvalue())
        node.update(OrchardCapacityState="size-confirmed-and-released",OrchardCopyMask=4,
                    OrchardUnsharedMask=4,OrchardVRAMMiB=6144,OrchardAddressableMiB=5760)
        for bad in (True,None,0xa1000000,0xa1100008,0xa1100040,0xa1900000,0xa1100800,
                    0xa2100444,0x1a1100444,float(0xa1100444)):
            with self.assertRaises(ValueError):
                gpu.path_summary(node|{"OrchardEnginePaths":bad},paths=True)
        node["OrchardEnginePaths"]=0xa1ffa444
        self.assertEqual(gpu.path_summary(node,paths=True),(4,4,4,10,63,3))
        with self.assertRaises(ValueError):
            gpu.path_summary(node,paths=False)
        with self.assertRaises(ValueError):
            gpu.path_summary(node|{"OrchardPathPolicy":"old"},paths=True)

    def setUp(self):
        self.memory = {"IOObjectClass": "OrchardGP106MemoryTrial",
                       "OrchardTrainingMemoryState": gpu.SUCCESS, "OrchardTrainingMemoryStatus": 0}
        self.probe = dict(IOObjectClass="OrchardGP106Aperture", OrchardApertureState="GP106-identified",
                          OrchardPCICommand=0, OrchardPCIDState=0, OrchardBoot0=0x136000a1,
                          OrchardDecodeEnableIssued=True, OrchardDecodeRestored=True,
                          IORegistryEntryChildren=[self.memory])
        self.dev = {"IOObjectClass": "IOPCIDevice", "pcidebug": "2:0:0", "IORegistryEntryID":102,
                    "orchard,gp106-aperture-trial": b"\1", "orchard,gp106-memory-trial": b"\1",
                    "IORegistryEntryChildren": [self.probe]}
        for k, v in (("vendor-id", 0x10de), ("device-id", 0x1c20), ("subsystem-vendor-id", 0x1414),
                     ("subsystem-id", 0x24), ("revision-id", 0xa1), ("class-code", 0x030200)):
            self.dev[k] = v.to_bytes(4, "little")
        self.port = {"IOObjectClass": "IOPCIDevice", "IORegistryEntryName": "RP05", "IORegistryEntryID":101,
                     "vendor-id": b"\x86\x80\0\0", "pcidebug": "0:28:4",
                     "IORegistryEntryChildren": [self.dev]}

    def observe(self, *, args=b"", mapper=True, table=header(BODY), extra=(), login=None, second=None, loaded=b""):
        def reader(cmd, *params):
            if cmd == "/usr/sbin/sysctl" and params == ("-n", "kern.bootargs"):
                return args
            if cmd == "/usr/bin/kmutil" and params == ("showloaded","--list-only"):
                return loaded
            self.assertEqual((cmd, *params), (str(gpu.READER), "--dmar-stdout"))
            if table is None:
                raise FileNotFoundError
            return table
        data = {("-n", "RP05"): [self.port, *extra], ("-c", "IOMapper", 1): [{}] if mapper else []}
        def registry(*key):
            snapshot = data[key]
            if second is not None and key == ("-n", "RP05"):
                data[key] = [second]
            return snapshot
        with patch.object(gpu, "registry", side_effect=registry), \
                patch.object(gpu, "login_snapshot", return_value=login), \
                patch.object(gpu, "run", side_effect=reader), contextlib.redirect_stdout(io.StringIO()) as out:
            result = gpu.observe()
        self.assertNotIn("secret", out.getvalue())
        self.output = out.getvalue()
        return result

    def test_missing_login_does_not_date_or_authorize_the_audit_driver(self):
        import fusion_state as f
        self.dev.pop("orchard,gp106-aperture-trial")
        self.dev.update(f.marks(f.BOARD_KEYS+f.LEASE_KEYS+f.PMU_KEYS+f.AUDIT_KEYS+("gp106-manual-trial",)))
        self.probe.update(IOObjectClass=gpu.MANUAL,CFBundleIdentifier=f.GPU,IORegistryEntryID=23,
                          OrchardAperturePolicy="board-audit-v1",OrchardDomainPolicy="direct-survey-v1")
        self.assertEqual(self.observe(), 77)
        self.assertIn("current login observation unavailable", self.output)
        self.assertNotIn("Previous BAR0", self.output)
        self.probe["OrchardDomainPolicy"] = "unknown"
        self.assertEqual(self.observe(), 77)
        self.assertIn("does not match", self.output)

    def test_stopped_board_uses_current_registry_pair_without_gpu_request(self):
        import fusion_state as f
        self.dev.pop("orchard,gp106-aperture-trial")
        self.dev.update(f.marks(f.BOARD_KEYS+f.LEASE_KEYS+f.PMU_KEYS+("gp106-manual-trial",)))
        self.probe.update(IOObjectClass=gpu.MANUAL,CFBundleIdentifier=f.GPU,IORegistryEntryID=23,
                          OrchardAperturePolicy="board-pmu-v1",OrchardDomainPolicy="direct-survey-v1",
                          OrchardCapacityState="init-needed-and-released",OrchardBoardState="read-not-confirmed")
        key=gpu.gtx_generation([self.port],b"0000:02:00.0")
        self.assertTrue(key)
        login=dict(macos_build="24G720",fusion_trial="waiting",boot_session="same",gtx_generation=key,
                   station_video=True,fusion_board=True,fusion_pmu=True)
        data=dict(macos_build="24G720",fusion_trial="stopped",boot_session="same",gtx_generation=key)
        with patch.object(gpu,"run") as live,patch.object(gpu,"login_snapshot",return_value=login), \
             patch.object(gpu,"registry",return_value=[self.port]) as snapshots:
            for change in (dict(fusion_trial="manual"),dict(macos_build="next"),
                           dict(boot_session="old"),dict(gtx_generation="new")):
                self.assertIsNone(gpu.stopped_board(data|change))
            for change in (dict(fusion_trial="manual"),dict(fusion_pmu=1),dict(fusion_audit="True"),
                           dict(fusion_board=False),dict(station_video=None)):
                with patch.dict(login,change):
                    self.assertIsNone(gpu.stopped_board(data))
            snapshots.assert_not_called()
            text=gpu.stopped_board(data)
            self.assertIn("final release not confirmed",text)
            self.assertIn("Do not retry",text)
            self.assertNotIn("deadline",text)
            self.assertEqual([call.args for call in snapshots.call_args_list],[("-n","RP05")]*2)
            for field in (*f.AUDIT_FAULT,*f.BOARD_FIELDS,*f.PMU_FIELDS,"OrchardVRAMMiB",
                          "OrchardCapacityState","OrchardBoardState"):
                with patch.dict(self.probe,{field:"not-a-status"}):
                    self.assertIsNone(gpu.stopped_board(data))
            different=self.dev|{"IORegistryEntryChildren":[self.probe|{"IORegistryEntryID":99}]}
            for changed in (self.port|{"IORegistryEntryID":111},self.port|{"IORegistryEntryChildren":[different]}):
                snapshots.side_effect=[[self.port],[changed]]
                self.assertIsNone(gpu.stopped_board(data))
            snapshots.side_effect=OSError
            self.assertIsNone(gpu.stopped_board(data))
            live.assert_not_called()

    def test_enumeration_continuity(self):
        key = gpu.gtx_generation([self.port],b"0000:02:00.0")
        self.assertRegex(key, "^[0-9a-f]{64}$")
        self.assertEqual(self.observe(login={"gtx_generation":key}),0)
        self.assertEqual(self.observe(login={"gtx_generation":"a"*64}),77)
        self.assertIn("identity changed",self.output)
        self.assertNotIn("a"*64,self.output)
        for entry in (0,-1,True,101,2**64,None):
            with patch.dict(self.dev,IORegistryEntryID=entry):
                self.assertEqual(self.observe(),77)
        for nodes in ([], [self.dev | {"IORegistryEntryID":200}], [self.dev | {"IORegistryEntryChildren":[]}] ):
            self.assertEqual(self.observe(second=self.port | {"IORegistryEntryChildren":nodes}),77)
            self.assertIn("changed during",self.output)
        self.port.update(IORegistryEntryChildren=[],IOPCIExpressLinkStatus=0x7043)
        self.assertEqual(self.observe(login={"gtx_generation":key}),77)
        self.assertIn("present at login",self.output)
        self.assertIn("cached link",self.output)
        self.assertEqual(self.observe(),77)
        self.assertNotIn("at login",self.output)

    def test_login_record_is_private_and_for_this_boot(self):
        session="00000000-0000-4000-8000-000000000001"
        sample = dict(boot_session=session,observation_status="complete",macos_build="24G720",
                      lab_trial=gpu.LAB_PASSIVE,gtx_pci="0000:02:00.0")
        with tempfile.TemporaryDirectory() as tmp, patch.object(gpu,"ROOT",Path(tmp).resolve()), \
                patch.object(gpu,"run",return_value=session.encode()):
            file = gpu.ROOT/"private/last-trial-login.json"
            file.parent.mkdir()
            self.assertIsNone(gpu.login_snapshot())
            file.touch(mode=0o600)
            for invalid in ([], {}, "bad", sample|dict(boot_session=session[:-1]+"2"),
                            sample|dict(lab_trial=None), sample|dict(gtx_generation=1),
                            sample|dict(observation_status="incomplete"),sample|dict(gtx_pci=None),
                            sample|dict(macos_build="24G721")):
                file.write_text(json.dumps(invalid))
                self.assertIsNone(gpu.login_snapshot())
            file.write_text(json.dumps(sample))
            self.assertEqual(gpu.login_snapshot(),sample)
            file.chmod(0o644)
            self.assertIsNone(gpu.login_snapshot())
            file.chmod(0o600)
            file.symlink_to(file.rename(file.with_suffix(".moved")))
            self.assertIsNone(gpu.login_snapshot())

    def test_compute_boot_only_accepts_fresh_manual_driver(self):
        del self.dev["orchard,gp106-aperture-trial"]
        self.dev["orchard,gp106-manual-trial"] = b"\1"
        node = dict(IOObjectClass=gpu.MANUAL, CFBundleIdentifier="art.lazying.driver."+gpu.MANUAL,
                    OrchardAperturePolicy="physical-v2",
                    OrchardApertureState="waiting-for-local-request",OrchardTrainingMemoryState="awaiting-identity")
        self.dev["IORegistryEntryChildren"] = [node]
        loaded = "art.lazying.driver."+gpu.MANUAL+" (0.1.0) "+gpu.MANUAL_UUID
        initial = gpu.waiting([self.port],loaded)
        self.assertTrue(initial)
        addr = b"0000:02:00.0"
        self.assertEqual(gpu.compute_owner([self.port],addr,loaded),("physical-v2",node))
        self.assertEqual(gpu.waiting([self.port],loaded+"\nart.lazying.driver.OrchardCamera (0.1.0)"), initial)
        retired = loaded.replace(gpu.MANUAL_UUID,"AFCCCD76-E317-3F53-8ABD-77CF3524AB0C")
        self.assertIsNone(gpu.compute_owner([self.port],addr,retired))
        with patch.dict(node):
            del node["OrchardAperturePolicy"]
            self.assertEqual(gpu.compute_owner([self.port],addr,retired),("retired",node))
            self.assertIsNone(gpu.waiting([self.port],retired))
        for bad in ("", loaded[:-1], loaded.replace(gpu.MANUAL_UUID,"AFCCCD76-E317-3F53-8ABD-77CF3524AB0C"),
                    loaded+"\n"+loaded, loaded+"\nbrainworks.driver.MarvellW8897",
                    loaded+"\nart.lazying.driver.OrchardFrontVideo",loaded.replace("0.1.0","0.1.1")):
            self.assertIsNone(gpu.compute_owner([self.port],addr,bad))
            self.assertIsNone(gpu.waiting([self.port],bad))
        for field in ("OrchardBAR0Check","OrchardAperturePolicy","OrchardBoot0","OrchardPCICommand","OrchardTrainingMemoryStatus",
                      "OrchardApertureState","CFBundleIdentifier","OrchardTrainingMemoryState"):
            with patch.dict(node,{field:0}):
                self.assertIsNone(gpu.waiting([self.port],loaded))
        snapshot = dict(gtx_generation=initial, compute_trial="physical-v2",
                        gpu_aperture=gpu.aperture_state([self.port],b"0000:02:00.0"),
                        ac_power=True,intel_accelerator_attached=True)
        result = {"--list-only":loaded.encode(),"-buildVersion":b"24G720", "kern.bootargs":b"-v",
                  "ps":b"AC Power","--dmar-stdout":header(BODY)}
        marked = set()
        def registry(kind, key, *args):
            if kind == "-k":
                return [{}] if key in marked else []
            return [self.port] if kind == "-n" else [{}]
        with patch.object(gpu,"login_snapshot",return_value=snapshot), \
                patch.object(gpu,"run",side_effect=lambda *args:result[args[-1]]), \
                patch.object(gpu,"registry",side_effect=registry), \
                patch("orchard_postboot.registry",side_effect=lambda kind,key,*args: [{}] if key in marked else []), \
                patch("check_restart.route_present",return_value=True) as route, \
                contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(gpu.check_compute_boot(),0)
            self.assertEqual(gpu.check_compute_boot(capacity=True),77)
            inv = loaded.replace(gpu.MANUAL_UUID,gpu.INVENTORY_UUID)
            with patch.dict(node,OrchardAperturePolicy="inventory-v1",OrchardCapacityState="awaiting-memory"), \
                    patch.dict(result,{"--list-only":inv.encode()}):
                self.assertEqual(gpu.check_compute_boot(survey=True),77)
                with patch.dict(snapshot,compute_trial="inventory-v1"):
                    self.assertEqual(gpu.check_compute_boot(survey=True),77)
                    baseline = ("waiting", "a"*64)
                    with patch.dict(snapshot,radio_map_trial="waiting",radio_map_generation=baseline[1]):
                        with patch.object(gpu,"radio_map_snapshot",return_value=baseline) as sample:
                            self.assertEqual(gpu.check_compute_boot(survey=True),0)
                            self.assertEqual(sample.call_count,2)
                        for wrong in (("released",None),("waiting","b"*64),("unconfirmed",None),(None,None)):
                            for samples in ([wrong],[baseline,wrong]):
                                with patch.object(gpu,"radio_map_snapshot",side_effect=samples):
                                    self.assertEqual(gpu.check_compute_boot(survey=True),77)
                    self.assertEqual(gpu.check_compute_boot(),77)
                    self.assertEqual(gpu.check_compute_boot(capacity=True),77)
                    self.assertIsNone(gpu.waiting([self.port],loaded,survey=True))
                    for field in ("OrchardVRAMMiB","OrchardAddressableMiB","OrchardCapacityState",
                                  "OrchardCopyMask","OrchardUnsharedMask"):
                        with patch.dict(node,{field:0}):
                            self.assertIsNone(gpu.waiting([self.port],inv,survey=True))
            cap = loaded.replace(gpu.MANUAL_UUID,gpu.CAPACITY_UUID)
            with patch.dict(node,OrchardAperturePolicy="capacity-v1",OrchardCapacityState="awaiting-memory"), \
                    patch.dict(result,{"--list-only":cap.encode()}):
                self.assertEqual(gpu.check_compute_boot(capacity=True),77)
                with patch.dict(snapshot,compute_trial="capacity-v1"):
                    self.assertEqual(gpu.check_compute_boot(capacity=True),0)
                    self.assertEqual(gpu.check_compute_boot(),77)
                    self.assertIsNone(gpu.waiting([self.port],loaded,capacity=True))
                    for field in ("OrchardVRAMMiB","OrchardAddressableMiB","OrchardCapacityState"):
                        with patch.dict(node,{field:0}):
                            self.assertIsNone(gpu.waiting([self.port],cap,capacity=True))
            for name in ("orchard,normal-station", "orchard,station-start", "orchard,native-wifi-trial",
                         "orchard,front-scene-trial", "OrchardCameraUserClient","OrchardFrontVideoClient"):
                marked.add(name)
                self.assertEqual(gpu.check_compute_boot(),77)
                marked.clear()
            for field in result:
                with patch.dict(result,{field:b"dart=0"}):
                    self.assertEqual(gpu.check_compute_boot(),77)
            route.return_value=False
            self.assertEqual(gpu.check_compute_boot(),77)

    def test_cached_gpu_csv(self):
        import orchard_setup
        self.dev.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x454d03)
        self.port.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x5724043)
        out = io.StringIO()
        with patch.object(gpu, "registry", return_value=[self.port]) as registry, \
                contextlib.redirect_stdout(out), patch.object(gpu, "run", side_effect=AssertionError):
            self.assertEqual(orchard_setup.main(["gpu", "--help-query-gpu"]), 0)
            self.assertIn("No NVML", out.getvalue())
            registry.assert_not_called()
            fields = ",".join(gpu.PCI_FIELDS)
            self.assertEqual(orchard_setup.main(["gpu", "--query-gpu="+fields, "--format=csv"]), 0)
            self.assertTrue(out.getvalue().endswith(
                fields+"\nNVIDIA GeForce GTX 1060,00000000:02:00.0,0x1C2010DE,0x00241414,3,4,3,4\n"))
            self.assertEqual(registry.call_count, 2)
            self.dev["IOPCIExpressLinkStatus"] = self.port["IOPCIExpressLinkStatus"] = 0x22
            self.assertEqual(gpu.query_pci("pcie.link.width.current,pcie.link.gen.max", "csv,noheader,nounits"), 0)
            self.assertTrue(out.getvalue().endswith("\n2,3\n"))
            for query, fmt in (("name", "xml"), ("", "csv"), ("pci.bus_id,", "csv"),
                               ("name,name", "csv"), ("pci.bus_id", "csv,noheader,noheader"),
                               ("temperature.gpu", "csv"), ("utilization.gpu", "csv"),
                               ("memory.total", "csv"), ("gpu_uuid", "csv"), ("name", None)):
                with self.assertRaises(ValueError):
                    gpu.query_pci(query, fmt)
            self.assertEqual(registry.call_count, 4)

    def test_cached_gpu_no_partial_rows(self):
        self.dev.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x454d03)
        self.port.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x5724043)
        for change in ({"IORegistryEntryID": 809}, {"IOPCIExpressLinkStatus": 0x42},
                       {"IOPCIExpressLinkCapabilities": 0x454c83}, {"IOPCIExpressLinkCapabilities": 0x22},
                       {"IOPCIExpressLinkCapabilities": False}, {"IOPCIExpressLinkStatus": 0x843},
                       {"IOPCIExpressLinkStatus": None}, {"subsystem-id": bytes(4)},
                       {"IORegistryEntryChildren": [{"IOObjectClass": "IOPCIDevice"}]}):
            out = io.StringIO()
            second = self.port | {"IORegistryEntryChildren": [self.dev | change]}
            with patch.object(gpu, "registry", side_effect=[[self.port], [second]]), \
                    contextlib.redirect_stdout(out), contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(gpu.query_pci("name", "csv"), 77)
                self.assertEqual(out.getvalue(), "")

    def test_cuda_excludes_marker_or_service_without_hiding_cached_identity(self):
        import cuda_pascal as cuda
        self.dev.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x454d03)
        self.port.update(IOPCIExpressLinkStatus=0x7043, IOPCIExpressLinkCapabilities=0x5724043)
        with patch.object(gpu, "registry", return_value=[self.port]), \
                patch.object(cuda.C, "CDLL", side_effect=AssertionError), \
                patch.object(cuda, "LIBRARIES", ()), patch.object(sys, "platform", "darwin"), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            self.assertEqual(cuda.main(["--preflight", "--cubin"]), 77)
            self.assertIn("Microsoft GP106 at 0000:02:00.0", out.getvalue())
            self.assertIn("no macOS CUDA driver", out.getvalue())
            self.assertIn("Orchard GPU trial", out.getvalue())
            self.dev["IORegistryEntryChildren"] = []
            self.assertIsNone(gpu.pci_snapshot(exclude_trials=True))
            del self.dev["orchard,gp106-aperture-trial"], self.dev["orchard,gp106-memory-trial"]
            self.assertEqual(cuda.cuda_target(gpu.pci_snapshot)[2], b"0000:02:00.0")
            for service in [self.probe, {"CFBundleIdentifier": "art.lazying.driver.OrchardGP106"}]:
                self.dev["IORegistryEntryChildren"] = [service]
                self.assertIsNotNone(gpu.pci_snapshot())
                self.assertIsNone(gpu.pci_snapshot(exclude_trials=True))

    def test_passive_link_and_memory_windows(self):
        self.assertEqual(gpu.link_status(0x3043), "8 GT/s x4")
        self.assertEqual(gpu.link_status(0x1011), "2.5 GT/s x1")
        for value in (True, None, b"\x43", -1, 0, 0x843, 0x83, 0x44, 0x10043):
            self.assertEqual(gpu.link_status(value), "not confirmed")
        def bar(tag, mib, high=0):
            return struct.pack("<5I", tag, 0, 0x12340000, high, mib << 20)
        a, b, c = bar(0x82020010, 16), bar(0xc3020014, 256), bar(0xc302001c, 32)
        valid = b + c + a + bar(0x81020024, 0) + bar(0x82020030, 1)
        expected = "16, 256, 32 MiB (matches prior boot; not VRAM)"
        self.assertEqual(gpu.memory_windows(valid), expected)
        self.assertIn("differs", gpu.memory_windows(bar(0x82020010, 8) + b + c))
        for value in (None, True, 8, b"", a + b, valid + a, valid[:-1], valid + bytes(60),
                      bar(0x82030010, 16) + b + c, bar(0x82020010, 15) + b + c, bar(0x82020010, 16, 1) + b + c):
            self.assertEqual(gpu.memory_windows(value), "not confirmed")
        self.dev.update({"revision-id": b"\xa1\0\0\0", "class-code": b"\0\2\3\0",
                         "IOPCIExpressLinkStatus": 0x1043, "assigned-addresses": valid})
        self.assertIs(gpu.recorded_gtx([self.port], b"0000:02:00.0"), self.dev)
        self.assertIsNone(gpu.recorded_gtx([self.port, self.port], b"0000:02:00.0"))
        self.assertIsNone(gpu.recorded_gtx([self.port], b"0000:03:00.0"))
        self.assertEqual(self.observe(args=b"dart=0", mapper=False), 77)
        self.assertIn(expected, self.output)
        self.assertIn("8 GT/s x4", self.output)
        self.assertNotIn("12340000", self.output)
        self.dev["subsystem-id"] = bytes(4)
        self.assertEqual(self.observe(args=b"dart=0", mapper=False), 77)
        self.assertNotIn(expected, self.output)

    def test_topology(self):
        table = header(BODY)
        self.assertTrue(gpu.recorded_dmar(table))
        for length in range(len(table)):
            self.assertFalse(gpu.recorded_dmar(table[:length]))
        for i in range(len(BODY)):
            changed = bytearray(BODY)
            changed[i] ^= 1
            self.assertFalse(gpu.recorded_dmar(header(changed)), i)
        table[9] ^= 1
        self.assertEqual(self.observe(table=table), 77)

    def test_mapper_is_not_qualification(self):
        self.assertEqual(self.observe(), 0)
        for name in ("class-code","revision-id"):
            expected=self.dev.pop(name)
            self.assertEqual(self.observe(),77)
            self.dev[name]=bytes(4)
            self.assertEqual(self.observe(),77)
            self.dev[name]=expected
        self.assertEqual(self.observe(),0)
        self.assertEqual(self.observe(args=b"secret dart=0 other"), 77)
        self.assertEqual(self.observe(args=b"dart=1"), 77)
        self.assertEqual(self.observe(mapper=False), 77)
        self.assertEqual(self.observe(table=None), 77)
        self.assertEqual(self.observe(extra=[self.port]), 77)
        self.probe["OrchardDecodeRestored"] = False
        self.assertEqual(self.observe(), 77)

    def test_only_own_child(self):
        self.probe["IORegistryEntryChildren"].append(self.memory)
        self.assertEqual(self.observe(), 77)
        self.probe["IORegistryEntryChildren"].clear()
        self.dev["IORegistryEntryChildren"].append(self.memory)
        self.assertEqual(self.observe(), 77)
        self.probe["IORegistryEntryChildren"].append(self.memory)
        self.dev["orchard,gp106-memory-trial"] = True
        self.assertEqual(self.observe(), 77)

    def test_manual_gate_is_not_the_legacy_tree(self):
        self.dev["orchard,gp106-manual-trial"] = b"\1"
        self.assertEqual(self.observe(), 77)
        del self.dev["orchard,gp106-aperture-trial"]
        self.assertEqual(self.observe(), 77)
        self.probe.update(self.memory, IOObjectClass="OrchardGP106Qualification")
        self.assertEqual(self.observe(), 77)
        self.probe["IORegistryEntryChildren"].clear()
        self.assertEqual(self.observe(), 77)
        self.probe.update(OrchardAperturePolicy="physical-v2", OrchardBAR0Check="physical-confirmed",
                          IORegistryEntryID=103,CFBundleIdentifier="art.lazying.driver."+gpu.MANUAL)
        context = self.manual_context("physical-v2",gpu.MANUAL_UUID)
        self.assertEqual(self.observe(),77)
        self.assertEqual(self.observe(**context), 0)
        for key, bad in (("OrchardAperturePolicy", "old"), ("OrchardBAR0Check", "unmap-failed"),
                         ("OrchardApertureState", "waiting-for-local-request"),
                         ("OrchardTrainingMemoryState", "waiting-for-local-request"),
                         ("OrchardTrainingMemoryStatus", False), ("OrchardBoot0", 0x136000a0),
                         ("OrchardDecodeRestored", 1), ("OrchardPCICommand", 2)):
            original = self.probe[key]
            self.probe[key] = bad
            with self.subTest(key=key):
                self.assertEqual(self.observe(**context), 77)
            self.probe[key] = original
        self.dev["IORegistryEntryChildren"].append(self.memory)
        self.assertEqual(self.observe(**context), 77)

    def manual_context(self,policy,uuid):
        epoch = gpu.gtx_generation([self.port],b"0000:02:00.0")
        return dict(loaded=f"art.lazying.driver.{gpu.MANUAL} (0.1.0) {uuid}".encode(),
                    login=dict(gtx_generation=epoch,compute_trial=policy))

    def test_capacity_requires_both_consistent_results_and_owner(self):
        del self.dev["orchard,gp106-aperture-trial"]
        self.dev["orchard,gp106-manual-trial"] = b"\1"
        self.probe.update(self.memory,IOObjectClass=gpu.MANUAL,IORegistryEntryChildren=[],
                          CFBundleIdentifier="art.lazying.driver."+gpu.MANUAL, IORegistryEntryID=103,
                          OrchardAperturePolicy="capacity-v1", OrchardBAR0Check="physical-confirmed",
                          OrchardCapacityState="size-confirmed-and-released", OrchardVRAMMiB=6144,
                          OrchardAddressableMiB=6144)
        context=self.manual_context("capacity-v1",gpu.CAPACITY_UUID)
        for value in (6144,5760):
            with patch.dict(self.probe,OrchardAddressableMiB=value):
                self.assertEqual(self.observe(**context),0)
                self.assertIn(f"{value} MiB addressable",self.output)
        for invalid in ({'login':None},self.manual_context("physical-v2",gpu.CAPACITY_UUID),
                        self.manual_context("capacity-v1",gpu.MANUAL_UUID)):
            self.assertEqual(self.observe(**(context|invalid)),77)
        for field,bad in (("OrchardCapacityState","awaiting-memory"),("OrchardAddressableMiB",True),
                          ("OrchardAddressableMiB",6144.0),("OrchardAddressableMiB",8192),
                          ("OrchardVRAMMiB",6144.0),("OrchardVRAMMiB",5760),
                          ("IORegistryEntryID",0),("OrchardTrainingMemoryStatus",1)):
            with self.subTest(field=field,value=bad), patch.dict(self.probe,{field:bad}):
                self.assertEqual(self.observe(**context),77)
                self.assertNotIn("qualification test is complete",self.output)
        for change in (dict(OrchardAddressableMiB=5760), dict(IORegistryEntryID=104),
                       dict(OrchardAperturePolicy="physical-v2"),dict(OrchardCapacityState=None)):
            other = self.dev | dict(IORegistryEntryChildren=[self.probe|change])
            last = self.port | dict(IORegistryEntryChildren=[other])
            self.assertEqual(self.observe(second=last,**context),77)
            self.assertNotIn("qualification test is complete",self.output)

    def test_inventory_requires_same_paired_evidence(self):
        del self.dev["orchard,gp106-aperture-trial"]
        self.dev["orchard,gp106-manual-trial"] = b"\1"
        self.probe.update(self.memory,IOObjectClass=gpu.MANUAL,IORegistryEntryChildren=[],
                          CFBundleIdentifier="art.lazying.driver."+gpu.MANUAL, IORegistryEntryID=103,
                          OrchardAperturePolicy="inventory-v1", OrchardBAR0Check="physical-confirmed")
        context=self.manual_context("inventory-v1",gpu.INVENTORY_UUID)
        for state in ("init-needed-and-released","unknown-table-and-released"):
            with patch.dict(self.probe,OrchardCapacityState=state):
                self.assertEqual(self.observe(**context),77)
                self.assertIn("Do not retry",self.output)
                for field in ("OrchardCopyMask","OrchardUnsharedMask","OrchardVRAMMiB","OrchardAddressableMiB"):
                    self.assertIsNone(gpu.verified_inventory(self.probe|{field:None}))
        self.probe.update(OrchardCapacityState="size-confirmed-and-released",OrchardVRAMMiB=6144,
                          OrchardAddressableMiB=5760,OrchardCopyMask=4,OrchardUnsharedMask=0)
        self.assertEqual(self.observe(**context),0)
        self.assertIn("Not queue ownership",self.output)
        self.assertEqual(self.observe(**self.manual_context("inventory-v1",gpu.CAPACITY_UUID)),77)
        for present in range(17):
            for alone in range(-1,17):
                node = self.probe|dict(OrchardCopyMask=present,OrchardUnsharedMask=alone)
                self.assertEqual(bool(gpu.verified_inventory(node)),
                                 0<present<16 and alone>=0 and present|alone==present)
        for field in ("OrchardCopyMask","OrchardUnsharedMask","OrchardVRAMMiB","OrchardAddressableMiB"):
            for bad in (None,False,True,4.0,0.0,6144.0,"4"):
                self.assertIsNone(gpu.verified_inventory(self.probe|{field:bad}))
        for change in (dict(OrchardAddressableMiB=6144),dict(OrchardUnsharedMask=4),dict(OrchardCopyMask=12)):
            other = self.dev | dict(IORegistryEntryChildren=[self.probe|change])
            last = self.port | dict(IORegistryEntryChildren=[other])
            self.assertEqual(self.observe(second=last,**context),77)
            self.assertNotIn("qualification test is complete",self.output)

    def test_inconsistent_or_failed_trial(self):
        for status in (False, None, 1, 0xdead):
            self.memory["OrchardTrainingMemoryStatus"] = status
            self.assertEqual(self.observe(), 77)
        self.memory["OrchardTrainingMemoryStatus"] = 0
        for state in [*gpu.FAILURES, "secret", None]:
            self.memory["OrchardTrainingMemoryState"] = state
            self.assertEqual(self.observe(), 77)
