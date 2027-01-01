"""Read-only fusion inventory by default. One local, attended request at a time."""
import argparse
from contextlib import contextmanager, nullcontext
import fcntl
import os
import plistlib
import re
import subprocess
import sys
import time
from uuid import UUID

from camera_runtime import PASSIVE_RELEASES, registry, run, verify_stream_release
from check_gpu import READER, board_note, camera_clients_present, login_snapshot, recorded_dmar
from check_restart import route_present
from cuda_pascal import surface_endpoint, surface_ports
from fusion_state import BOARD_UNAVAILABLE, WAIT, require, trial, next_steps, no_legacy_service, profile_name, role_note
from orchard_postboot import ROOT, gtx_generation
from stage_fusion import HELPERS, check_helpers
from trial_devices import GUARD, IMAGE, IR_PATTERN, IR_STILL, TOOL, camera_wiring, completed

GPU = ("identify","map-and-release","inspect-engines","inspect-board")
HANDOFF = ("map-camera","seal-camera","map-radio","attach","resume-color")
INFRARED = {"ir-pulse":(GUARD,"--pulse"),"ir-standby":(GUARD,"--standby"),
            "ir-pattern":(IR_PATTERN,"--bars"),"ir-still":(IR_STILL,"--allow-still")}
ACTIONS = (*GPU,"station-only",*HANDOFF,*INFRARED,"seal-expired","start","power-on","measure-clock","clock-status")
ADMIN = ["/usr/bin/sudo","-n","--"]


def markers(login):
    directory = ROOT/"private"
    require(directory.resolve(strict=True)==directory, "Unexpected trial records directory")
    session = UUID(login["boot_session"]).hex
    return directory/("fusion-stop-"+session), directory/("fusion-gpu-pending-"+session)


def present(path):
    try:
        path.lstat()
    except FileNotFoundError:
        return False
    return True


def stopped(login, *, record=False):
    """A local veto survives logout, never grants eligibility and needs no privilege."""
    marker, pending = markers(login)
    if record:
        try:
            marker.mkdir(mode=0o700)
        except FileExistsError:
            pass
    return present(marker) or present(pending)


def authorized_before_submit(login, before):
    # A missing sudo timestamp cannot have issued a hardware request. Find
    # it before recording the in-flight veto, never infer it from an exit code.
    require(sys.stdin.isatty() and not stopped(login), "Trial stopped or terminal closed")
    status = subprocess.run([ADMIN[0], "-n", "-v"], stdin=subprocess.DEVNULL, timeout=5)
    require(status.returncode == 0, "Missing authorization. This step was not submitted. "
            "Use sudo -v locally and recheck the current step")
    require(sys.stdin.isatty() and login_snapshot() == login and not stopped(login) and
            observe(login) == before, "State changed during authorization. No request")


@contextmanager
def gpu_pending(login, *, label="GTX"):
    """The request lock is held. A crash must leave a veto, not an invitation to retry."""
    stop, pending = markers(login)
    parent = pending.parent.stat()
    require(parent.st_uid==os.getuid() and (parent.st_mode & 0o022)==0 and not present(stop),
            "Unsafe records directory or trial stopped")
    pending.mkdir(mode=0o700, exist_ok=False)
    claim = pending.lstat()
    require(not present(stop) and login_snapshot()==login, f"Login changed before {label} request")
    yield
    # Deliberately not in a finally: only an exact, verified transition
    # may remove our own empty directory. Never remove the manual veto.
    require(login_snapshot()==login and not present(stop) and os.path.samestat(claim,pending.lstat()),
            f"{label} request owner changed. Stop; do not retry")
    pending.rmdir()


def baseline(login):
    require(login and login.get("fusion_trial")=="waiting" and login.get("ac_power") is True and
            login.get("intel_accelerator_attached") is True and login.get("gtx_generation") and
            login.get("gpu_aperture")=={"state":"waiting-for-local-request","silicon_verified":False} and
            login.get("marvell_controller_attached") is False and login.get("marvell_bluetooth_usb") is False and
            type(login.get("legacy_camera_kext_loaded")) is bool and
            login["legacy_camera_kext_loaded"] is login.get("fusion_passive_legacy",False) and
            re.fullmatch("[a-f0-9]{64}",str(login.get("fusion_generation"))),
            "No complete idle combined-profile report from this login")


