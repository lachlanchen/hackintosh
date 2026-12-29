"""Flow profile, isolated file transactions and observer selection. No actual installs."""
from hashlib import sha256
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import flow_startup as current
import gp106_board_copy as board
import independent_devices as auto
import peer_start
import stage_flow as flow
from stage_daily import fingerprint


class Flow(unittest.TestCase):
    def test_join_device_set_and_exact_new_binaries(self):
        wifi, gpu = flow.review.WIFI_BIN, flow.review.GPU_BIN
        stable = {str(i): "1"*64 for i in range(390)}
        source = stable | {wifi: flow.join.RADIO, gpu: flow.join.POWER_LIMITS[1]}
        result = stable | {wifi: flow.RADIO, gpu: flow.POWER_LINES[1]}
        with (patch.object(flow.mesh, "JOIN_TREE", fingerprint(source)),
              patch.object(flow.mesh, "FLOW_TREE", fingerprint(result)),
              patch("stage_daily.DAILY_DEVICES", fingerprint(stable))):
            self.assertEqual(flow.project(source, result[wifi], result[gpu]), result)
            for base, radio, power in ((source, source[wifi], result[gpu]), (source, result[wifi], source[gpu]),
                                       (source | {"7": "0"*64}, result[wifi], result[gpu])):
                self.assertRaises(ValueError, flow.project, base, radio, power)
        self.assertEqual(auto.POWER_PROFILES["flow.cfg"], auto.LINES_UUID)
        self.assertNotEqual(auto.LINES_UUID, auto.LIMITS_UUID)
        self.assertRaises(ValueError, flow.helper, "../request-peer")
        self.assertRaises(ValueError, peer_start.require_start, "join.cfg")
        peer_start.require_start("flow.cfg")
        with patch.object(flow, "helper", return_value="bound"):
            self.assertEqual(peer_start.reader(Path("/invalid"), "flow.cfg"), "bound")

    def test_power_helper_policy_cannot_mix(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve(strict=True)
            candidate = root/"build/gp106.123456/request-power"
            candidate.parent.mkdir(parents=True)
            candidate.write_bytes(b"offline")
            candidate.chmod(0o700)
            with (patch.object(board, "LINES_HELPER", sha256(b"offline").hexdigest()),
                  patch.object(board.ir.camera, "registry") as registry):
                registry.return_value = [{"OrchardLayoutPolicy": "state-v14"}]
                self.assertEqual(board.reader(root, power=True), candidate)
                registry.return_value = [{"OrchardLayoutPolicy": "state-v13"}]
                self.assertRaises(ValueError, board.reader, root, power=True)
                for mode in (dict(), dict(power=True, limits=True), dict(power=True, settle=True)):
                    self.assertRaises(ValueError, board.reader, root, lines=True, **mode)

    def test_restore_validates_entire_set_before_writes(self):
        old, power = Path("old-menu"), current.power
        with (patch.object(current, "menu_state", return_value=(current.defaults.FLOW_MENU, old)),
              patch.object(current.menu, "verify", return_value=b"menu"),
              patch.object(current.defaults, "JOIN_MENU", sha256(b"menu").hexdigest()),
              patch.object(current, "digest", return_value="must-verify"),
              patch.object(current.wake, "installed"), patch.object(current.station, "signed"),
              patch.object(power, "verify", side_effect=[None, ValueError("changed")]),
              patch.object(power, "swap") as swap, patch.object(current.menu, "install") as menu):
            self.assertRaisesRegex(ValueError, "changed", current.restore)
            swap.assert_not_called()
            menu.assert_not_called()

    def test_partial_install_rolls_back_jobs_and_menu(self):
        power, bt = current.power, current.bt
        old, new = b"prior", b"next"
        oldpin, newpin = (sha256(b).hexdigest() for b in (old, new))
        for failure in ("wifi", "bt", "menu", "verify", "after", None):
            with self.subTest(failure=failure), tempfile.TemporaryDirectory() as tmp:
                folder = Path(tmp)
                first, second = folder/"power", folder/"bt"
                jobs = ((power, folder/"backup1"), (bt, folder/"backup2"))
                active, saved = folder/"active", folder/"saved"
                active.write_bytes(old)
                saved.write_bytes(old)
                first.write_text(power.PIN)
                second.write_text(bt.PIN)
                for job, archive in jobs:
                    archive.write_text(job.PIN)
                updated = folder/"menu"
                updated.write_bytes(new)

                def checkpoint(name):
                    if name == failure:
                        raise ValueError(name)

                def swap(source, prior, target_pin, *, target):
                    self.assertEqual(target.read_text(), prior)
                    target.write_text(target_pin)
                    if target_pin not in (power.PIN, bt.PIN):
                        checkpoint("wifi" if target == first else "bt")

                def install(source, *, restart):
                    self.assertFalse(restart)
                    active.write_bytes(source.read_bytes())
                    if source == updated:
                        checkpoint("menu")

                guard = Mock(side_effect=[None, ValueError("after") if failure == "after" else None])
                with (patch.object(power, "HELPER", first), patch.object(bt, "HELPER", second),
                      patch.object(current, "JOBS", jobs), patch.object(power, "swap", side_effect=swap),
                      patch.object(current, "digest", side_effect=lambda p: p.read_text()),
                      patch.object(current, "menu_state", side_effect=lambda: (sha256(active.read_bytes()).hexdigest(), saved)),
                      patch.object(current.menu, "install", side_effect=install),
                      patch.object(current.menu, "verify", side_effect=lambda p: p.read_bytes()),
                      patch.object(current.defaults, "JOIN_MENU", oldpin),
                      patch.object(current.defaults, "FLOW_MENU", newpin),
                      patch.object(current, "ready", side_effect=lambda: checkpoint("verify")),
                      patch.object(current.prior, "ready"), patch.object(current.station, "signed"),
                      patch.object(current.wake, "installed"), patch.object(power, "verify"),
                      patch.object(bt, "publish", side_effect=AssertionError("no live install"))):
                    args = ({power: first, bt: second}, updated, guard)
                    if failure:
                        self.assertRaisesRegex(ValueError, failure, current.replace, *args)
                    else:
                        current.replace(*args)
                    self.assertEqual(active.read_bytes(), old if failure else new)
                    for job, _ in jobs:
                        self.assertEqual(job.HELPER.read_text(), job.PIN if failure else job.FLOW_PIN)
