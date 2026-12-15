"""Read-only preflight or one attended completion of an interrupted binding-12 attach."""
import argparse
import fcntl
import json
import os
from pathlib import Path
import subprocess
import time
from uuid import UUID

from front_frame_on_mount import volumes
import trial_devices as trial
from orchard_postboot import LAB_PASSIVE, ROOT, registry, report, run


def eligible(login, now):
    """Only a previously identified lab with the *passive* endpoint now absent."""
    for item in (login, now):
        cam = trial.ready(item)
        if (item.get("native_revision") != "binding-12" or
                item.get("marvell_build") != "native-binding-trial" or
                item.get("marvell_interface_published") is not False or
                item.get("marvell_bluetooth_usb") is not False or
                item.get("intel_accelerator_attached") is not True or
                item.get("gpu_aperture") != {"state":"not attached", "silicon_verified":False} or
                (cam.get("infrared_id"), cam.get("infrared_light"),
                 cam.get("infrared_pattern")) != ("idle", "idle", "locked")):
            return False
    return (login.get("observation_status") == "complete" and
            login.get("boot_session") == now.get("boot_session") and
            bool(now.get("boot_session")) and
            login.get("lab_trial") == LAB_PASSIVE and login.get("gtx_pci") == "0000:02:00.0" and
            login.get("native_gate") == "waiting" and login.get("marvell_controller_attached") is False and
            now.get("lab_trial") == "GTX not confirmed under RP05" and
            now.get("gtx_pci") == "no PCI 10de:1c20 enumerated under the Surface base bridge" and
            now.get("front_camera_trial") == login.get("front_camera_trial") and
            now.get("native_gate") == "matching" and now.get("marvell_controller_attached") is True)


def bridge(roots, number):
    if len(roots) != 1:
        raise ValueError("Ambiguous PCI root")
    root, = roots
    children = root.get("IORegistryEntryChildren", [])
    if (root.get("IOObjectClass") != "IOPCIDevice" or
            root.get("IORegistryEntryName") != f"RP0{number+1}" or
            root.get("pcidebug") != ("0:28:0(1:1)" if number == 0 else "0:28:4(2:2)") or
            root.get("vendor-id") != b"\x86\x80\0\0" or
            root.get("device-id") != (0x9d10+number).to_bytes(4,"little") or
            len(children) != 1 or children[0].get("IOObjectClass") != "IOPCI2PCIBridge"):
        raise ValueError("Unexpected PCI bridge")
    return root, children[0]


def identity(data, rp01, rp05, controllers):
    network, wireless = bridge(rp01, 0)
    base, graphics = bridge(rp05, 4)
    devices = wireless.get("IORegistryEntryChildren", [])
    if (graphics.get("IORegistryEntryChildren", []) != [] or
            trial.station_phase(data, devices, controllers) != "controller attached; firmware bands absent" or
            network.get("IOPCIExpressLinkStatus") != 0x7011 or
            devices[0].get("IOPCIExpressLinkStatus") != 0x1011):
        raise ValueError("Station or PCI branch changed")
    radio, = devices
    functions = radio.get("IORegistryEntryChildren", [])
    if len(functions) != 2:
        raise ValueError("Unexpected radio child")
    gate, = [n for n in functions if n.get("IOObjectClass")=="OrchardNativeGate"]
    card, = [n for n in functions if n.get("IOObjectClass")=="MarvellW8897Controller"]
    nodes = (base, graphics, network, wireless, radio, gate, card)
    ids = tuple(node.get("IORegistryEntryID") for node in nodes)
    if (any(type(i) is not int or i<=0 for i in ids) or len(set(ids)) != len(ids) or
            any(node.get("IOServiceBusyState") != 0 for node in nodes) or
            any(node.get("IOPowerManagement", {}).get("CurrentPowerState") != 2 for node in nodes[:5])):
        raise ValueError("Missing, busy or changed PCI owner")
    return ids


def inspect():
    src = ROOT/"private/last-trial-login.json"
    if src.is_symlink() or src.stat().st_uid != os.getuid() or src.stat().st_mode & 0o077:
        raise ValueError("Not the private login record")
    data = report()
    if not eligible(json.loads(src.read_bytes()), data):
        raise ValueError("Not the same interrupted binding-12 boot")
    args = run("/usr/sbin/sysctl","-n","kern.bootargs").split()
    if ([v for v in args if v.startswith(b"dart=")] != [b"dart=0"] or registry("-c","IOMapper",1) or
            run("/usr/bin/pmset","-g","stats").splitlines() !=
            [b"Sleep Count:0", b"Dark Wake Count:0", b"User Wake Count:0"]):
        raise ValueError("Mapper or sleep state changed")
    if (not trial.route_present() or not trial.camera_wiring() or
            registry("-c","OrchardFrontVideoClient",1) or not volumes()):
        raise ValueError("Need recovery media, independent en1 and idle cameras")
    for path in (trial.RECOVERY_ATTACH, trial.TOOL, trial.IMAGE):
        if path.is_symlink() or trial.digest(path) != trial.PINS[path]:
            raise ValueError("Unexpected helper or firmware")
    ids = identity(data, registry("-n","RP01",5), registry("-n","RP05",5),
                   trial.station_snapshot(data))
    marker = ROOT/"private"/("station-attempt-"+str(UUID(data["boot_session"])))
    if marker.exists() or marker.is_symlink():
        raise ValueError("Already consumed. Inspect only; never retry.")
    return marker, ids


def complete(start):
    marker, ids = inspect()
    admin = ["/usr/bin/sudo","-n","--",trial.TOOL]
    if start:
        status = subprocess.check_output([*admin,"--status"],text=True,timeout=10)
        if status.split() != ["registered=0","initComplete=0","initStatus=0","hwSpecStatus=0",
                              "lastEvent=0x0","eventCount=0"]:
            raise ValueError("Core not pristine. No startup.")
    if inspect() != (marker, ids):
        raise ValueError("Registry or boot changed during inspection")
    if not start:
        print("Two matching station-only observations. No firmware request.")
        return
    # Even a timeout or lost terminal consumes this operation.
    with marker.open("xb") as record:
        record.write(b"start requested; completion not implied\n")
        record.flush()
        os.fsync(record.fileno())
    subprocess.run([*admin,"--start-core",trial.IMAGE],check=True,timeout=90)
    end = time.monotonic()+15
    while time.monotonic()<end:
        nodes = registry("-c","MarvellW8897Controller",2)
        if trial.completed("start",nodes):
            current = trial.station_snapshot(report())
            if (not trial.completed("start",current) or current[0].get("IORegistryEntryID") != ids[-1] or
                    not trial.route_present()):
                raise ValueError("Post-start identity changed. Do not repeat.")
            print("Observed station port; link and traffic not yet checked.")
            return
        time.sleep(0.5)
    raise ValueError("Completion uncertain. Do not retry.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    parser.add_argument("--attended-start", action="store_true")
    opts = parser.parse_args()
    if not os.getuid():
        raise SystemExit("Run as the desktop user")
    try:
        with Path(trial.__file__).open("rb") as lock:
            fcntl.flock(lock,fcntl.LOCK_EX | fcntl.LOCK_NB)
            complete(opts.attended_start)
    except (OSError,ValueError,subprocess.SubprocessError) as error:
        raise SystemExit("No further requests: "+str(error))
