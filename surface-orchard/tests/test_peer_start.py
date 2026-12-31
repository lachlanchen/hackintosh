"""Attended desktop gates. No radio, camera, GTX or privileged calls."""
from contextlib import nullcontext
from hashlib import sha256
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import Mock, call, patch

import gp106_board_copy as board
import peer_start as request
from peer_start import auto, ir, state


class RequestRecord(unittest.TestCase):
    def test_preflight_keeps_last_check_separate_from_submission(self):
        with tempfile.TemporaryDirectory() as tmp:
            parent = Path(tmp).resolve()
            with request.preflight(parent) as (directory, mark):
                self.assertEqual(directory.parent, parent)
                mark("observer")
                mark("recovery")
                self.assertRaisesRegex(ValueError, "step", mark, "client")
            path = directory / "preflight"
            self.assertEqual(path.read_bytes(), b"observer\nrecovery\n")
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertFalse((directory / "progress").exists())
            with request.preflight(parent) as (other, mark):
                original = other / "preflight"
                mark("observer")
                original.unlink()
                original.symlink_to(path)
                self.assertRaisesRegex(ValueError, "Changed", mark, "recovery")
            self.assertEqual(path.read_bytes(), b"observer\nrecovery\n")

    @unittest.skipUnless(sys.platform == "darwin" and request.os.getuid(), "non-root macOS file checks")
    def test_record_fd_has_private_file_identity(self):
        src = Path(__file__).resolve().with_name("peer_request_record.c")
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp)/"record"
            for flags in ([], ["-DORCHARD_PEER_RELAY"],
                          ["-DORCHARD_PEER_RELAY", "-DORCHARD_PEER_DURABLE"]):
                subprocess.run(["/usr/bin/xcrun", "clang", "-Wall", "-Wextra", "-Werror", *flags, src, "-o", binary],
                               cwd=tmp, check=True, timeout=40)
                subprocess.run([binary], cwd=tmp, check=True, timeout=5)

    def test_record_evidence_is_ordered_and_bounded(self):
        base = b"prompt\nconfirmed\nsubmitting\n"
        self.assertEqual(request.read_progress(b"prompt\n"), "prompt")
        self.assertEqual(request.read_progress(base), "submitting")
        self.assertEqual(request.read_progress(base+b"declined\n"), "declined")
        pending = base+b"accepted\n"
        for steps in (b"paired\n", b"attached\npaired\n", b"prepared\nattached\npublished\npaired\n"):
            self.assertEqual(request.read_progress(pending+steps), "paired")
            self.assertRaisesRegex(ValueError, "binding", request.read_progress, pending+steps, relay=True)
        expanded = pending+b"published\nregistered\naddressed\nbound\n"
        self.assertEqual(request.read_progress(expanded), "bound")
        self.assertEqual(request.read_progress(expanded+b"paired\n"), "paired")
        self.assertEqual(request.read_progress(pending+b"bound\npaired\n", relay=True), "paired")
        self.assertEqual(request.read_progress(expanded+b"paired\n", relay=True), "paired")
        self.assertEqual(request.read_progress(expanded+b"unconfirmed\n", relay=True), "unconfirmed")
        self.assertRaisesRegex(ValueError, "binding", request.read_progress, pending+b"addressed\npaired\n", relay=True)
        for bad in (expanded+b"registered\n", pending+b"bound\nbound\n", pending+b"registered\npublished\n"):
            self.assertRaises(ValueError, request.read_progress, bad)
        self.assertEqual(request.read_progress(pending+b"prepared\nunconfirmed\n"), "unconfirmed")
        for bad in (b"", b"paired\n", base+b"paired\n", base+b"declined\naccepted\n", pending+b"paired",
                    pending+b"paired\nunconfirmed\n", pending+b"prepared\nprepared\n",
                    pending+b"attached\nprepared\n", pending+b"anything\n", b"a"*256+b"\n"):
            self.assertRaises(ValueError, request.read_progress, bad)

    def test_recorded_request_needs_exact_success_and_original_private_file(self):
        def record(cmd, *, stdout, timeout):
            self.assertEqual(cmd, [*request.ADMIN, "helper", "--start-recorded"])
            self.assertEqual(timeout, 80)
            self.assertEqual(request.os.fstat(stdout.fileno()).st_mode & 0o777, 0o600)
            stdout.write(b"prompt\nconfirmed\nsubmitting\naccepted\n"+step)
            return subprocess.CompletedProcess(cmd, rc)

        with tempfile.TemporaryDirectory() as tmp, patch.object(request.subprocess, "run", side_effect=record) as invoke:
            parent = Path(tmp).resolve()
            for step,rc,expected in ((b"bound\npaired\n",0,0),(b"bound\npaired\n",77,77),(b"prepared\n",0,77)):
                with request.preflight(parent) as (directory, mark):
                    folder = mark("observer")
                self.assertEqual(request.recorded_start(directory, "helper", folder=folder), expected)
            step,rc = b"paired\n",0
            with request.preflight(parent) as (directory, mark):
                folder = mark("observer")
            self.assertRaisesRegex(ValueError, "binding", request.recorded_start, directory, "helper", folder=folder)
            self.assertEqual(invoke.call_count, 4)
            self.assertEqual(len(list(parent.glob("station-*/progress"))), 4)
            parent.chmod(0o755)
            self.assertRaises(ValueError, request.recorded_start, parent, "helper", folder=folder)
            self.assertEqual(invoke.call_count, 4)

    def test_replacement_before_dispatch_must_not_reach_helper(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(request.subprocess, "run") as invoke:
            parent = Path(tmp).resolve()
            with request.preflight(parent) as (directory, mark):
                folder = mark("observer")
                directory.rename(parent/"moved")
                directory.mkdir(mode=0o700)
                self.assertRaisesRegex(ValueError, "directory", request.recorded_start,
                                       directory, "client", folder=folder)
            self.assertFalse((directory/"progress").exists())
            invoke.assert_not_called()

    def test_cancel_before_submission_is_not_a_driver_failure(self):
        def client(cmd, *, stdout, timeout):
            stdout.write(row)
            return subprocess.CompletedProcess(cmd, 77)

        with tempfile.TemporaryDirectory() as tmp, patch.object(request.subprocess, "run", side_effect=client):
            for row in (b"prompt\n", b"prompt\nconfirmed\n", b"prompt\nconfirmed\nsubmitting\n"):
                with request.preflight(Path(tmp).resolve()) as (directory, mark):
                    folder = mark("observer")
                if row.endswith(b"submitting\n"):
                    self.assertEqual(request.recorded_start(directory, "client", folder=folder), 77)
                else:
                    self.assertRaisesRegex(ValueError, "before submission",
                                           request.recorded_start, directory, "client", folder=folder)


class Desktop(unittest.TestCase):
    def setUp(self):
        self.live = dict(boot_session="current", macos_build="24G720", marvell_build="native-independent",
                         marvell_interface_published=True, fusion_trial="auto", fusion_station=12,
                         fusion_roles=True, fusion_dock=True, fusion_initial_roles=2, fusion_role_result=1,
                         fusion_peer=True, auto_radio="initializing", auto_late=True, auto_peer=True,
                         auto_share=True, auto_ready=True, auto_wireless=True, auto_passive=True,
                         auto_home36=True, auto_map=True, auto_policy=True)
        self.card = dict(IORegistryEntryID=12, IOObjectClass="MarvellW8897Controller", CFBundleIdentifier=state.WIFI,
                         OrchardBootPolicy="independent-ac-v1", OrchardBootStage="initializing",
                         IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1", IOLinkStatus=3,
                         OrchardInitialRoles=2, OrchardStationRoleResult=1, OrchardPeerFirmwareBit15=2,
                         IOPCIPrimaryMatch="0x2b3811ab", OrchardNativePort=True, OrchardNativeController=True,
                         IORegistryEntryChildren=[
                             dict(IOObjectClass="OrchardInfra", IORegistryEntryID=13, IOInterfaceName="en5"),
                             {"IOObjectClass":"OrchardPort", "IORegistryEntryID":14,
                              "BSD Name":"en5", "OrchardStationReady":True}])
        self.radio = f"{state.WIFI} (1.0.0) {auto.RUN_UUID}\n".encode()
        self.gpu = f"{state.GPU} (0.1.0) {auto.CAPTURE_UUID}\n".encode()
        self.session = ("current", 4, state.IDLE)

    def test_station_without_gtx_uses_the_live_link(self):
        with (patch.object(request.air, "report", return_value=self.live),
              patch.object(ir, "snapshot", return_value=self.session) as status,
              patch.object(ir.camera, "run", return_value=self.radio) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card]) as registry):
            self.assertEqual(request.current()[1][0], "en5")
            status.return_value = ("current", 4, ir.DONE)
            self.assertEqual(request.current()[2], status.return_value)
            for bad in (None, ("old", 4, state.IDLE), ("current", 4, state.ARMED)):
                status.return_value = bad
                self.assertRaises(ValueError, request.current)
            status.return_value = self.session
            for row in (b"", self.radio*2, self.radio.replace(auto.RUN_UUID.encode(), auto.PEER_UUID.encode())):
                drivers.return_value = row
                self.assertRaises(ValueError, request.current)
            drivers.return_value = self.radio
            for key in ("IOLinkStatus", "OrchardPeerStartHistory", "OrchardPeerCreateHistory",
                        "OrchardPeerSetupHistory", "OrchardPeerPolicyHistory", "OrchardPeerBindHistory",
                        "OrchardPeerHandoff", "OrchardPeerFirmwareBit15", "IORegistryEntryID"):
                with self.subTest(key=key):
                    registry.return_value = [self.card | {key: 0}]
                    self.assertRaises(ValueError, request.current)

    def test_visit_requires_matching_loaded_station_and_profile(self):
        live = self.live | {"auto_visit": True, "auto_gtx_loaded": True, "auto_camera": 4}
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.VISIT_UUID.encode())
        with (patch.object(request.air, "report", return_value=live),
              patch.object(board, "login_snapshot", return_value=live), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=radio+self.gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(request.current()[3], "visit.cfg")
            self.assertEqual(board.check_live(), (live, "visit.cfg"))
            drivers.return_value = radio
            self.assertEqual(request.current()[3], "visit.cfg")
            self.assertRaises(ValueError, board.check_live)
            for loaded in (self.radio, self.radio+radio):
                drivers.return_value = loaded+self.gpu
                self.assertRaises(ValueError, request.current)
                self.assertRaises(ValueError, board.check_live)
            drivers.return_value = radio+self.gpu
            del live["auto_visit"]
            self.assertRaises(ValueError, request.current)
            self.assertRaises(ValueError, board.check_live)

    def test_steady_loaded_markers_must_agree_for_each_request(self):
        login = dict(self.live, auto_steady=True, auto_gtx_loaded=True, auto_camera=4)
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.STEADY_UUID.encode())
        with (patch.object(request.air, "report", return_value=login),
              patch.object(board, "login_snapshot", return_value=login), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=radio+self.gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(request.current()[3], "steady.cfg")
            self.assertEqual(board.check_live(), (login, "steady.cfg"))
            drivers.return_value = radio
            self.assertEqual(request.current()[3], "steady.cfg")
            self.assertRaises(ValueError, board.check_live)
            for stale in (self.radio, self.radio+radio):
                drivers.return_value = stale+self.gpu
                self.assertRaises(ValueError, request.current)
                self.assertRaises(ValueError, board.check_live)
            drivers.return_value = radio+self.gpu
            login["auto_visit"] = True
            self.assertRaises(ValueError, request.current)
            self.assertRaises(ValueError, board.check_live)

    def test_relay_status_is_independent_and_never_selects_rom_capture(self):
        login = dict(self.live, auto_relay=True, auto_gtx_loaded=True, auto_camera=4)
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.RELAY_UUID.encode())
        gpu = self.gpu.replace(auto.CAPTURE_UUID.encode(), auto.POWER_UUID.encode())
        with (patch.object(request.air, "report", return_value=login),
              patch.object(board, "login_snapshot", return_value=login), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session) as status,
              patch.object(ir.camera, "run", return_value=radio+gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(request.current()[3], "relay.cfg")
            self.assertEqual(board.check_live(power=True), (login, "relay.cfg"))
            self.assertRaises(ValueError, board.check_live)
            status.return_value = ("current", 4, ir.CANCELLED)
            self.assertEqual(board.check_live(power=True), (login, "relay.cfg"))
            for row in (("old", 4, ir.CANCELLED), ("current", 5, ir.DONE), ("current", 4, state.ARMED)):
                status.return_value = row
                self.assertRaises(ValueError, board.check_live, power=True)
            status.return_value = self.session
            for stale in (radio, radio+self.gpu, self.radio+gpu, radio+gpu+gpu, radio+self.radio+gpu):
                drivers.return_value = stale
                self.assertRaises(ValueError, board.check_live, power=True)
                self.assertRaises(ValueError, board.check_live)
            drivers.return_value = radio
            self.assertEqual(request.current()[3], "relay.cfg")

    def test_mesh_requires_exact_gpu_but_peer_does_not(self):
        login = dict(self.live, auto_mesh=True, auto_gtx_loaded=True, auto_camera=4)
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.MESH_UUID.encode())
        gpu = self.gpu.replace(auto.CAPTURE_UUID.encode(), auto.FENCED_UUID.encode())
        with (patch.object(request.air, "report", return_value=login),
              patch.object(board, "login_snapshot", return_value=login), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=radio+gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(board.check_live(power=True), (login, "mesh.cfg"))
            self.assertRaises(ValueError, board.check_live)
            for stale in (radio, radio+self.gpu, radio+gpu.replace(auto.FENCED_UUID.encode(), auto.POWER_UUID.encode())):
                drivers.return_value = stale
                self.assertRaises(ValueError, board.check_live, power=True)
                self.assertRaises(ValueError, board.check_live)
                self.assertEqual(request.current()[3], "mesh.cfg")
            login["auto_relay"] = True
            self.assertRaises(ValueError, request.current)

    def test_start_requires_its_own_peer_and_fenced_status_build(self):
        live = dict(self.live, auto_start=True, auto_gtx_loaded=True, auto_camera=4)
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.START_UUID.encode())
        gpu = self.gpu.replace(auto.CAPTURE_UUID.encode(), auto.FENCED_UUID.encode())
        with (patch.object(request.air, "report", return_value=live),
              patch.object(board, "login_snapshot", return_value=live), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=radio+gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(request.current()[3], "start.cfg")
            self.assertEqual(board.check_live(power=True), (live, "start.cfg"))
            self.assertRaises(ValueError, board.check_live)
            drivers.return_value = radio
            self.assertEqual(request.current()[3], "start.cfg")
            self.assertRaises(ValueError, board.check_live, power=True)
            drivers.return_value = radio.replace(auto.START_UUID.encode(), auto.MESH_UUID.encode()) + gpu
            self.assertRaises(ValueError, request.current)
            self.assertRaises(ValueError, board.check_live, power=True)

    def test_start_cannot_mix_a_mesh_client_and_new_dialog(self):
        with (patch("stage_start.helper", side_effect=lambda name: "new-" + name),
              patch("stage_mesh.helper", side_effect=lambda name: "old-" + name),
              patch.object(request.subprocess, "run") as run):
            self.assertEqual(request.reader(None, "start.cfg"), "new-request-peer")
            self.assertRaises(ValueError, request.prompt_helper, "old-request-peer", local=True,
                              profile="start.cfg")
            run.assert_not_called()

    def test_cancelled_ir_only_releases_matching_steady_peer_not_gtx(self):
        live = dict(self.live, auto_steady=True, auto_gtx_loaded=True, auto_camera=4)
        radio = self.radio.replace(auto.RUN_UUID.encode(), auto.STEADY_UUID.encode())
        closed = ("current", 4, ir.CANCELLED)
        with (patch.object(request.air, "report", return_value=live),
              patch.object(board, "login_snapshot", return_value=live), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=closed) as status,
              patch.object(ir.camera, "run", return_value=radio+self.gpu) as drivers,
              patch.object(ir.camera, "registry", return_value=[self.card])):
            self.assertEqual(request.current()[2], closed)
            self.assertRaises(ValueError, board.check_live)
            for row in (("old", 4, ir.CANCELLED), ("current", 9, ir.CANCELLED),
                        ("current", 4, state.ARMED), ("current", 4, ir.TESTED)):
                status.return_value = row
                self.assertRaises(ValueError, request.current)
            status.return_value = closed
            del live["auto_steady"]
            drivers.return_value = self.radio
            self.assertRaises(ValueError, request.current)

    def test_board_never_mixes_peer_and_run(self):
        login = self.live | {"auto_gtx_loaded": True, "auto_camera": 4}
        with (patch.object(board, "login_snapshot", return_value=login), patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=self.radio+self.gpu) as drivers):
            self.assertEqual(board.check_live(), (login, "run.cfg"))
            drivers.return_value = self.radio
            self.assertRaises(ValueError, board.check_live)
            drivers.return_value = self.radio.replace(auto.RUN_UUID.encode(), auto.PEER_UUID.encode()) + self.gpu
            self.assertRaises(ValueError, board.check_live)
            del login["auto_late"]
            self.assertEqual(board.check_live(), (login, "peer.cfg"))
            drivers.return_value = self.radio+self.gpu
            self.assertRaises(ValueError, board.check_live)

    def test_board_before_station_roles_still_requires_run_and_the_same_camera(self):
        login = dict(boot_session="current", fusion_trial="auto", marvell_build="native-independent",
                     auto_camera=4, auto_passive=True, auto_gtx_loaded=True, auto_radio="waiting")
        with (patch.object(board, "login_snapshot", return_value=login) as record, patch.object(ir, "attend"),
              patch.object(ir, "snapshot", return_value=self.session),
              patch.object(ir.camera, "run", return_value=self.radio + self.gpu) as drivers):
            for phase in ("waiting", "initializing", "unconfirmed"):
                login["auto_radio"] = phase
                self.assertEqual(board.check_live(), (login, "run.cfg"))
            for bad in (dict(auto_camera=5), dict(auto_camera=True), dict(auto_passive=False),
                        dict(auto_gtx_loaded=False), dict(auto_late=False), dict(auto_peer=True),
                        dict(auto_radio="startup-blocked"), dict(fusion_station=12), dict(boot_session="old")):
                record.return_value = login | bad
                self.assertRaises(ValueError, board.check_live)
            record.return_value = login
            drivers.return_value = self.radio.replace(auto.RUN_UUID.encode(), auto.PEER_UUID.encode()) + self.gpu
            self.assertRaises(ValueError, board.check_live)

    def test_observation_is_unprivileged_and_read_only(self):
        with (patch.object(request, "reader", return_value="helper"),
              patch.object(request, "current", return_value=("boot", "link", "camera", "run.cfg")),
              patch.object(request.subprocess, "run", return_value=subprocess.CompletedProcess([], 77)) as run):
            self.assertEqual(request.run(), 77)
            self.assertRaises(ValueError, request.run, start=True)
            self.assertRaises(ValueError, request.run, finder=True)
            run.assert_called_once_with(["helper"], timeout=12)

    def test_desktop_binding_is_specific_to_the_running_profile(self):
        check = request.air.binding_complete
        relay = dict(self.live, auto_relay=True)
        legacy = dict(OrchardPeerStartHistory=11)
        bound = dict(legacy, OrchardPeerBindHistory=3)
        self.assertTrue(check(relay, bound))
        self.assertTrue(check(dict(self.live, auto_mesh=True), bound))
        self.assertTrue(check(dict(self.live, auto_start=True), bound))
        self.assertFalse(check(dict(self.live, auto_start=True), legacy))
        self.assertFalse(check(dict(self.live, auto_start=True, auto_mesh=True), bound))
        self.assertFalse(check(dict(self.live, auto_mesh=True), legacy))
        self.assertFalse(check(dict(relay, auto_mesh=True), bound))
        self.assertTrue(check(self.live, legacy))
        self.assertFalse(check(relay, legacy))
        self.assertFalse(check(self.live, bound))
        self.assertFalse(check(dict(relay, auto_visit=True), bound))
        self.assertFalse(check(dict(relay, fusion_trial="manual"), bound))
        self.assertFalse(check({}, bound))
        for key, sample in (("OrchardPeerStartHistory", 11), ("OrchardPeerBindHistory", 3)):
            for bad in (None, "3", sample - 1, sample + 1, float(sample), True):
                self.assertFalse(check(relay, bound | {key: bad}))

    def test_postflight_needs_matching_claim_pair_roles_and_link(self):
        air = request.air
        initial = air.peer_boot(self.live, [self.card]), air.linked_port([self.card]), self.session, "run.cfg"
        def sample(port=18, history=0x103, **changes):
            if history == 0x103:
                changes.setdefault("OrchardPeerDiscovery", 0x11800603)
            children = self.card["IORegistryEntryChildren"] + [
                {"IOObjectClass":"OrchardPeerPort", "IORegistryEntryID":port,
                 "BSD Name":"awdl0", "HiddenInterface":True},
                dict(IOObjectClass="OrchardPeerInterface", IORegistryEntryID=19,
                     IOInterfaceName="awdl0", IOInterfaceNamePrefix="awdl", IOInterfaceUnit=0)]
            return [self.card | dict(IORegistryEntryChildren=children, OrchardPeerCreateHistory=history,
                                     OrchardPeerStartHistory=11) | changes]

        with (patch.object(air, "report", return_value=self.live) as live,
              patch.object(ir.camera, "registry") as registry,
              patch.object(air, "bsd_role", side_effect=lambda name: {"en5":3, "awdl0":4}[name]) as role,
              patch.object(air, "bsd_medium", return_value=(128,128,3)) as medium,
              patch.object(request.time, "sleep"), patch.object(request.time, "monotonic", return_value=1) as clock):
            registry.side_effect = [sample(history=1), sample(), sample()]
            self.assertEqual(request.postflight(initial), 0)
            self.assertEqual(registry.call_count, 3)
            registry.side_effect = [sample(), sample()]
            clock.side_effect = [1, 1, 11]
            self.assertEqual(request.postflight(initial), 77)
            clock.side_effect = None
            with (patch.object(ir, "attend"), patch.object(ir, "snapshot", return_value=self.session) as camera,
                  patch.object(air, "bluetooth_identity", return_value=21) as bt,
                  patch.object(request.subprocess, "run") as launch):
                # A delayed Apple request can follow the first offer. Two
                # post-opening observations must still attest to the same pair.
                offered = sample(history=1)
                registry.side_effect = [offered, offered, offered, sample(), sample()]
                self.assertEqual(request.postflight(initial, finder_bt=21), 0)
                launch.assert_called_once_with(["/usr/bin/open", str(request.FINDER)], check=True, timeout=5)
                launch.reset_mock()
                # A slow initial offer and Finder launch must not steal
                # the post-launch budget or reuse the pre-launch evidence.
                for end, expected in ((22.9, 0), (23, 77), (12, 77)):
                    registry.side_effect = [offered, offered, offered, sample(), sample()]
                    clock.side_effect = [0, 8, 9, 9.5, 13, 14, end, end]
                    self.assertEqual(request.postflight(initial, finder_bt=21), expected)
                    launch.assert_called_once()
                    launch.reset_mock()
                clock.side_effect = None
                registry.side_effect = [offered, offered, offered, sample(), sample()]
                bt.side_effect = [21, 22]
                self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                launch.assert_called_once()
                launch.reset_mock()
                bt.side_effect = None
                relay = (*initial[:3], "relay.cfg")
                live.return_value = dict(self.live, auto_relay=True)
                offer = sample(history=1, OrchardPeerBindHistory=3)
                claimed = sample(OrchardPeerBindHistory=3)
                for lost in (offered, sample(history=1, OrchardPeerBindHistory=2),
                             sample(history=3, OrchardPeerBindHistory=3)):
                    registry.side_effect = [offer, offer, lost]
                    self.assertRaises(ValueError, request.postflight, relay, finder_bt=21)
                    launch.assert_not_called()
                registry.side_effect = [offer, offer, offer, claimed, claimed]
                self.assertEqual(request.postflight(relay, finder_bt=21), 0)
                launch.assert_called_once()
                launch.reset_mock()
                live.return_value = self.live
                for word in (None, 0x11800703, 0x11200503, 0x11100603):
                    pending = sample(OrchardPeerDiscovery=word)
                    if word is None:
                        pending[0].pop("OrchardPeerDiscovery")
                    registry.side_effect = [pending] * 21
                    self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                    launch.assert_not_called()
                    registry.side_effect = [offered, offered, offered] + [pending] * 21
                    self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                    launch.assert_called_once()
                    launch.reset_mock()
                registry.side_effect = [sample(), sample(), sample(OrchardPeerDiscovery=0x11800703)]
                self.assertRaises(ValueError, request.postflight, initial, finder_bt=21)
                launch.assert_not_called()
                registry.side_effect = [offered, offered, offered, sample(port=16)]
                self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                launch.assert_called_once()
                launch.reset_mock()
                for changed in (sample(port=16), sample(IOLinkStatus=0), []):
                    registry.side_effect = [offered, offered, changed]
                    self.assertRaises(ValueError, request.postflight, initial, finder_bt=21)
                launch.assert_not_called()
                registry.side_effect = None
                registry.return_value = offered
                self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                launch.assert_called_once()
                launch.reset_mock()
                bt.return_value = 22
                self.assertRaises(ValueError, request.postflight, initial, finder_bt=21)
                bt.return_value = 21
                camera.return_value = None
                self.assertRaises(ValueError, request.postflight, initial, finder_bt=21)
                for values in (sample(history=True), sample(history=3), sample(OrchardPeerStartHistory=9)):
                    registry.return_value = values
                    self.assertEqual(request.postflight(initial, finder_bt=21), 77)
                launch.assert_not_called()
            registry.side_effect = [sample(port=17+i%2) for i in range(21)]
            self.assertEqual(request.postflight(initial), 77)
            registry.side_effect = None
            for values in (sample(history=1), sample(history=3), sample(history=True),
                           sample(OrchardPeerStartHistory=10), sample(OrchardPeerStartHistory=11.0),
                           sample(IOLinkStatus=0), sample(IORegistryEntryID=222), [self.card], []):
                registry.return_value = values
                self.assertEqual(request.postflight(initial), 77)
            registry.return_value = sample()
            medium.return_value = (32,32,3)
            self.assertEqual(request.postflight(initial), 77)
            medium.return_value = (128,128,3)
            role.side_effect = lambda name: 3
            self.assertEqual(request.postflight(initial), 77)
            live.return_value = self.live | {"boot_session":"different"}
            registry.reset_mock()
            self.assertEqual(request.postflight(initial), 77)
            registry.assert_called_once()

    def test_recheck_before_dispatch(self):
        snapshot = (("boot",), "link", "camera", "relay.cfg")
        watch = Mock()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            (root/"private").mkdir(mode=0o700)
            (root/"request-trial").touch()
            passed = subprocess.CompletedProcess([], 0)
            with (patch.object(request.lease.base, "ROOT", root),
                  patch.object(request, "HELPERS", root), patch.object(ir, "attend"),
                  patch.object(request.graphics_health, "trial_check") as graphics,
                  patch.object(request.graphics_health, "live_watch", return_value=nullcontext(watch)),
                  patch.object(request, "reader", return_value="helper"),
                  patch.object(request, "current", return_value=snapshot) as current,
                  patch.object(request, "recorded_start", return_value=0) as dispatch,
                  patch.object(request, "postflight", return_value=77) as result,
                  patch.object(request.air, "observe", return_value=0) as home,
                  patch.object(request, "verified_media", return_value=(("usb", "recovery"), "media")),
                  patch.object(request.lease.base, "mounted_identity", return_value="different") as identity,
                  patch.object(request.subprocess, "run", return_value=passed) as run):
                for old in ("run.cfg", "visit.cfg", "steady.cfg", "join.cfg"):
                    current.return_value = (*snapshot[:3], old)
                    self.assertRaises(ValueError, request.run, root, start=True)
                    for local in (True, False):
                        self.assertRaisesRegex(ValueError, "disabled", request.prompt_helper, "helper",
                                               profile=old, local=local)
                dispatch.assert_not_called()
                run.assert_not_called()
                current.return_value = snapshot
                graphics.assert_not_called()
                with patch.object(request.os, "fsync", side_effect=OSError("sync")):
                    self.assertRaisesRegex(OSError, "sync", request.run, root, start=True)
                    dispatch.assert_not_called()
                    home.assert_not_called()
                with patch.object(request, "finder_preflight", side_effect=ValueError("powered off")):
                    self.assertRaisesRegex(ValueError, "powered off", request.run, root, start=True, finder=True)
                    graphics.assert_not_called()
                    dispatch.assert_not_called()
                with patch.object(request, "finder_preflight", side_effect=[30, 31]):
                    self.assertRaisesRegex(ValueError, "Bluetooth changed", request.run, root, start=True, finder=True)
                    graphics.assert_called_once_with("boot")
                    dispatch.assert_not_called()
                graphics.reset_mock()
                graphics.side_effect = ValueError("graphics")
                self.assertRaisesRegex(ValueError, "graphics", request.run, root, start=True)
                graphics.assert_called_once_with("boot")
                dispatch.assert_not_called()
                graphics.side_effect = None
                run.reset_mock()
                self.assertRaises(ValueError, request.run, root, start=True)
                run.assert_called_once_with(["helper"], timeout=12)
                identity.return_value = "media"
                current.side_effect = [snapshot, (*snapshot[:3], "run.cfg")]
                run.reset_mock()
                self.assertRaises(ValueError, request.run, root, start=True)
                run.assert_called_once_with(["helper"], timeout=12)
                current.side_effect = None
                run.reset_mock()
                home.return_value = 77
                self.assertRaises(ValueError, request.run, root, start=True)
                run.assert_called_once_with(["helper"], timeout=12)
                home.assert_called_with(station_only=True, expected_link="link", require_home=True)
                home.return_value = 0
                run.reset_mock()
                result.assert_not_called()
                dispatch.assert_not_called()
                self.assertEqual(request.run(root, start=True), 77)
                result.assert_called_once_with(snapshot, display=watch.permit)
                self.assertEqual(run.call_args_list, [call(["helper"], timeout=12),
                    call([request.ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5)])
                dispatch.assert_called_once()
                directory, helper = dispatch.call_args.args
                self.assertEqual((directory.parent, helper), (root/"private", "helper"))
                self.assertEqual((directory/"preflight").read_text().splitlines(),
                                 ["observer", "recovery", "channel", "services", "graphics-thermal",
                                  "rechecked", "client"])
                dispatch.return_value = 77
                self.assertEqual(request.run(root, start=True), 77)
                result.assert_called_once_with(snapshot, display=watch.permit)
                dispatch.return_value = 0
                result.return_value = 0
                with patch.object(request, "finder_preflight", return_value=30):
                    home.side_effect = [0, 77]
                    self.assertEqual(request.run(root, start=True, finder=True), 77)
                    result.assert_called_with(snapshot, finder_bt=30, display=watch.permit)
                    home.assert_called_with()
                    result.return_value = 77
                    home.side_effect = None
                    initial = (request.air.peer_boot(self.live, [self.card]), request.air.linked_port([self.card]),
                               self.session, "relay.cfg")
                    current.return_value = initial
                    with (patch.object(ir.camera, "registry", return_value=[self.card]) as nodes,
                          patch.object(request.air, "report", return_value=self.live),
                          patch.object(request, "peer_desktop", return_value=None) as events,
                          patch.object(request.time, "time", side_effect=[3,11,22,31])):
                        self.assertEqual(request.run(root, start=True, finder=True), 77)
                        events.assert_called_once_with("current", "en5", 3, 11)
                        nodes.return_value = []
                        self.assertEqual(request.run(root, start=True, finder=True), 77)
                        events.assert_called_once()
                watch.permit.side_effect = [None, request.graphics_health.RecoveryFault("restart")]
                result.reset_mock()
                self.assertRaisesRegex(request.graphics_health.RecoveryFault, "restart",
                                       request.run, root, start=True)
                result.assert_not_called()

    def test_helper_file_must_be_unique_and_unchanged(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            folder = root/"build/station-late.12345678"
            folder.mkdir(parents=True)
            path = folder/"request-peer"
            path.write_bytes(b"test")
            path.chmod(0o700)
            self.assertRaises(ValueError, request.reader, root)
            with patch.object(request, "HELPER", sha256(b"test").hexdigest()):
                self.assertEqual(request.reader(root), path)
                self.assertRaises(ValueError, request.reader, root, "visit.cfg")
                self.assertRaises(ValueError, request.reader, root, "steady.cfg")
                self.assertRaises(ValueError, request.reader, root, "relay.cfg")
                self.assertRaises(ValueError, request.reader, root, "peer.cfg")
                path.chmod(0o720)
                self.assertRaises(ValueError, request.reader, root)
                path.chmod(0o700)
                (folder/"second").hardlink_to(path)
                self.assertRaises(ValueError, request.reader, root)
