"""Read-only USB and launchd health, independent of Bluetooth client APIs."""
from dataclasses import dataclass
import re
import time

from orchard_postboot import registry, report, run
from fusion_state import profile_name, UNKNOWN_PROFILE


@dataclass(frozen=True)
class Service:
    runs: int
    pid: int
    running: bool
    failed: bool


def parse(text):
    # Do not confuse nested event sources with the service itself. Never
    # include raw launchd output, user IDs or peer names in diagnostics.
    lines=text.splitlines()
    if not lines or lines[0]!="system/com.apple.bluetoothd = {":
        raise ValueError("Unexpected Bluetooth service")

    def field(key):
        found=[line[len(key)+4:] for line in lines if line.startswith("\t"+key+" = ")]
        if len(found)>1:
            raise ValueError("Ambiguous Bluetooth service")
        return found[0] if found else ""

    state,runs,pid,code=map(field,("state","runs","pid","last exit code"))
    terminated=field("last terminating signal")
    if (not state or not re.fullmatch(r"[0-9]{1,10}",runs) or
            (pid and not re.fullmatch(r"[1-9][0-9]{0,9}",pid)) or
            (state=="running" and (not pid or not int(runs)))):
        raise ValueError("Incomplete Bluetooth service counters")
    failed = bool(re.fullmatch(r"-?[1-9][0-9]*",code) or re.search(r": [1-9][0-9]*$",terminated))
    return Service(int(runs),int(pid or 0),state=="running",failed)


@dataclass(frozen=True)
class Combined:
    profile: str
    phase: str
    step: str

    def note(self):
        if self.phase=="auto":
            return "Automatic station boot: check AC and native station status. Do not repeat firmware startup."
        if self.phase=="stopped":
            return "Combined trial stopped for this boot. Do not start the radio. Use normal macOS for Bluetooth."
        if self.profile==UNKNOWN_PROFILE or self.phase not in ("waiting","manual"):
            return "Combined trial unconfirmed. No Bluetooth controller or firmware state inferred."
        if self.step in ("identify","map-and-release","inspect-engines","inspect-board",
                         "map-camera","ir-pulse","ir-standby","ir-pattern","ir-still",
                         "seal-camera","seal-expired","map-radio","attach","start"):
            return self.profile+": Bluetooth USB waits for manual Marvell firmware. Normal macOS starts it automatically."
        if self.step=="measure-clock":
            return self.profile+": Wi-Fi controller published but Bluetooth USB missing. Do not repeat firmware startup."
        return "Combined radio phase unconfirmed. No Bluetooth controller inferred."


def sample():
    row=report()
    profile=row["compute_trial"]
    if "fusion_trial" in row:
        profile=Combined(profile_name(row),row["fusion_trial"],row.get("fusion_next",""))
    return (row["boot_session"],profile,row["marvell_bluetooth_usb"],
            parse(run("/bin/launchctl","print","system/com.apple.bluetoothd").decode()))


def hci_connected():
    """IORegistry evidence only. Never query bluetoothd or infer controller power."""
    nodes = registry("-c", "IOBluetoothHCIController", 1)
    return (isinstance(nodes, list) and len(nodes) == 1 and isinstance(nodes[0], dict)
            and nodes[0].get("IOObjectClass") == "IOBluetoothHCIController"
            and nodes[0].get("CFBundleIdentifier") == "com.apple.iokit.IOBluetoothFamily"
            and nodes[0].get("BluetoothTransportConnected") is True)


def controller():
    """Explicit power check. Never start firmware or toggle a Bluetooth device."""
    from check_airdrop import powered_controller, registry
    from surface_bluetooth import KNOWN, LABELS, interfaces, legacy_label, port_identity, selection
    ports=lambda: registry("-c","AppleUSBHostPort",3)
    snapshot=ports()
    before=selection(snapshot)
    print("Surface USB HCI match:",before)
    if before not in KNOWN:
        return 77
    if before in ("composite", *LABELS):
        label = legacy_label(snapshot, registry("-c","IOUSBDevice",1))
        print("HS06 legacy USB label:", label)
        if before in ("host", "port") and (label != LABELS[before] or not port_identity(snapshot)):
            print("HS06 compatibility not confirmed. No power query.")
            return 77
    power=powered_controller(diagnostic=True)
    after=ports()
    if selection(after)!=before:
        print("USB match changed during the power check.")
        return 77
    if before in ("host", "port"):
        if (legacy_label(after, registry("-c","IOUSBDevice",1)) != LABELS[before] or
                port_identity(snapshot) != port_identity(after)):
            print("HS06 USB identities changed during the power check.")
            return 77
    print("Marvell USB interfaces:",interfaces(after))
    print("Built-in Bluetooth USB powered:", "yes" if power else "not confirmed")
    return 0 if power else 77


def observe(seconds):
    if type(seconds) is not int or not 0<=seconds<=120:
        raise ValueError("Use a Bluetooth sample window from 0 to 120 seconds")
    boot,profile,usb,service=sample()
    print("Marvell Bluetooth USB:", "visible" if usb else "not visible")
    print("Bluetooth service launches:",service.runs,"running:",service.running)
    if profile and not usb:
        if isinstance(profile,Combined):
            print(profile.note())
        else:
            print("The compute trial omits Marvell firmware. Ordinary macOS is the Bluetooth profile.")
    if not seconds:
        print("Single observation. Use --seconds 45 to check for repeated launches.")
        return 0 if usb and service.running else 77
    time.sleep(seconds)
    later,mode,present,after=sample()
    if not boot or later!=boot or mode!=profile or after.runs<service.runs:
        print("Boot or service changed. Cannot compare.")
        return 77
    launches=after.runs-service.runs
    print("Additional launches:",launches,"prior nonzero exit or signal:",after.failed)
    if launches>=2:
        print("Repeated Bluetooth service launches observed. Cause and effect on lag are unconfirmed.")
        return 2
    if launches or not usb or not present or not service.running or not after.running or service.pid!=after.pid:
        print("No stable Marvell Bluetooth service confirmed.")
        return 77
    print("USB present at both checks, same service process. Not a pairing or playback test.")
    return 0
