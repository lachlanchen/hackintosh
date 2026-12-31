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
import stage_reply as reply
from check_airdrop import binding_complete
from stage_daily import fingerprint


class Flow(unittest.TestCase):
    def test_late_pairs_require_only_verified_station_delta_and_matching_desktop(self):
        wifi, gpu = flow.review.WIFI_BIN, flow.review.GPU_BIN
        stable = {str(i): "1"*64 for i in range(390)}
        for prior, latest in (("send", "near"), ("near", "wave"), ("wave", "carry"), ("carry", "signal"), ("signal", "retry"), ("retry", "pulse"), ("pulse", "receipt")):
            options = {latest: True}
            base = stable | {wifi: getattr(reply, prior.upper() + "_RADIO"), gpu: flow.POWER_LINES[1]}
            target = base | {wifi: getattr(reply, latest.upper() + "_RADIO")}
            with (self.subTest(profile=latest),
                  patch.object(flow.mesh, prior.upper() + "_TREE", fingerprint(base)),
                  patch.object(flow.mesh, latest.upper() + "_TREE", fingerprint(target)),
                  patch("stage_daily.DAILY_DEVICES", fingerprint(stable))):
                self.assertEqual(reply.project(base, target[wifi], **options), target)
                self.assertRaises(ValueError, reply.project, base, base[wifi], **options)
                for key in ("5", wifi, gpu):
                    self.assertRaises(ValueError, reply.project, base | {key: "0"*64}, target[wifi], **options)
            for other in ("burst", "send", "near", "wave", "carry", "signal", "retry", "pulse", "receipt"):
                if other != latest:
                    self.assertRaises(ValueError, reply.selection, **options, **{other: True})
                    self.assertRaises(ValueError, current.transition, **options, **{other: True})
            self.assertRaises(ValueError, current.transition, reply=True, **options)
            profile = latest + ".cfg"
            self.assertEqual(auto.POWER_PROFILES[profile], auto.LINES_UUID)
            peer_start.require_start(profile)
            with patch.object(reply, "helper", return_value="new") as read:
                self.assertEqual(peer_start.reader(Path("/invalid"), profile), "new")
                read.assert_called_once_with("request-peer", **options)
            with (patch.object(current.defaults, "agent", return_value=True),
                  patch.object(current.defaults, "existing", return_value=(None, b"menu")),
                  patch.object(current.defaults, prior.upper() + "_MENU", sha256(b"menu").hexdigest())):
                self.assertTrue(current.defaults.menu(**{prior: True}))
                self.assertFalse(current.defaults.menu(**options))

    def test_signal_requires_measured_follow_without_relaxing_carry_or_wave(self):
        for profile, overlap in (("receipt", True), ("pulse", True), ("retry", True), ("signal", True), ("carry", True), ("wave", False)):
            with self.subTest(profile=profile), patch.object(reply.wake, "verify") as verify:
                reply.verify(Path("candidate"), {}, **{profile: True})
                opts = verify.call_args.kwargs
                self.assertTrue(all(opts[key] for key in ("try_entry", "wave", "tx_receipt", "burst")))
                self.assertEqual(opts["overlap"], overlap)
                self.assertEqual(opts["follow"], profile in ("signal", "retry", "pulse", "receipt"))
                self.assertEqual(opts["repeat"], profile in ("retry", "pulse", "receipt"))
                self.assertEqual(opts["embedded"], profile in ("pulse", "receipt"))
                self.assertEqual(opts["receipt_turns"], profile == "receipt")
                self.assertEqual(opts["station_uuid"], auto.DESKTOP[profile+".cfg"])
                self.assertEqual(opts["gpu_uuid"], auto.LINES_UUID)

    def test_send_requires_burst_and_matched_clients(self):
        wifi, gpu = flow.review.WIFI_BIN, flow.review.GPU_BIN
        stable = {str(i): "1"*64 for i in range(390)}
        base = stable | {wifi: reply.BURST_RADIO, gpu: flow.POWER_LINES[1]}
        target = base | {wifi: reply.SEND_RADIO}
        with (patch.object(flow.mesh, "BURST_TREE", fingerprint(base)),
              patch.object(flow.mesh, "SEND_TREE", fingerprint(target)),
              patch("stage_daily.DAILY_DEVICES", fingerprint(stable))):
            self.assertEqual(reply.project(base, target[wifi], send=True), target)
            self.assertRaises(ValueError, reply.project, base, base[wifi], send=True)
            for key in ("5", wifi, gpu):
                self.assertRaises(ValueError, reply.project, base | {key:"0"*64}, target[wifi], send=True)
        self.assertRaises(ValueError, reply.selection, burst=True, send=True)
        self.assertRaises(ValueError, current.transition, reply=True, send=True)
        self.assertRaises(ValueError, current.transition, burst=True, send=True)
        self.assertEqual(auto.POWER_PROFILES["send.cfg"], auto.LINES_UUID)
        peer_start.require_start("send.cfg")
        with patch.object(reply, "helper", return_value="new") as read:
            self.assertEqual(peer_start.reader(Path("/invalid"), "send.cfg"), "new")
            read.assert_called_once_with("request-peer", send=True)
        with (patch.object(current.defaults, "agent", return_value=True),
              patch.object(current.defaults, "existing", return_value=(None, b"menu")),
              patch.object(current.defaults, "BURST_MENU", sha256(b"menu").hexdigest())):
            self.assertTrue(current.defaults.menu(burst=True))
            self.assertFalse(current.defaults.menu(send=True))

    def test_burst_requires_reply_and_its_own_clients(self):
        wifi, gpu = flow.review.WIFI_BIN, flow.review.GPU_BIN
        stable = {str(i): "1"*64 for i in range(390)}
        source = stable | {wifi: reply.RADIO, gpu: flow.POWER_LINES[1]}
        result = source | {wifi: reply.BURST_RADIO}
        with (patch.object(flow.mesh, "REPLY_TREE", fingerprint(source)),
              patch.object(flow.mesh, "BURST_TREE", fingerprint(result)),
              patch("stage_daily.DAILY_DEVICES", fingerprint(stable))):
            self.assertEqual(reply.project(source, result[wifi], burst=True), result)
            self.assertRaises(ValueError, reply.project, source, source[wifi], burst=True)
            self.assertRaises(ValueError, reply.project, source, result[wifi])
            for key in ("5", wifi, gpu):
                self.assertRaises(ValueError, reply.project, source | {key: "0"*64}, result[wifi], burst=True)
        self.assertEqual(auto.POWER_PROFILES["burst.cfg"], auto.LINES_UUID)
        self.assertRaises(ValueError, reply.helper, "../request-peer", burst=True)
        peer_start.require_start("burst.cfg")
        with patch.object(reply, "helper", return_value="new") as read:
            self.assertEqual(peer_start.reader(Path("/invalid"), "burst.cfg"), "new")
            read.assert_called_once_with("request-peer", burst=True)
        with (patch.object(current.defaults, "agent", return_value=True),
              patch.object(current.defaults, "existing", return_value=(None, b"menu")),
              patch.object(current.defaults, "REPLY_MENU", sha256(b"menu").hexdigest())):
            self.assertTrue(current.defaults.menu(reply=True))
            self.assertFalse(current.defaults.menu(burst=True))
        self.assertRaises(ValueError, current.transition, reply=True, burst=True)

    def test_reply_changes_only_the_station_and_requires_matching_clients(self):
        wifi, gpu = flow.review.WIFI_BIN, flow.review.GPU_BIN
        stable = {str(i): "1"*64 for i in range(390)}
        source = stable | {wifi: flow.RADIO, gpu: flow.POWER_LINES[1]}
        result = source | {wifi: reply.RADIO}
        with (patch.object(flow.mesh, "FLOW_TREE", fingerprint(source)),
              patch.object(flow.mesh, "REPLY_TREE", fingerprint(result)),
              patch("stage_daily.DAILY_DEVICES", fingerprint(stable))):
            self.assertEqual(reply.project(source, result[wifi]), result)
            self.assertRaises(ValueError, reply.project, source, source[wifi])
            for key in ("5", wifi, gpu):
                self.assertRaises(ValueError, reply.project, source | {key: "0"*64}, result[wifi])
        self.assertEqual(auto.POWER_PROFILES["reply.cfg"], auto.LINES_UUID)
        self.assertRaises(ValueError, reply.helper, "../request-peer")
        peer_start.require_start("reply.cfg")
        with (patch.object(flow, "helper", side_effect=AssertionError("old client")),
              patch.object(reply, "helper", return_value="new")):
            self.assertEqual(peer_start.reader(Path("/invalid"), "reply.cfg"), "new")
        with (patch.object(current.defaults, "agent", return_value=True),
              patch.object(current.defaults, "existing", return_value=(None, b"menu")),
              patch.object(current.defaults, "FLOW_MENU", sha256(b"menu").hexdigest())):
            self.assertTrue(current.defaults.menu(flow=True))
            self.assertFalse(current.defaults.menu(reply=True))

    def test_reply_needs_real_handoff_and_registration(self):
        scan = {"auto_" + name: True for name in (
            "reply", "late", "peer", "ready", "share", "wireless", "home36", "map", "policy", "passive")}
        scan["fusion_trial"] = "auto"
        node = dict(OrchardPeerStartHistory=11, OrchardPeerHandoff=1, OrchardPeerBindHistory=3)
        self.assertTrue(binding_complete(scan, node))
        for k in node:
            self.assertFalse(binding_complete(scan, {key: v for key, v in node.items() if key != k}))
            for v in (0, True, "1", 4):
                self.assertFalse(binding_complete(scan, node | {k: v}))
        self.assertFalse(binding_complete(scan | {"auto_flow": True}, node))
        del scan["auto_reply"]
        scan["auto_burst"] = True
        self.assertTrue(binding_complete(scan, node))
        self.assertFalse(binding_complete(scan | {"auto_reply": True}, node))
        for k in node:
            self.assertFalse(binding_complete(scan, {key: v for key, v in node.items() if key != k}))
            self.assertFalse(binding_complete(scan, node | {k: True}))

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
        self.install_failures(reply=False)

    def test_reply_rollback_preserves_flow(self):
        self.install_failures(reply=True)

    def test_burst_rollback_preserves_reply(self):
        self.install_failures(reply=False, burst=True)

    def test_receipt_rollback_preserves_pulse(self):
        self.install_failures(reply=False, receipt=True)

    def test_pulse_rollback_preserves_retry(self):
        self.install_failures(reply=False, pulse=True)

    def test_retry_rollback_preserves_signal(self):
        self.install_failures(reply=False, retry=True)

    def test_signal_rollback_preserves_carry(self):
        self.install_failures(reply=False, signal=True)

    def test_carry_rollback_preserves_wave(self):
        self.install_failures(reply=False, carry=True)

    def test_wave_rollback_preserves_near(self):
        self.install_failures(reply=False, wave=True)

    def test_near_rollback_preserves_send(self):
        self.install_failures(reply=False, near=True)

    def test_send_rollback_preserves_burst(self):
        self.install_failures(reply=False, send=True)

    def test_startup_rejects_split_releases(self):
        wake = current.wake
        releases = [wake.FLOW_PINS, wake.REPLY_PINS, wake.BURST_PINS, wake.SEND_PINS, wake.NEAR_PINS, wake.WAVE_PINS, wake.CARRY_PINS, wake.SIGNAL_PINS, wake.RETRY_PINS, wake.PULSE_PINS, wake.RECEIPT_PINS]
        for a in releases:
            for b in releases:
                if a is b:
                    continue
                actual = {current.power.HELPER: a[current.power], current.bt.HELPER: b[current.bt]}
                with (patch.object(wake.station, "installed"),
                      patch.object(wake, "digest", side_effect=actual.get),
                      patch.object(wake, "installed") as verify):
                    self.assertRaisesRegex(ValueError, "Mixed startup helpers", wake.ready)
                    verify.assert_not_called()

    def install_failures(self, *, reply, burst=False, send=False, near=False, wave=False, carry=False, signal=False, retry=False, pulse=False, receipt=False):
        jobs_name, old_menu, new_menu, before, after = (
            ("RECEIPT_JOBS", "PULSE_MENU", "RECEIPT_MENU", "PULSE_PIN", "RECEIPT_PIN") if receipt else
            ("PULSE_JOBS", "RETRY_MENU", "PULSE_MENU", "RETRY_PIN", "PULSE_PIN") if pulse else
            ("RETRY_JOBS", "SIGNAL_MENU", "RETRY_MENU", "SIGNAL_PIN", "RETRY_PIN") if retry else
            ("SIGNAL_JOBS", "CARRY_MENU", "SIGNAL_MENU", "CARRY_PIN", "SIGNAL_PIN") if signal else
            ("CARRY_JOBS", "WAVE_MENU", "CARRY_MENU", "WAVE_PIN", "CARRY_PIN") if carry else
            ("WAVE_JOBS", "NEAR_MENU", "WAVE_MENU", "NEAR_PIN", "WAVE_PIN") if wave else
            ("NEAR_JOBS", "SEND_MENU", "NEAR_MENU", "SEND_PIN", "NEAR_PIN") if near else
            ("SEND_JOBS", "BURST_MENU", "SEND_MENU", "BURST_PIN", "SEND_PIN") if send else
            ("BURST_JOBS", "REPLY_MENU", "BURST_MENU", "REPLY_PIN", "BURST_PIN") if burst else
            ("REPLY_JOBS", "FLOW_MENU", "REPLY_MENU", "FLOW_PIN", "REPLY_PIN") if reply else
            ("JOBS", "JOIN_MENU", "FLOW_MENU", "PIN", "FLOW_PIN"))
        previous = lambda job: getattr(job, before)
        target_pin = lambda job: getattr(job, after)
        power, bt = current.power, current.bt
        old, new = b"prior", b"next"
        oldpin, newpin = (sha256(b).hexdigest() for b in (old, new))
        for failure in ("wifi", "bt", "menu", "verify", "after", None):
            with self.subTest(failure=failure), tempfile.TemporaryDirectory() as tmp:
                folder = Path(tmp)
                first, second = folder/"power", folder/"bt"
                jobs = ((power, folder/"backup1"), (bt, folder/"backup2"))
                active, saved = folder/"active", folder/("OrchardWiFi.previous-" + oldpin[:16])
                active.write_bytes(old)
                saved.write_bytes(old)
                first.write_text(previous(power))
                second.write_text(previous(bt))
                for job, archive in jobs:
                    archive.write_text(previous(job))
                updated = folder/"menu"
                updated.write_bytes(new)

                def checkpoint(name):
                    if name == failure:
                        raise ValueError(name)

                def swap(source, prior, target_pin, *, target):
                    self.assertEqual(target.read_text(), prior)
                    target.write_text(target_pin)
                    if target_pin not in (previous(power), previous(bt)):
                        checkpoint("wifi" if target == first else "bt")

                def install(source, *, restart):
                    self.assertFalse(restart)
                    active.write_bytes(source.read_bytes())
                    if source == updated:
                        checkpoint("menu")

                guard = Mock(side_effect=[None, ValueError("after") if failure == "after" else None])
                with (patch.object(power, "HELPER", first), patch.object(bt, "HELPER", second),
                      patch.object(current, jobs_name, jobs), patch.object(power, "swap", side_effect=swap),
                      patch.object(current, "digest", side_effect=lambda p: p.read_text()),
                      patch.object(current, "menu_state", side_effect=lambda: (sha256(active.read_bytes()).hexdigest(), saved)),
                      patch.object(current.menu, "install", side_effect=install),
                      patch.object(current.menu, "verify", side_effect=lambda p: p.read_bytes()),
                      patch.object(current.defaults, old_menu, oldpin),
                      patch.object(current.defaults, new_menu, newpin),
                      patch.object(current, "ready", side_effect=lambda **kw: checkpoint("verify")),
                      patch.object(current.prior, "ready"), patch.object(current.station, "signed"),
                      patch.object(current.wake, "installed"), patch.object(power, "verify"),
                      patch.object(bt, "publish", side_effect=AssertionError("no live install"))):
                    args = ({power: first, bt: second}, updated, guard)
                    if failure:
                        self.assertRaisesRegex(ValueError, failure, current.replace, *args, reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
                    else:
                        current.replace(*args, reply=reply, burst=burst, send=send, near=near, wave=wave, carry=carry, signal=signal, retry=retry, pulse=pulse, receipt=receipt)
                    self.assertEqual(active.read_bytes(), old if failure else new)
                    for job, _ in jobs:
                        self.assertEqual(job.HELPER.read_text(), previous(job) if failure else target_pin(job))
