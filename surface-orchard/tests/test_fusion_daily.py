import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
import fusion_daily as daily
import fusion_state as state
import orchard_setup
import trial_fusion as trial


def sequence(one=True, *, skip=True, ready=True):
    flags = ("board", "receipt", "paths", "roles", "drain", "lease", "pmu", "audit", "handoff",
             "pace", "owner", "mirror", "span", "proof", "step", "bridge", "dock")
    login = {"fusion_"+k:True for k in flags}
    login.update(fusion_trial="waiting", fusion_next="identify", station_video=True)
    if one:
        del login["fusion_receipt"]
        login.update(fusion_one=True, fusion_peer=True)
    row = dict(generation="a"*64, gpu="identify", inventory="awaiting-memory", board="awaiting-inventory",
               camera=state.WAIT, ir=state.IDLE, radio=state.WAIT, attached=False, station_video=True,
               audit=True, roles=True, bridge=True, dock=True, pmu=True)
    if one:
        row.update(one=True)
    samples = []
    if skip:
        samples.append((row, state.next_steps(row, [])))
        row = dict(row, gpu="retired")
    else:
        row = dict(row, gpu="released", board="unrecognized-and-released",
                   inventory="init-needed-and-released", layout_refusal="interface")
    for change in ({}, dict(camera=state.MAPPED), dict(camera="sealed"), dict(radio=state.RELEASED)):
        row = dict(row, **change)
        samples.append((row, state.next_steps(row, [])))
    row = dict(row, attached=True, controller=108)
    card = dict(IOObjectClass="MarvellW8897Controller", CFBundleIdentifier=state.WIFI, IORegistryEntryID=108,
                IOPCIPrimaryMatch="0x2b3811ab", OrchardNativeController=True, MarvellAutoStart=False,
                IOPCIUseDeviceMapper=True, OrchardStationMapper="device-v1", MarvellBringupStage="unsupported",
                MarvellBringupReason="no-grounded-reset-semantic", MarvellBAR0MapStatus="indexed-resource",
                MarvellBAR2MapStatus="indexed-resource")
    samples.append((row, state.next_steps(row, [card])))
    card.update(OrchardNativePort=True, MarvellFirmwareBands=7, OrchardInitialRoles=2,
                OrchardStationRoleResult=1, IORegistryEntryChildren=[
                    dict({"BSD Name":"en5"}, IOObjectClass="OrchardPort", IOInterfaceType=6, OrchardStationReady=True),
                    dict(IOObjectClass="OrchardInfra", IOInterfaceName="en5")])
    row = dict(row, initial_roles=2, role_result=1)
    if one:
        card.update(OrchardPeerFirmwareBit15=1)
        row.update(peer_hint=1)
    if ready:
        row.update(camera="rgb-ready")
    samples.append((row, state.next_steps(row, [card])))
    return login, samples