def observe(login, *, board_reference=None):
    loaded = run("/usr/bin/kmutil","showloaded","--list-only").decode()
    roots = registry("-n","RP05")
    bdf,_ = surface_endpoint(roots)
    ports = surface_ports(roots)
    cameras = registry("-k","orchard,front-scene-trial",2)
    radios = registry("-k","orchard,fusion",2)
    require(no_legacy_service(registry),"Competing camera driver or client")
    row = trial(loaded,ports,bdf,cameras,radios,legacy_absent=True)
    require(row.get("station_video",False) is login.get("station_video",False),
            "Camera profile changed since login")
    require(("board" in row) is login.get("fusion_board",False),"GPU profile changed since login")
    require(row.get("receipt",False) is login.get("fusion_receipt",False),
            "Station timing profile changed since login")
    require(row.get("paths",False) is login.get("fusion_paths",False),
            "GPU domain policy changed since login")
    require(row.get("roles",False) is login.get("fusion_roles",False),
            "Station role profile changed since login")
    require(row.get("drain",False) is login.get("fusion_drain",False),
            "GPU power policy changed since login")
    require(row.get("lease",False) is login.get("fusion_lease",False),
            "Mapper lifetime policy changed since login")
    require(row.get("pmu",False) is login.get("fusion_pmu",False),
            "GPU host or PMU survey changed since login")
    require(row.get("audit",False) is login.get("fusion_audit",False) and
            "fusion_station_only" not in login, "Different board choice or no fresh login")
    require(row.get("handoff",False) is login.get("fusion_handoff",False),
            "Station handoff policy changed since login")
    require(row.get("pace",False) is login.get("fusion_pace",False),
            "Board timing changed since login")
    require(row.get("owner",False) is login.get("fusion_owner",False),
            "Station ownership policy changed since login")
    require(row.get("bridge",False) is login.get("fusion_bridge",False), "Changed paired startup plan")
    require(row.get("dock",False) is login.get("fusion_dock",False), "Changed Dock plan")
    require(row.get("one",False) is login.get("fusion_one",False), "Changed One plan")
    require(row.get("one",False) is login.get("fusion_peer",False), "Changed peer plan")
    require(row.get("private_station") is login.get("fusion_private_station"), "Changed station address policy")
    require(row.get("step",False) is login.get("fusion_step",False), "Changed paired defaults")
    require(row.get("proof",False) is login.get("fusion_proof",False),
            "Changed startup review profile")
    require(row.get("span",False) is login.get("fusion_span",False),
            "Changed physical BAR profile")
    require(row.get("mirror",False) is login.get("fusion_mirror",False),
            "ROM or mapper selection policy changed since login")
    if row.get("receipt") or row.get("one"):
        from fusion_state import receipt_cover
        receipt_cover(registry)
    require(row["passive_legacy"] is login.get("fusion_passive_legacy",False),
            "Auxiliary camera module changed since login")
    require(gtx_generation(ports,bdf)==login["gtx_generation"] and row["generation"]==login["fusion_generation"],
            "Different PCI or driver lifetime than login")
    if board_reference is not None:
        from orchard_postboot import recorded_gtx
        from board_footprint import compare
        # Use the very same endpoint snapshot validated by trial(), not a second registry match.
        compare(row, recorded_gtx(ports,bdf), board_reference)
    cards = registry("-c","MarvellW8897Controller",2)
    steps = next_steps(row,cards)
    if steps[0]!="measure-clock":
        from surface_bluetooth import physical_or_marked
        require(not any(map(physical_or_marked, registry("-c","IOUSBHostDevice",1))),
                "Unexpected active Bluetooth radio")
    require(not camera_clients_present() and no_legacy_service(registry) and route_present() and
            b"AC Power" in run("/usr/bin/pmset","-g","ps") and registry("-c","IntelAccelerator",1),
            "Require closed cameras, independent en1, AC and the Intel panel")
    return row,steps


