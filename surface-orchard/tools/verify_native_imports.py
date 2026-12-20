"""Compare the actual linked Wi-Fi kext's imports to 24G720's kernel collections."""
import argparse
from pathlib import Path
import plistlib
import re
import subprocess

from native_layout import verify_layout


def check_symbols(required, report, libraries):
    found = {}
    for line in report.splitlines():
        match = re.fullmatch(r"\s*(\S+) in /System/Library/KernelCollections/"
                             r"(?:Boot|System)KernelExtensions\.kc: (\S+) \(([^)]+)\)\s*", line)
        if not match:
            continue
        name, owner, version = match.groups()
        if name in found:
            raise ValueError("Ambiguous symbol: "+name)
        # Existing MLAN shutdown fence, also used by the normal USB-tested kext.
        if owner == "com.apple.kpi.private":
            if name != "_thread_call_cancel_wait" or version != "24.6.0":
                raise ValueError("Unexpected private dependency: "+name)
        elif owner not in libraries:
            raise ValueError("Undeclared provider: "+owner)
        if owner == "com.apple.iokit.IO80211Family" and version != "1200.13.1":
            raise ValueError("Unqualified Wi-Fi family version")
        found[name] = owner
    if not required or set(found) != required:
        raise ValueError("Import mismatch: "+", ".join(sorted(set(found)^required)[:10]))
    for name in ("com.apple.iokit.IO80211Family","com.apple.iokit.IOSkywalkFamily",
                 "com.apple.driver.corecapture"):
        if name not in found.values():
            raise ValueError("Missing Wi-Fi provider: "+name)
    return len(found)


def check_personalities(info, *, mapped=False, clock=False, fusion=False, roles=False, peer=False, independent=False):
    if independent and not peer:
        raise ValueError("Automatic mapped startup requires the independent peer build")
    if peer and not roles:
        raise ValueError("A peer requires the reviewed secondary owner")
    if roles and not fusion:
        raise ValueError("Role survey requires the combined station")
    if fusion and not clock:
        raise ValueError("Combined trial requires the clock build")
    if clock and not mapped:
        raise ValueError("Clock trial requires the device mapper")
    drivers=info["IOKitPersonalities"]
    station=drivers["MarvellW8897-PCIe"]
    gate=drivers["OrchardNativeGate"]
    marker={"orchard,native-wifi-trial":b"\x01"}
    if mapped:
        marker["orchard,station-mapped"]=b"\x01"
    if clock:
        marker["orchard,station-clock"]=b"\x01"
    if fusion:
        marker["orchard,fusion"]=b"\x01"
    if roles:
        marker["orchard,station-roles"]=b"\x01"
    if peer:
        marker["orchard,peer-home"]=b"\x01"
    if independent:
        marker["orchard,independent-station"]=b"\x01"
    # IOPCIFamily looks up the property by presence; false isn't absence.
    if ((fusion and gate.get("IOPCIUseDeviceMapper") is not True) or
            (not fusion and "IOPCIUseDeviceMapper" in gate) or
            (mapped and station.get("IOPCIUseDeviceMapper") is not True) or
            (not mapped and "IOPCIUseDeviceMapper" in station)):
        raise ValueError("Unexpected PCI mapper selection")
    if (len(drivers)!=2 or info["CFBundleIdentifier"]!="brainworks.driver.MarvellW8897" or
            station["IOPropertyMatch"]!={**marker,"orchard,native-wifi-ready":b"\x01"} or
            station["IOClass"]!="MarvellW8897Controller" or station["MarvellAutoStart"] is not independent or
            gate["IOPropertyMatch"]!=marker or gate["IOClass"]!="OrchardNativeGate" or
            any(d["IOPCIPrimaryMatch"]!="0x2b3811ab" or d["IOProviderClass"]!="IOPCIDevice"
                for d in drivers.values())):
        raise ValueError("Wrong Wi-Fi gate, startup mode or PCI match")


def verify(bundle, *, archived=False, mapped=False, clock=False, fusion=False, roles=False, peer=False, independent=False):
    if subprocess.check_output(["/usr/bin/sw_vers","-buildVersion"],text=True).strip()!="24G720":
        raise ValueError("Can qualify only on the recorded macOS build")
    if archived and mapped:
        raise ValueError("There is no archived mapped station")
    info=plistlib.loads((bundle/"Contents/Info.plist").read_bytes())
    check_personalities(info, mapped=mapped, clock=clock, fusion=fusion, roles=roles, peer=peer,
                        independent=independent)
    binary=bundle/"Contents/MacOS/MarvellW8897Kext"
    required=set(subprocess.check_output(["/usr/bin/xcrun","nm","-ju",binary],text=True).splitlines())
    raw=subprocess.check_output(["/usr/bin/kmutil","libraries","-a","x86_64","-p",bundle],
                                text=True,stderr=subprocess.STDOUT,timeout=300)
    count = check_symbols(required,raw,info["OSBundleLibraries"])
    local, inherited = verify_layout(binary, archived=archived, mapped=mapped)
    print(f"Matched nine class sizes, {local} local and {inherited} inherited virtual slots.")
    if not archived:
        print("Matched 11 station events, scan limits, beacon consumer and station message sizes.")
    return count


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bundle",type=Path)
    parser.add_argument("--mapped", action="store_true")
    parser.add_argument("--clock", action="store_true")
    parser.add_argument("--fusion", action="store_true")
    parser.add_argument("--roles", action="store_true")
    args=parser.parse_args()
    count=verify(args.bundle, mapped=args.mapped, clock=args.clock, fusion=args.fusion, roles=args.roles)
    print(f"Matched all {count} native Wi-Fi imports. No runtime or hardware test.")