class ForegroundTests(unittest.TestCase):
    def test_peer_does_not_use_the_legacy_clock(self):
        login, samples = sequence()
        self.assertEqual(state.profile_name(login), "one.cfg")
        for unexpected in (True, False, 1, None):
            bad = dict(login, fusion_receipt=unexpected)
            self.assertRaises(ValueError, daily.plan, bad, samples[0], "skip")
        opts = dict(board=True, paths=True, drain=True, lease=True, pmu=True, audit=True, one=True)
        for action in ("measure-clock", "clock-status"):
            self.assertRaises(ValueError, trial.arguments, action, **opts)
        self.assertRaises(ValueError, trial.arguments, "map-radio", receipt=True, **opts)
        self.assertEqual(trial.arguments("start", **opts)[1], "--start-core")
        self.assertEqual(trial.manual_actions(*samples[-1]), ())
        self.assertEqual(trial.manual_actions(*sequence(ready=False)[1][-1]), ("resume-color",))
        self.assertEqual(trial.manual_actions(*sequence(False)[1][-1]), ("measure-clock", "clock-status"))
        for row, steps in samples[:-1]:
            self.assertEqual(trial.manual_actions(row, steps), steps)

    def test_exact_orders_and_no_hidden_driver_operations(self):
        for one in (False, True):
            for skip in (False, True):
                login, samples = sequence(one, skip=skip)
                wanted = daily.STEPS if skip else daily.STEPS[1:]
                choice = "skip" if skip else "finish"
                self.assertEqual(daily.plan(login, samples[0], choice), wanted)
                self.assertEqual(daily.plan(login, samples[0], None), wanted)
                self.assertFalse(set(wanted) & set((*trial.GPU, *trial.INFRARED)))
                self.assertEqual(daily.plan(login, samples[-4], "finish"), daily.STEPS[3:])
                self.assertFalse(daily.plan(login, samples[-1], None))
                for i, action in enumerate(wanted):
                    daily.advance(samples[i][0], action, samples[i+1])
                    after, steps = samples[i+1]
                    for key, bad in (("generation","b"*64), ("gpu","identify"), ("ir",state.ARMED),
                                     ("roles",False), ("controller",True), ("inventory","other")):
                        self.assertRaises(ValueError, daily.advance, samples[i][0], action,
                                          (dict(after, **{key:bad}), steps))
                    self.assertRaises(ValueError, daily.advance, samples[i][0], action, (after, ()))

    def test_no_mixed_or_partially_armed_plan(self):
        login, samples = sequence()
        row, steps = samples[0]
        for choice in ("skip", "finish"):
            for i in (2,4,5,6):
                self.assertRaises(ValueError, daily.plan, login, samples[i], choice)
            for change in (dict(gpu="map-and-release"), dict(gpu="inspect-board"), dict(ir=state.ARMED),
                           dict(ir_deadline=123), dict(attached=True), dict(radio=state.RELEASED),
                           dict(audit=1), dict(station_video=False), dict(one=False), dict(roles=False)):
                self.assertRaises(ValueError, daily.plan, login, (dict(row,**change),steps), choice)
        self.assertRaises(ValueError, daily.plan, login, samples[0], "finish")
        self.assertRaises(ValueError, daily.plan, login, samples[1], "skip")
        self.assertRaises(ValueError, daily.plan, {}, samples[0], None)
        closed, steps = samples[3]
        self.assertRaises(ValueError, daily.plan, login, (dict(closed,ir=state.ARMED),steps), "finish")

    def run_flow(self, samples, *, fail=None, media=None, choice="--skip-gtx", stop=False, login_changed=False):
        login = sequence()[0]
        self.calls = []
        def dispatch(action, *, handoff_from):
            self.assertEqual(handoff_from, (login,samples[len(self.calls)]))
            self.calls.append(action)
            if action == fail:
                raise KeyboardInterrupt
            return 0
        with (tempfile.TemporaryDirectory() as td,
              patch.object(trial, "HELPERS", Path(td)),
              patch.object(os, "getuid", return_value=501), patch.object(os, "geteuid", return_value=501),
              patch.object(sys.stdin, "isatty", return_value=True),
              patch.object(trial, "login_snapshot", side_effect=[login, {} if login_changed else login] + [login]*7),
              patch.object(trial, "baseline"), patch.object(trial, "stopped", return_value=stop),
              patch.object(trial, "observe", side_effect=samples),
              patch.object(daily, "detected_paths", return_value=("usb","internal")),
              patch.object(daily, "mounted_identity", side_effect=media or [1]*7),
              patch.object(daily, "verify_inputs") as verify,
              patch.object(trial, "check", side_effect=dispatch),
              patch.object(trial.subprocess, "run") as command):
            (Path(td)/"request-trial").touch()
            args = ["devices"] + ([choice] if choice else [])
            try:
                return orchard_setup.main(args)
            finally:
                command.assert_not_called()
                if self.calls:
                    verify.assert_called_once_with("usb","internal")
                if not choice:
                    verify.assert_not_called()

    def test_local_command_terminates_after_each_failed_step(self):
        samples = sequence()[1]
        self.assertEqual(self.run_flow(samples), 0)
        self.assertEqual(tuple(self.calls), daily.STEPS)
        for i, action in enumerate(daily.STEPS):
            self.assertRaises(KeyboardInterrupt, self.run_flow, samples, fail=action)
            self.assertEqual(tuple(self.calls), daily.STEPS[:i+1])
            self.assertRaises(ValueError, self.run_flow, samples, media=[1]*(i+1)+[2])
            self.assertEqual(tuple(self.calls), daily.STEPS[:i])
        for condition in (dict(stop=True),dict(login_changed=True)):
            self.assertRaises(ValueError, self.run_flow, samples, **condition)
            self.assertFalse(self.calls)
        self.assertEqual(self.run_flow(samples,choice=None), 0)
        self.assertFalse(self.calls)
        self.assertEqual(self.run_flow(samples[-1:],choice=None), 0)
        self.assertFalse(self.calls)
        self.assertEqual(self.run_flow(sequence(skip=False)[1],choice="--finish"), 0)
        self.assertEqual(tuple(self.calls), daily.STEPS[1:])
        self.assertEqual(self.run_flow(sequence(ready=False)[1]), 77)
        self.assertEqual(tuple(self.calls), daily.STEPS)
