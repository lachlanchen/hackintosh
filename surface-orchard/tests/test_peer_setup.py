from hashlib import sha256
import json
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from native_wifi_abi import peer_unsupported
import peer_setup as setup


class PeerSetupTests(unittest.TestCase):
    def test_exact_build_private_records(self):
        with TemporaryDirectory() as folder:
            tmp = Path(folder).resolve()
            sdk = tmp/"wcl/include/Airport/apple80211_ioctl.h"
            sdk.parent.mkdir(parents=True)
            names = ("election_metric", "election_rssi_thresholds", "af_tx_mode",
                     "min_rate", "sync_state", "sync_params")
            parts = [f"struct apple80211_awdl_{key} {{ int x; }} __attribute__((packed));\n".encode()
                     for key in names]
            keep = b"struct apple80211_awdl_other { int x; };\n"
            original = keep + b"".join(parts)
            sdk.write_bytes(original)
            with self.assertRaisesRegex(ValueError, "original"):
                setup.records(tmp, tmp)
            for part in parts:
                for bad in (original.replace(part, b""), original+part):
                    sdk.write_bytes(bad)
                    with patch.object(setup, "SDK_SHA256", sha256(bad).hexdigest()):
                        with self.assertRaisesRegex(ValueError, "duplicate"):
                            setup.records(tmp, tmp)
            sdk.write_bytes(original)
            with patch.object(setup, "SDK_SHA256", sha256(original).hexdigest()):
                option, overlay = setup.records(tmp, tmp)
                self.assertEqual(option, "-ivfsoverlay")
                meta = json.loads(overlay.read_text())
                self.assertIs(meta["use-external-names"], False)
                root, = meta["roots"]
                self.assertEqual(root["name"], str(sdk))
                contents = Path(root["external-contents"]).read_bytes()
                self.assertEqual(contents.strip(), keep+b'#include "PeerSetupRecords.h"')
                self.assertEqual(sdk.read_bytes(), original)
                with self.assertRaises(FileExistsError):
                    setup.records(tmp, tmp)
                sdk.replace(tmp/"original")
                sdk.symlink_to(tmp/"original")
                with self.assertRaisesRegex(ValueError, "original"):
                    setup.records(tmp, tmp)

    def test_protocol_generation_is_opt_in(self):
        keys = ("SYNC_ENABLED", "SYNC_PARAMS", "SYNC_STATE", "PRESENCE_MODE",
                "MASTER_CHANNEL", "SYNCHRONIZATION_CHANNEL_SEQUENCE")
        names = [act+"AWDL_"+key for key in keys for act in ("get", "set")]
        names.extend(("setAWDL_SYNC_FRAME_TEMPLATE", "setAWDL_OOB_REQUEST", "setAWDL_OOB_AUTO_REQUEST"))
        self.assertEqual(len(setup.HANDLERS), len(setup.ROUTES))
        names.extend(sorted(setup.HANDLERS))
        names.extend(f"getOP{i}" for i in range(63-len(names)))
        methods = [dict(name=n, kind="CXXMethodDecl", virtual=True, pure=True,
                        type={"qualType":"IOReturn (void *)"}) for n in names]
        ast = dict(kind="CXXRecordDecl", name="IO80211AWDLProtocol", completeDefinition=True, inner=methods)
        original, new = peer_unsupported(ast), peer_unsupported(ast, setup=True)
        for name in setup.HANDLERS:
            self.assertIn(name+"(", original)
            self.assertNotIn(name+"(", new)
            with patch.dict(methods[names.index(name)], name="getNEW"):
                with self.assertRaisesRegex(ValueError, "Missing AWDL"):
                    peer_unsupported(ast, setup=True)
        self.assertEqual(new.count("kIOReturnUnsupported"), 48-len(setup.HANDLERS))

    def test_changed_manager_is_refused_before_dispatch(self):
        data = bytearray(8)
        kernel = SimpleNamespace(symbols={"test": 0}, read=lambda start, n: data[start:start+n])
        with patch.object(setup, "ROUTES", ()), patch.object(
                setup, "METHODS", [("test", len(data), sha256(data).hexdigest())]):
            setup.verify(kernel)
            for i in range(len(data)):
                data[i] ^= 1
                with self.assertRaisesRegex(ValueError, "Unreviewed"):
                    setup.verify(kernel)
                data[i] ^= 1
            kernel.symbols.clear()
            with self.assertRaises(ValueError):
                setup.verify(kernel)
