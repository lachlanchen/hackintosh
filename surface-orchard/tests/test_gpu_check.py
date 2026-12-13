import contextlib
import io
from pathlib import Path
import struct
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import check_gpu as gpu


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
    def setUp(self):
        self.memory = {"IOObjectClass": "OrchardGP106MemoryTrial",
                       "OrchardTrainingMemoryState": gpu.SUCCESS, "OrchardTrainingMemoryStatus": 0}
        self.probe = dict(IOObjectClass="OrchardGP106Aperture", OrchardApertureState="GP106-identified",
                          OrchardPCICommand=0, OrchardPCIDState=0, OrchardBoot0=0x136000a1,
                          OrchardDecodeEnableIssued=True, OrchardDecodeRestored=True,
                          IORegistryEntryChildren=[self.memory])
        self.dev = {"IOObjectClass": "IOPCIDevice", "pcidebug": "2:0:0",
                    "orchard,gp106-aperture-trial": b"\1", "orchard,gp106-memory-trial": b"\1",
                    "IORegistryEntryChildren": [self.probe]}
        for k, v in (("vendor-id", 0x10de), ("device-id", 0x1c20), ("subsystem-vendor-id", 0x1414),
                     ("subsystem-id", 0x24), ("revision-id", 0xa1), ("class-code", 0x030200)):
            self.dev[k] = v.to_bytes(4, "little")
        self.port = {"IOObjectClass": "IOPCIDevice", "IORegistryEntryName": "RP05",
                     "vendor-id": b"\x86\x80\0\0", "pcidebug": "0:28:4",
                     "IORegistryEntryChildren": [self.dev]}

    def observe(self, *, args=b"", mapper=True, table=header(BODY), extra=()):
        def reader(cmd, *params):
            if cmd == "/usr/sbin/sysctl" and params == ("-n", "kern.bootargs"):
                return args
            self.assertEqual((cmd, *params), (str(gpu.READER), "--dmar-stdout"))
            if table is None:
                raise FileNotFoundError
            return table
        data = {("-n", "RP05"): [self.port, *extra], ("-c", "IOMapper", 1): [{}] if mapper else []}
        with patch.object(gpu, "registry", side_effect=lambda *key: data[key]), \
                patch.object(gpu, "run", side_effect=reader), contextlib.redirect_stdout(io.StringIO()) as out:
            result = gpu.observe()
        self.assertNotIn("secret", out.getvalue())
        self.output = out.getvalue()
        return result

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
        self.assertEqual(self.observe(), 0)
        for key, bad in (("OrchardApertureState", "waiting-for-local-request"),
                         ("OrchardTrainingMemoryState", "waiting-for-local-request"),
                         ("OrchardTrainingMemoryStatus", False), ("OrchardBoot0", 0x136000a0),
                         ("OrchardDecodeRestored", 1), ("OrchardPCICommand", 2)):
            original = self.probe[key]
            self.probe[key] = bad
            with self.subTest(key=key):
                self.assertEqual(self.observe(), 77)
            self.probe[key] = original
        self.dev["IORegistryEntryChildren"].append(self.memory)
        self.assertEqual(self.observe(), 77)

    def test_inconsistent_or_failed_trial(self):
        for status in (False, None, 1, 0xdead):
            self.memory["OrchardTrainingMemoryStatus"] = status
            self.assertEqual(self.observe(), 77)
        self.memory["OrchardTrainingMemoryStatus"] = 0
        for state in [*gpu.FAILURES, "secret", None]:
            self.memory["OrchardTrainingMemoryState"] = state
            self.assertEqual(self.observe(), 77)