def clock_path(receipt):
    if receipt:
        from stage_receipt_all import clock_helper
        return clock_helper()
    return HELPERS/"request-clock"


def mapper_helper(action,pmu,audit=False):
    if audit:
        from stage_audit import checked_helpers
        require(pmu, "Missing survey for audit")
        name="request-qualification" if action in GPU or action=="station-only" else "request-audit"
        return checked_helpers()/name
    require(action!="station-only", "Cannot retire an older GPU build")
    from stage_lease_all import lease_helpers
    name="request-qualification" if action in GPU else "request-pmu" if pmu else "request-lease"
    return lease_helpers(pmu=pmu)/name


def arguments(action, *, board=False, receipt=False, paths=False, drain=False, lease=False, pmu=False,
              audit=False, one=False):
    require(not receipt or board, "Receipt helper requires the board trial")
    require(not one or (one is True and not receipt and audit and board and paths),
            "Wrong peer helper plan")
    require(not one or action not in ("measure-clock","clock-status"),
            "One has no standalone station clock. Use ./orchard airdrop for peer status")
    require(not paths or receipt or one, "Engine helper requires the combined receipt or peer trial")
    require(not drain or paths, "Power helper requires the engine reader")
    require(not lease or drain, "Domain helper requires the power window")
    require(not pmu or lease, "Host survey requires the direct mapper")
    require(not audit or pmu, "Board audit requires the host survey")
    require(action!="station-only" or audit, "Only an unused audited GPU can retire")
    if action=="seal-expired":
        require(audit, "Expired closure requires the audited camera")
        action="seal-camera"
    if audit and (action in GPU+HANDOFF or action=="station-only"):
        return [mapper_helper(action,pmu,True),"--"+action]
    if lease and action in GPU+HANDOFF:
        return [mapper_helper(action,pmu),"--"+action]
    if paths and action in GPU:
        from stage_paths_all import path_helper
        return [path_helper(drain=drain),"--"+action]
    if board and action in GPU+HANDOFF:
        from stage_board_all import HELPERS as readers
        return [readers/("request-qualification" if action in GPU else "request-board"),"--"+action]
    require(action!="inspect-board","Board inspection requires a separate driver and marker")
    if action in GPU:
        return [HELPERS/"request-qualification","--"+action]
    if action=="resume-color":
        from stage_all import HELPER
        return [HELPER,"--resume-color"]
    if action in HANDOFF:
        return [HELPERS/"request-trial","--"+action]
    if action in INFRARED:
        return list(INFRARED[action])
    if action=="start":
        return [TOOL,"--start-core",IMAGE]
    if action in ("measure-clock","clock-status"):
        return [clock_path(receipt),"--status" if action=="clock-status" else "--measure-clock"]
    raise ValueError("No combined action selected")


def inventory_transition(action,rc,before,now):
    """A refusal code is only meaningful with an exact one-shot release."""
    board="board" in before
    pmu=before.get("pmu",False)
    require(("board" in now)==board and before["gpu"]==action and pmu is now.get("pmu",False) and
            before.get("audit",False) is now.get("audit",False) and
            before.get("handoff",False) is now.get("handoff",False) and
            before.get("pace",False) is now.get("pace",False) and
            before.get("owner",False) is now.get("owner",False) and
            before.get("proof",False) is now.get("proof",False) and
            before.get("step",False) is now.get("step",False) and
            before.get("bridge",False) is now.get("bridge",False) and
            before.get("dock",False) is now.get("dock",False) and
            before.get("one",False) is now.get("one",False) and
            before.get("span",False) is now.get("span",False) and
            before.get("mirror",False) is now.get("mirror",False),
            "Changed GPU trial")
    if action=="inspect-board":
        layout=now.get("board")=="layout-checked-and-released"
        if pmu and layout:
            result=now.get("pmu_result")
            require(result in ("fits","reset","occupied","insufficient"),"Missing PMU finding")
            expected=0 if result=="fits" else 77
        else:
            require("pmu_result" not in now,"Unexpected PMU finding")
            expected=0
        require(board and before["board"]==WAIT and
                before["inventory"]==now["inventory"]=="init-needed-and-released" and
                now["gpu"]=="released" and
                ((rc==77 and now["board"] in BOARD_UNAVAILABLE) or
                 (rc==expected and layout)),
                "Unconfirmed board result. Stop; do not repeat")
        return "map-camera"
    require(action=="inspect-engines","Not an inventory action")
    init=now["inventory"]=="init-needed-and-released"
    if board and init:
        require(rc==0 and now["board"]==WAIT and now["gpu"]=="inspect-board",
                "Board reader not confirmed")
        return "inspect-board"
    require(now["gpu"]=="released" and
            ((rc==77 and (init or now["inventory"]=="unknown-table-and-released")) or
             (rc==0 and now["inventory"]=="size-confirmed-and-released")),
            "Unconfirmed inventory result. Stop; do not repeat")
    return "map-camera"


