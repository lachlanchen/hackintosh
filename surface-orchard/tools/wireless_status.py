"""Read-only macOS observations; never infer a working radio or AirDrop from a name."""
import json
import plistlib
import subprocess

from audit_hardware import nodes, registry
from surface_bluetooth import physical_or_marked


def report(pci, usb, interfaces, details=()):
    roots = [n for n in pci if n.get("vendor-id") == (0x11ab).to_bytes(4, "little")
             and n.get("device-id") == (0x2b38).to_bytes(4, "little")]
    subtree = list(nodes(roots))
    drivers = [n for n in subtree if n.get("IOObjectClass") == "MarvellW8897Controller"]
    by_id = {n["IORegistryEntryID"]: n for n in details if "IORegistryEntryID" in n}
    props = [by_id.get(n.get("IORegistryEntryID"), n) for n in drivers]
    radios = [n for n in usb if physical_or_marked(n)]
    names = {n.get(key) for n in subtree for key in ("IOBSDName", "BSD Name")
             if isinstance(n.get(key), str)}
    return {
        "marvell_pci_visible": bool(roots),
        "experimental_driver_attached": bool(drivers),
        # This is a snapshot from attach, not a live firmware readiness flag.
        "bringup_stage": [n["MarvellBringupStage"] for n in props
                          if isinstance(n.get("MarvellBringupStage"), str)],
        "marvell_bt_usb_visible": bool(radios),
        "bluetoothd_opened_marvell": any(n.get("IORegistryEntryName") == "bluetoothd"
                                         for n in nodes(radios)),
        "awdl0_on_system": "awdl0" in interfaces,
        "awdl0_in_marvell_registry_subtree": "awdl0" in names,
        "airdrop_transfer_tested": False,
    }


if __name__ == "__main__":
    interfaces = subprocess.check_output(["/sbin/ifconfig", "-l"], text=True, timeout=10).split()
    raw = subprocess.check_output(["/usr/sbin/ioreg", "-a", "-l", "-r", "-d1", "-c",
                                   "MarvellW8897Controller"], timeout=10)
    print(json.dumps(report(registry("IOPCIDevice"), registry("IOUSBHostDevice"), interfaces,
                            plistlib.loads(raw) if raw.strip() else []), indent=2))
