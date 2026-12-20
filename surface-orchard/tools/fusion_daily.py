"""Foreground transition from a fresh or finished One/Dock trial to daily devices."""
import fcntl
import os
import sys
import time

import trial_fusion as trial
from fusion_state import BARS, EXPOSED, IDLE, MAPPED, STANDBY, WHITE, WAIT, RELEASED, profile_name, require
from stage_all import detected_paths
from stage_fusion import mounted_identity
from usb_gpu_visibility import verify_inputs


STEPS = ("station-only", "map-camera", "seal-camera", "map-radio", "attach", "start")
NEXT = (("identify", "station-only"), ("map-camera",), ("ir-pulse", "seal-camera"),
        ("map-radio",), ("attach",), ("start",))


def plan(login, before, choice):
    row, next_actions = before
    name = profile_name(login)
    require(name in ("one.cfg", "dock.cfg") and row.get("dock") is True and
            row.get("one", False) is (name == "one.cfg") and row.get("station_video") is True and
            row.get("roles") is True and row.get("audit") is True and row.get("bridge") is True,
            "Use One or Dock test mode only. Plain macOS and Work already have automatic startup")
    if next_actions and next_actions[0] == "measure-clock":
        require(choice is None, "Station already published. Do not repeat startup")
        return ()
    require(row["attached"] is False and row["radio"] == WAIT and "ir_deadline" not in row,
            "Incomplete or active device request. Do not retry")
    if choice == "skip" or (choice is None and row["gpu"] == "identify"):
        require(row["gpu"] == "identify" and next_actions == NEXT[0] and row["camera"] == WAIT
                and row["ir"] == IDLE, "Only an untouched GTX can be skipped")
        return STEPS
    require(choice in (None, "finish") and row["gpu"] in ("released", "retired"),
            "No verified GTX release. Do not advance through a GPU request")
    if row["camera"] == "sealed" and next_actions == NEXT[3]:
        require(row["ir"] in (IDLE, (WHITE,STANDBY,BARS,EXPOSED), (WHITE,STANDBY,BARS,"expired")),
                "No completed infrared seal")
        return STEPS[3:]
    require(row["camera"] == WAIT and row["ir"] == IDLE and next_actions == NEXT[1],
            "Camera check underway. Complete and seal it separately before using --finish")
    return STEPS[1:]


def current(login):
    require(not trial.stopped(login) and trial.login_snapshot() == login,
            "Stopped or changed login. Do not continue")
    return trial.observe(login)


def advance(row, action, observed):
    """Keep the entire board report and port ownership through each step."""
    after, options = observed
    if action == "attach":
        controller = after.get("controller")
        require(type(controller) is int and 0 < controller < 1 << 64, "Missing attached station")
        expected = dict(row, attached=True, controller=controller)
    elif action == "start":
        ready = after.get("camera") == "rgb-ready"
        expected = dict(row, role_result=1, initial_roles=after.get("initial_roles"))
        require(type(expected["initial_roles"]) is int and expected["initial_roles"] in (1, 2)
                and type(after.get("role_result")) is int, "Missing firmware address results")
        if row.get("one"):
            hint = after.get("peer_hint")
            require(type(hint) is int and hint in (0, 1, 2), "Missing peer capability report")
            expected["peer_hint"] = hint
        if ready:
            expected["camera"] = "rgb-ready"
        steps = ("measure-clock", "clock-status") + (() if ready else ("resume-color",))
        require(after == expected and options == steps, "Unexpected station or camera result. Do not repeat")
        return
    else:
        changes = {"station-only": dict(gpu="retired"), "map-camera": dict(camera=MAPPED),
                   "seal-camera": dict(camera="sealed"), "map-radio": dict(radio=RELEASED)}
        expected = dict(row, **changes[action])
    require(after == expected and options == NEXT[STEPS.index(action)+1],
            "Unexpected device transition. Stop, do not retry")


def finish(login, before, actions):
    paths = detected_paths()
    media = mounted_identity(paths)
    verify_inputs(*paths)
    until = time.monotonic() + 180
    for action in actions:
        require(mounted_identity(paths) == media and time.monotonic() < until,
                "Time limit or recovery media changed. Stop")
        require(before[1] == NEXT[STEPS.index(action)] and sys.stdin.isatty(),
                "Unexpected handoff stage or terminal closed. Stop")
        print("Foreground device handoff:", action, flush=True)
        rc = trial.check(action, handoff_from=(login, before))
        if rc:
            return rc
        observed = current(login)
        advance(before[0], action, observed)
        before = observed
    return status(before)


def status(before):
    row, _ = before
    print("Station published. Check ./orchard wifi-link and ./orchard bluetooth --controller separately.")
    if row.get("camera") != "rgb-ready":
        print("Color cameras still sealed. Check ./orchard wifi. Do not repeat firmware startup.")
        return 77
    print("Color camera access enabled. No capture, association, Bluetooth audio or AirDrop test.")
    return 0


def run(choice=None):
    require(choice in (None, "skip", "finish") and os.getuid() == os.geteuid() != 0 and
            (choice is None or sys.stdin.isatty()), "Use the signed-in user's local terminal")
    with (trial.HELPERS/"request-trial").open("rb") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        login = trial.login_snapshot()
        require(isinstance(login, dict) and login.get("fusion_trial") == "waiting",
                "No matching trial login. On plain macOS or Work use ./orchard check-defaults and ./orchard wifi")
        trial.baseline(login)
        before = current(login)
        actions = plan(login, before, choice)
        if not actions:
            return status(before)
        if choice is None:
            option = "--skip-gtx" if actions == STEPS else "--finish"
            print("Read only. When present with work saved, display visible, Camera closed and lights off:")
            print("./orchard devices", option)
            print("This gives up remaining GTX and IR tests for the boot. No action taken.")
            return 0
        return finish(login, before, actions)