def check_audit_selection(radios, *, handoff=False):
    if handoff:
        # IORegistry's serialized parent is not proof of identity. The gate
        # compares the retained IOMapper object itself before and after open.
        require(len(radios)==1 and radios[0].get("iommu-selection",bytes(4))==bytes(4) and
                "IOPCIUseDeviceMapper" not in radios[0] and "iommu-parent" in radios[0],
                "Missing retained radio mapper or unexpected selector. Do not attach")
        return
    # The shipped audit binary still calls surfaceRadio at all three
    # entry points. Its four-byte selector can disappear on first open.
    require(len(radios)==1 and radios[0].get("iommu-selection")==bytes(4),
            "Audit station requires the original iommu-selection after mapping. "
            "Do not attach or retry. Use ordinary macOS for Wi-Fi and cameras")


def power_marker(login):
    return markers(login)[0].with_name("fusion-power-"+UUID(login["boot_session"]).hex)


def handoff(device):
    """A single foreground operation on a published Dock, Bridge, Step or Proof station."""
    action = {"wifi": "power-on", "cameras": "resume-color"}.get(device)
    require(action and sys.stdin.isatty() and os.getuid() == os.geteuid() != 0,
            "Choose wifi or cameras in the signed-in user's terminal")
    return attended(action, proof_only=True)


@contextmanager
def device_lock():
    """Serialize attended device work, including its display observation window."""
    with (HELPERS/"request-trial").open("rb") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            raise ValueError("Another device test is still running. No new request.") from None
        yield


def attended(action, *, proof_only=False):
    with device_lock():
        return check(action, proof_only=proof_only)


def verify_video_link(login, before, *, expected=None):
    from fusion_power import (StationProgress, disconnected_station, eligible, linked_port,
                              same_video_link, target, video_link, wait_for_join)
    row, steps = before
    def controller():
        return registry("-c","MarvellW8897Controller",2)
    if row.get("proof"):
        require(eligible(row, steps), "Unconfirmed station before video handoff")
        nodes = controller()
        if row.get("dock") is True and expected is None and not linked_port(nodes):
            print("Watching for a completed macOS scan or join. No network request.",flush=True)
            expected = wait_for_join(row, target(row, nodes), controller,
                                     lambda: stopped(login) or login_snapshot()!=login)
            require(expected is not None, "No fresh station completion. No camera request")
            nodes = controller()
        sample = disconnected_station if isinstance(expected, StationProgress) else video_link
        link = sample(row, nodes)
        require(expected is None or same_video_link(row, expected, link), "Station changed before handoff")
    else:
        subprocess.run([clock_path(row.get("receipt",False))],check=True,timeout=10)
    require(before==observe(login) and login_snapshot()==login,"Changed station before video handoff")
    if row.get("proof"):
        current = sample(row, controller())
        require(same_video_link(row, link, current),
                "Wi-Fi changed before camera release. No request")


def manual_actions(row, steps):
    # The stored observation uses measure-clock to denote a published station.
    # One owns its clock in the peer worker; these are not user commands on One.
    if row.get("one") is True:
        return tuple(s for s in steps if s not in ("measure-clock", "clock-status"))
    return steps


