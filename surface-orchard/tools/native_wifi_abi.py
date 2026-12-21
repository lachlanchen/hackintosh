"""Generate typed Sequoia Wi-Fi overrides from Clang's AST, not a guessed vtable."""
import argparse
import json
from pathlib import Path
import plistlib
import re
import sys

HANDLERS = frozenset((
    "getCHANNEL", "getRSSI", "getOP_MODE", "getHW_ADDR", "getSUPPORTED_CHANNELS",
    "getHW_SUPPORTED_CHANNELS", "getCHANNELS_INFO", "getWCL_CHANNELS_INFO", "getWCL_BSS_INFO",
    "setWCL_SCAN_REQ", "setWCL_SCAN_ABORT", "setWCL_ASSOCIATE", "setWCL_JOIN_ABORT",
    "setWCL_LEAVE_NETWORK", "setWCL_LINK_UP_DONE",
))


JOIN_HANDLERS = HANDLERS | {"getWCL_LOW_LATENCY_INFO", "getWCL_EXTENDED_BSS_INFO",
                           "setWCL_LINK_STATE_UPDATE", "setWCL_UPDATE_FAST_LANE"}


def protocol_methods(ast, family, count):
    if (ast.get("kind") != "CXXRecordDecl" or ast.get("name") != family
            or not ast.get("completeDefinition")):
        raise ValueError("Missing "+family+" definition")
    methods = {}
    for decl in ast["inner"]:
        if not decl.get("pure"):
            continue
        name = decl["name"]
        signature = re.fullmatch(r"IOReturn \(((?:[A-Za-z_][A-Za-z0-9_]*|unsigned int) \*)\)",
                                 decl["type"]["qualType"])
        if (decl["kind"] != "CXXMethodDecl" or not decl.get("virtual") or
                not re.fullmatch(r"(get|set)[A-Z0-9_]+", name) or name in methods or not signature):
            raise ValueError("Unexpected Wi-Fi method: " + name)
        methods[name] = f"IOReturn {name}({signature[1]}) override"
    if len(methods) != count:
        raise ValueError("Unexpected Apple Wi-Fi protocol version")
    return methods


def declarations(ast, handlers=HANDLERS):
    methods = protocol_methods(ast, "IO80211InfraProtocol", 190)
    if not handlers <= methods.keys():
        raise ValueError("Unexpected Apple Wi-Fi protocol version")
    lines = [stem + (";" if name in handlers else " { return kIOReturnUnsupported; }")
             for name, stem in methods.items()]
    return "\n".join(lines) + "\n"


def peer_unsupported(ast, *, setup=False):
    methods = protocol_methods(ast, "IO80211AWDLProtocol", 63)
    pairs = {action+"AWDL_"+key for action in ("get", "set") for key in (
        "SYNC_PARAMS", "SYNC_ENABLED", "MASTER_CHANNEL", "SYNC_STATE", "PRESENCE_MODE",
        "SYNCHRONIZATION_CHANNEL_SEQUENCE")}
    pairs.update(("setAWDL_SYNC_FRAME_TEMPLATE", "setAWDL_OOB_REQUEST", "setAWDL_OOB_AUTO_REQUEST"))
    if setup:
        from peer_setup import HANDLERS
        pairs.update(HANDLERS)
    if not pairs <= methods.keys():
        raise ValueError("Missing AWDL timing controls")
    lines = [stem + " { return kIOReturnUnsupported; }"
             for name, stem in methods.items() if name not in pairs]
    return "\n".join(lines) + "\n"


def native_plist(info, *, mapped=False, clock=False, fusion=False):
    if fusion and not clock:
        raise ValueError("Combined trial requires the clock build")
    if clock and not mapped:
        raise ValueError("Clock measurement requires the manual mapper trial")
    card = info["IOKitPersonalities"]["MarvellW8897-PCIe"]
    if (card["IOPCIPrimaryMatch"] != "0x2b3811ab" or card["MarvellAutoStart"] is not False
            or card["IOProviderClass"] != "IOPCIDevice" or "IONameMatch" in card
            or "IOPCIUseDeviceMapper" in card or "OrchardNativeGate" in info["IOKitPersonalities"]):
        raise ValueError("Not the guarded Marvell station driver")
    card["IONetworkRootType"] = "airport"
    card["IOResourceMatch"] = "IOBSD"
    marker = {"orchard,native-wifi-trial": b"\1"}
    if mapped:
        marker["orchard,station-mapped"] = b"\1"
        card["IOPCIUseDeviceMapper"] = True
    if clock:
        marker["orchard,station-clock"] = b"\1"
    if fusion:
        marker["orchard,fusion"] = b"\1"
    card["IOPropertyMatch"] = {**marker, "orchard,native-wifi-ready": b"\1"}
    info["IOKitPersonalities"]["OrchardNativeGate"] = {
        "CFBundleIdentifier": card["CFBundleIdentifier"],
        "IOClass": "OrchardNativeGate", "IOProviderClass": "IOPCIDevice",
        "IOPCIPrimaryMatch": card["IOPCIPrimaryMatch"], "IOPropertyMatch": marker,
        "IOMatchCategory": "OrchardNativeGate", "IOResourceMatch": "IOBSD",
    }
    info["OSBundleLibraries"].update({
        "com.apple.driver.corecapture": "1.0.0",
        "com.apple.iokit.IO80211Family": "1200.13.1",
        "com.apple.iokit.IOSkywalkFamily": "1.0",
    })
    if fusion:
        info["IOKitPersonalities"]["OrchardNativeGate"]["IOPCIUseDeviceMapper"] = True
    return info


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path)
    parser.add_argument("--plist", type=Path)
    parser.add_argument("--join", action="store_true", help="Generate the isolated station join interface")
    parser.add_argument("--mapped", action="store_true", help="Require a distinct manual device-mapper marker")
    parser.add_argument("--clock", action="store_true", help="Require the separate station clock marker")
    parser.add_argument("--fusion", action="store_true", help="Require a separate host mapping before attach")
    args = parser.parse_args()
    if args.clock and not args.mapped:
        parser.error("--clock requires --mapped")
    if args.mapped and not (args.join and args.plist):
        parser.error("--mapped requires --join and --plist")
    handlers = JOIN_HANDLERS if args.join else HANDLERS
    contents = declarations(json.load(sys.stdin), handlers)
    with args.out.open("x") as output:
        output.write(contents)
    if args.plist:
        source = native_plist(plistlib.loads(args.plist.read_bytes()), mapped=args.mapped,
                              clock=args.clock, fusion=args.fusion)
        args.plist.write_bytes(plistlib.dumps(source))
    print(f"Sequoia Wi-Fi: {len(handlers)} declared handlers; other requests explicitly unsupported.")
