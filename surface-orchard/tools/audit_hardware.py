#!/usr/bin/env python3
"""Read-only, allowlisted hardware/boot inventory. No serials or credentials."""
import argparse
import datetime
import json
import plistlib
import subprocess
from pathlib import Path


def run(*args):
    return subprocess.check_output(args, timeout=60)


def nodes(tree):
    for node in tree:
        yield node
        yield from nodes(node.get("IORegistryEntryChildren", []))


def registry(class_name):
    return list(nodes(plistlib.loads(run("ioreg", "-a", "-r", "-c", class_name))))


def pci_devices():
    result = []
    for node in registry("IOPCIDevice"):
        if "vendor-id" not in node:
            continue
        item = {"name": node.get("IORegistryEntryName")}
        for key in ("vendor-id", "device-id", "subsystem-vendor-id", "subsystem-id", "class-code"):
            value = node.get(key)
            item[key] = hex(int.from_bytes(value, "little")) if isinstance(value, bytes) else value
        item["children"] = [child.get("IORegistryEntryName") for child in node.get("IORegistryEntryChildren", [])]
        result.append(item)
    return result


def usb_devices():
    keys = ("IORegistryEntryName", "USB Product Name", "USB Vendor Name", "idVendor",
            "idProduct", "bDeviceClass", "bDeviceSubClass", "bDeviceProtocol")
    return [{key: node[key] for key in keys if key in node}
            for node in registry("IOUSBHostDevice")
            if all(key in node for key in ("idVendor", "idProduct", "bDeviceClass"))]


def boot_config(path):
    with path.open("rb") as handle:
        config = plistlib.load(handle)
    acpi = [entry["Path"] for entry in config.get("ACPI", {}).get("Add", []) if entry.get("Enabled")]
    kexts = [entry["BundlePath"] for entry in config.get("Kernel", {}).get("Add", []) if entry.get("Enabled")]
    graphics = config.get("DeviceProperties", {}).get("Add", {}).get("PciRoot(0x0)/Pci(0x2,0x0)", {})
    selected = {key: graphics[key] for key in ("device-id", "AAPL,ig-platform-id", "disable-external-gpu", "model") if key in graphics}
    usb_path = path.parent / "Kexts/USBPorts.kext/Contents/Info.plist"
    ports = {}
    if usb_path.exists():
        with usb_path.open("rb") as handle:
            usb = plistlib.load(handle)
        for name, personality in usb.get("IOKitPersonalities", {}).items():
            ports[name] = personality.get("IOProviderMergeProperties", {}).get("ports", {})
    return {"enabled_acpi": acpi, "enabled_kexts": kexts, "integrated_gpu_properties": selected, "usb_port_map": ports}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--efi-config", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    report = {
        "collected_at": datetime.datetime.now(datetime.timezone.utc).isoformat(),
        "os": run("sw_vers").decode().strip(),
        "cpu": run("sysctl", "-n", "machdep.cpu.brand_string").decode().strip(),
        "pci_devices": pci_devices(),
        "usb_devices": usb_devices(),
    }
    if args.efi_config:
        report["boot_configuration"] = boot_config(args.efi_config)
    text = json.dumps(report, indent=2, default=lambda value: value.hex() if isinstance(value, bytes) else str(value)) + "\n"
    if args.output:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(text)
    else:
        print(text, end="")


if __name__ == "__main__":
    main()