def check(action=None, *, stop=False, proof_only=False, color_from=None, handoff_from=None):
    login = login_snapshot()
    try:
        baseline(login)
    except ValueError as exc:
        print(str(exc)+". No request.")
        return 77
    if stop:
        require(not action and sys.stdin.isatty() and os.getuid()!=0, "Use --stop alone in a local terminal")
    if stopped(login,record=stop):
        print("Combined trial stopped for this boot. No request. Use ordinary macOS for daily devices.")
        return 0 if stop else 77
    require(os.getuid()!=0 and run("/usr/bin/sw_vers","-buildVersion").strip()==b"24G720" and
            b"dart=" not in run("/usr/sbin/sysctl","-n","kern.bootargs") and
            registry("-c","IOMapper",1) and recorded_dmar(run(str(READER),"--dmar-stdout")) and
            not any(registry("-k",k,1) for k in ("orchard,station-start","orchard,normal-station",
                                               "orchard,8897-map-trial","orchard,lab-trial")),
            "Wrong host, mapper or automatic boot")
    check_helpers()
    before = observe(login)
    row,steps = before
    if handoff_from is not None:
        require(not stop and not proof_only and color_from is None and row.get("dock") is True and
                action in ("station-only","map-camera","seal-camera","map-radio","attach","start") and
                handoff_from==(login,before), "Changed foreground device handoff. No request")
    if color_from is not None:
        require(action=="resume-color" and proof_only and row.get("bridge") is True and
                color_from[:2]==(login,before), "Changed paired session before automatic camera handoff")
    from fusion_power import eligible
    if proof_only:
        require(action in ("power-on", "resume-color") and row.get("proof") is True and
                profile_name(login) in ("proof.cfg", "step.cfg", "bridge.cfg", "dock.cfg", "one.cfg") and eligible(row, steps),
                "Handoff requires a published One, Dock, Bridge, Step or Proof station and sealed cameras. No request")
    verify_stream_release(PASSIVE_RELEASES)
    require(camera_wiring(), "Camera sensor buses not confirmed")
    if action:
        allowed = action in manual_actions(row, steps)
        if action=="power-on":
            allowed = eligible(row,steps)
        require(allowed and sys.stdin.isatty(), "Wrong phase or not in a local terminal")
    helper = HELPERS/"request-trial"
    board="board" in row
    receipt=row.get("receipt",False)
    paths=row.get("paths",False)
    drain=row.get("drain",False)
    lease=row.get("lease",False)
    pmu=row.get("pmu",False)
    audit=row.get("audit",False)
    if lease:
        helper=mapper_helper(None,pmu,audit)
    elif paths:
        from stage_paths_all import path_helper
        path_helper(drain=drain)
    if receipt:
        clock_path(True)
    if board and not lease:
        from stage_board_all import check_helpers as board_helpers
        helper=board_helpers()/"request-board"
    elif not lease and row.get("station_video"):
        from stage_all import color_helper
        helper=color_helper()
    probe = [helper]
    if row["attached"]:
        probe.append("--check-color" if row["camera"]=="rgb-ready" else "--check-attached")
    subprocess.run(probe,check=True,timeout=10)
    require(before==observe(login) and login_snapshot()==login, "Fusion state changed during observation")
    print(profile_name(login)+": GTX",row["gpu"],"("+row["inventory"]+") | camera",row["camera"],"| radio",row["radio"])
    if row["gpu"]=="retired":
        print("Station-only: GTX access retired before identity. No GPU tests on this boot.")
    elif board:
        print(board_note(row))
    if paths and row["gpu"]!="retired":
        print("GPU domain reader: active policy, not proof of enabled engines.")
    if lease and row["gpu"]!="retired":
        print("Device mapper:",row.get("mapper_check","not yet selected"))
    if pmu and row["gpu"]!="retired":
        print("Host survey:", "12 pages released" if "mapper_check" in row else "pending")
        print("PMU:",row.get("pmu_result","estimate only" if "trailer" in row else "not observed"),"(no initialization or execution)")
    if receipt:
        print("Typing guard confirmed. Clock report includes bounded station receipt counts.")
    elif row.get("one"):
        print("Typing guard confirmed. One uses the peer worker, not the standalone clock survey.")
    if row.get("roles"):
        print(role_note(row["role_result"],row.get("initial_roles")) if "role_result" in row else "Firmware role survey pending.")
    print("IR:",", ".join(row["ir"]))
    if row.get("proof") and eligible(row, steps):
        if not present(power_marker(login)):
            print("If Apple Wi-Fi is off: ./orchard handoff wifi")
        if row.get("dock"):
            print("./orchard handoff cameras checks station progress without needing a network or opening video.")
        else:
            print("Once joined: ./orchard handoff cameras (no preview). Clock checks are optional.")
    elif not manual_actions(row, steps):
        print("For peer status: ./orchard airdrop (read only).")
    else:
        print("Next manual step:", " or ".join(manual_actions(row, steps)))
    if row.get("private_station"):
        print("One radio: private address checks loaded. No peer connection inferred.")
    if not action:
        print("No request. No evidence of GPU execution or AirDrop from these checks.")
        return 0
    if action=="start":
        current = subprocess.check_output([*ADMIN,TOOL,"--status"],text=True,timeout=10)
        require(re.fullmatch(r"registered=0 initComplete=0 initStatus=\d+ hwSpecStatus=\d+ "
                             r"lastEvent=0x[0-9a-fA-F]+ eventCount=0\s*",current),
                "Firmware already registered or state uncertain")
    if audit and action=="attach":
        check_audit_selection(registry("-k","orchard,fusion",2),handoff=row.get("handoff",False))
    check_helpers()
    if lease:
        require(mapper_helper(None,pmu,audit)==helper,"Changed mapper helpers")
    elif board:
        require(board_helpers()/"request-board"==helper,"Changed board helpers")
    elif action=="resume-color":
        require(row.get("station_video") and color_helper()==helper, "Wrong video handoff")
    if action=="resume-color":
        verify_video_link(login, before, expected=color_from[2] if color_from else None)
    require(not stopped(login), "Fusion stopped for this boot")
    if action=="power-on":
        return station_power(login,before)
    args = [*ADMIN,*arguments(action,board=board,receipt=receipt,paths=paths,drain=drain,
                             lease=lease,pmu=pmu,audit=audit,one=row.get("one",False))]
    if action in GPU or handoff_from is not None:
        authorized_before_submit(login, before)
    if action in GPU:
        with gpu_pending(login):
            rc = _submit(action,args,login,row,audit)
        print("Verified one GTX transition. Check physical display and indicator state before continuing.")
        return rc
    # Reuse the same boot veto across all processes. End it before the
    # normal station power and camera checks, which also honor that veto.
    with (gpu_pending(login,label=action) if handoff_from is not None else nullcontext()):
        if action!="start" or not row.get("proof"):
            return _submit(action,args,login,row,audit)
        rc=start_proof(args,login,row)
    if not rc and row.get("bridge") is True:
        return power_after_start(login,row)
    return rc


def station_power(login,before):
    # Public CoreWLAN call; the attended trial lock and one-shot marker
    # are shared with the manual handoff. No second firmware request.
    from fusion_power import enable
    def refresh():
        current = observe(login)
        require(login_snapshot()==login and not stopped(login), "Changed login or stop during power check")
        return current
    return enable(before,power_marker(login),refresh,lambda:registry("-c","MarvellW8897Controller",2))


def power_after_start(login,previous):
    """Only called immediately after successful foreground Dock or Bridge publication."""
    from check_defaults import login_power
    from fusion_power import eligible, target, wait_for_join
    def controller():
        return registry("-c","MarvellW8897Controller",2)

    try:
        require(previous.get("bridge") is True and login.get("fusion_bridge") is True
                and login_snapshot()==login and not stopped(login), "Trial changed after startup")
        if login_power() is False or present(power_marker(login)):
            print("Automatic Wi-Fi power disabled or already consumed. No change.")
            return 0
        before=observe(login)
        row,steps=before
        require(row.get("bridge") is True and eligible(row,steps)
                and row["controller"]==previous["controller"] and row["generation"]==previous["generation"],
                "Different station after startup")
        identity=target(row,controller())
        rc=station_power(login,before)
        if rc:
            return rc
    except (AttributeError,OSError,ValueError,subprocess.SubprocessError) as error:
        print("Station published but Wi-Fi power not confirmed:",error)
        print("Check ./orchard wifi. Do not repeat firmware startup.")
        return 77

    # Keep the original terminal and exclusive lock. The grant goes through
    # all the manual checks again, including authorization and idle sensors.
    print("Watching Apple Wi-Fi for up to 35 seconds. Keep Camera closed.",flush=True)
    try:
        link=wait_for_join(row,identity,controller,lambda: stopped(login) or login_snapshot()!=login)
        if link is None:
            print("No station completion observed. Use ./orchard handoff cameras. Do not repeat start.")
            return 0
        return check("resume-color",proof_only=True,color_from=(login,before,link))
    except (OSError,ValueError,subprocess.SubprocessError) as error:
        print("Wi-Fi power confirmed but camera handoff not confirmed:",error)
        print("Check ./orchard cameras. Do not repeat startup or an uncertain camera request.")
        return 77


def start_proof(args, login, row):
    try:
        return _submit("start",args,login,row,True)
    except (OSError, ValueError, subprocess.SubprocessError, KeyboardInterrupt):
        # A nonzero exit or interruption may precede the normal poll timeout.
        # Never run a second status command or reinterpret a late success.
        if not stopped(login):
            require(stopped(login,record=True), "Missing radio stop record")
            from fusion_results import capture_stopped
            try:
                print(capture_stopped(login))
            except (OSError, ValueError, subprocess.SubprocessError):
                print("No confirmed rejection to record. Trial stopped. Do not repeat startup.")
        raise


def startup_boundary(row,controllers):
    """A failed command may be described but never converted into permission to retry."""
    require(len(controllers)==1 and type(controllers[0]) is dict, "Missing startup controller")
    card=controllers[0]
    require(row.get("proof") is True and card.get("IOObjectClass")=="MarvellW8897Controller" and
            card.get("CFBundleIdentifier")=="brainworks.driver.MarvellW8897" and
            type(row.get("controller")) is int and row["controller"]==card.get("IORegistryEntryID") and
            type(card.get("OrchardStationRoleResult")) is int and card["OrchardStationRoleResult"]==3,
            "No matching startup rejection")
    return boundary_note(card.get("OrchardStartupBoundary"))


def boundary_note(code):
    stages=("not observed","owner","buffer","PCI envelope","opcode or length","port or tag",
            "validated reply","unsupported region GET","firmware error","unsupported command")
    require(type(code) is int and 0<=code<len(stages)<<24 and not code&0xff0000 and
            (not code or code>>24), "Invalid startup boundary")
    # mlan_hostcmd_ids.h. Several opcodes recur on both firmware ports;
    # never infer the port or a command index from this observation.
    names={0x16:"SNMP MIB",0x1e:"RF transmit power",0x20:"RF antenna",0x28:"MAC control",
           0x4d:"MAC address",0x74:"firmware wake method",0x7f:"rate query",0xd6:"rate configuration",
           0xd9:"TX buffer",0xdf:"AMSDU aggregation",0xe4:"power save",0x23a:"WMM",0x242:"channel region",
           0x243:"independent reset configuration"}
    opcode=code&0xffff
    require(code>>24!=7 or opcode==0x242, "Unexpected optional GET")
    label=names.get(opcode,"other" if opcode else "none")
    return f"Last startup boundary: {stages[code>>24]}, local command {opcode:#06x} ({label})."


def failed_start(login,row):
    # Persist the veto first. The one status read publishes cached counters
    # only; it cannot resubmit a command or promote a late success.
    require(stopped(login,record=True), "Missing radio stop record")
    require(login_snapshot()==login,"Changed login after firmware request")
    check_helpers()
    subprocess.run([*ADMIN,TOOL,"--status"],check=True,timeout=10,stdout=subprocess.DEVNULL)
    controllers=registry("-c","MarvellW8897Controller",2)
    print(startup_boundary(row,controllers))
    from fusion_results import record
    record(row,3,controllers[0]["OrchardStartupBoundary"])


def _submit(action,args,login,row,audit):
    if action in GPU:
        started = time.monotonic_ns()
    rc = subprocess.run(args,timeout=90).returncode
    if action in GPU:
        elapsed = time.monotonic_ns()-started
        print(f"GTX helper round trip: {elapsed//1_000_000} ms including process startup; not device time.")
    if rc and not (action in ("inspect-engines","inspect-board") and rc==77):
        raise ValueError("Request not confirmed. Stop; do not retry")
    if action in ("ir-still","measure-clock","clock-status"):
        return rc
    if action in ("attach","start"):
        until = time.monotonic()+15
        while time.monotonic()<until:
            if completed(action,registry("-c","MarvellW8897Controller",2)):
                break
            time.sleep(0.5)
        else:
            if action=="start" and row.get("proof"):
                failed_start(login,row)
            raise ValueError("No radio completion. Stop; do not repeat")
    now,after = observe(login)
    if action=="seal-expired":
        closed=dict(row)
        del closed["ir_deadline"]
        closed.update(camera="sealed",ir=(*row["ir"][:3],"expired"))
        require(audit and now==closed and after==("map-radio",),
                "Expired IR closure not confirmed. Stop; do not start Wi-Fi.")
        print("Unused IR approval closed. No capture. Radio still idle.")
        return 0
    if action=="station-only":
        require(audit and row["gpu"]=="identify" and now=={**row,"gpu":"retired"} and
                after==("map-camera",), "Unused GPU retirement not confirmed. Stop.")
        print("GTX closed for this boot. Camera and radio still idle.")
        return 0
    expected = {"identify":"map-and-release","map-and-release":"inspect-engines",
                "map-camera":"ir-pulse","ir-pulse":"ir-standby","ir-standby":"ir-pattern","ir-pattern":"ir-still",
                "seal-camera":"map-radio","map-radio":"attach","attach":"start","start":"measure-clock",
                "resume-color":"measure-clock"}
    if action in ("inspect-engines","inspect-board"):
        expected[action]=inventory_transition(action,rc,row,now)
    if action=="resume-color":
        require(now["camera"]=="rgb-ready" and now.get("controller")==row["controller"] and
                "resume-color" not in after, "No confirmed station video transition. Stop.")
        if row.get("proof"):
            print("Front and rear color access enabled. No camera opened. IR remains sealed.")
    if action in GPU:
        require(after==(expected[action],), "Ambiguous GTX transition. Stop; do not repeat")
    else:
        require(expected[action] in after, "No exact transition. Stop; do not repeat")
    if now.get("span") and (action in ("inspect-board","start") or
                           (action=="inspect-engines" and now["gpu"]=="released")):
        from fusion_results import record
        record(now,now.get("role_result",0))
    if action=="start" and now.get("roles"):
        print(role_note(now["role_result"],now.get("initial_roles")))
        if audit:
            if row.get("bridge"):
                print("Checking the Apple Wi-Fi preference for the newly published station.")
            else:
                print("No reboot needed for the station checks. Run ./orchard wifi before power-on.")
                print("After the physical check, power-on can turn on the published Apple Wi-Fi port once.")
    if rc:
        require(now["inventory"] in ("init-needed-and-released","unknown-table-and-released"),
                "Unexpected GPU result")
        print("GTX released, NOT initialized or usable. Stop GPU work on this boot.")
    if action not in GPU:
        print("Verified one transition. Check physical display and indicator state before continuing.")
    return rc


def main():
    parser = argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    parser.add_argument("action",nargs="?",choices=ACTIONS)
    parser.add_argument("--stop",action="store_true",help="refuse all further trial actions on this boot")
    args = parser.parse_args()
    if args.stop and args.action:
        parser.error("Use --stop without an action")
    if not args.action:
        # A manual veto can arrive during a request. It cannot interrupt
        # the helper, but it must not be lost to the request's file lock.
        return check(stop=args.stop)
    return attended(args.action)


if __name__=="__main__":
    try:
        raise SystemExit(main())
    except (OSError,KeyError,ValueError,TypeError,subprocess.SubprocessError,plistlib.InvalidFileException) as exc:
        raise SystemExit("Stopped: "+str(exc))
