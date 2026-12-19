#!/usr/bin/env python3
"""Artifact checks only: these do not exercise DMA, radio, or kernel lifecycle."""
import argparse
import hashlib
import json
import plistlib
import re
import subprocess
from pathlib import Path


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def stack_frames(paths, expected):
    check(len(paths) == len(expected) and {p.stem for p in paths} == expected,
          "Missing, extra or duplicate stack report")
    frames = []
    for path in paths:
        check(not path.is_symlink() and path.is_file(), "Invalid stack report")
        lines = path.read_text().splitlines()
        check(bool(lines), f"Empty stack report: {path.name}")
        for line in lines:
            fields = line.split("\t")
            check(len(fields) == 3 and fields[2] == "static" and fields[1].isascii() and fields[1].isdigit(),
                  f"Unexpected stack report: {path.name}")
            symbol = fields[0].rsplit(":", 1)[-1]
            size = int(fields[1])
            check(symbol and size <= 2048, f"Missing function or excessive stack frame in {path.name}")
            frames.append((symbol, size))
    return frames


def check_stack(source, objects, *, buffer=False, mapped=False, clock=False, fusion=False,
                receipt=False, roles=False, lease=False, pmu=False, handoff=False, owner=False, mirror=False, span=False, proof=False, dock=False):
    cpp = stack_frames(list((source/"build/xcode/Build/Intermediates.noindex").rglob("*.su")),
                       {"MarvellW8897"+name for name in ("Controller", "FirmwareProtocol", "Bringup",
                        "MlanHost", "Debug", "Transport", "UserClient", "PciBars")})
    core = stack_frames(list((source/"build/mlan-core").glob("*.su")), {p.stem for p in objects})
    check(not fusion or clock, "Combined station needs the clock build")
    check(not receipt or fusion, "Receipt sampling needs the combined station")
    check(not roles or receipt, "Role survey requires the receipt build")
    check(not lease or roles, "Direct mapper trial requires the role survey")
    check(not pmu or lease, "Board PMU survey requires the retained mapper")
    check(not handoff or pmu, "Handoff requires the retained survey build")
    check(not owner or handoff, "Station owner requires the retained handoff")
    check(not mirror or owner, "Station selection requires the live owner")
    if proof:
        for name in ("orchard_start_note","orchard_region_unsupported"):
            check([n for symbol,n in core if symbol==name]==[8], "Recheck startup helper frame")
        check([n for symbol,n in cpp if "20MarvellW8897MlanHost9getStatus" in symbol]==[168],
              "Recheck role readback frame")
    if span:
        check(mirror and [n for symbol,n in cpp if "13mapDeviceBars" in symbol]==[120],
              "Recheck station BAR mapping frame")
    if owner:
        check([n for symbol,n in cpp if "11mapperOwner" in symbol]==[40],"Recheck PCI owner frame")
    check(len(cpp) == (582 if owner else 581 if handoff else 577 if lease else 576 if roles else 573 if receipt else 571 if fusion else 561 if clock else
                       554 if mapped else 532 if buffer else 528)
          and len(core) == (903 if dock else 897 if proof else 895 if roles else 865 if receipt else 862 if clock else 859),
          "Recheck compiled station function coverage")
    if dock:
        for worker,expected in (("local_role_set",[8]),("role_request",[40]),("secondary_address",[24]),
                                ("data_current",[56]*3),("current",[8]*4)):
            frames=[size for name,size in core if name=="orchard_"+worker]
            check(proof and frames==expected,"Review local role worker: "+worker)
    if handoff:
        client="P9IOService" if owner else ""
        for name,size in (("_ZL12handoffRadioP11IOPCIDevice"+client,56 if mirror else 40),
                          ("_ZN12_GLOBAL__N_112surfaceRadioEP11IOPCIDeviceb"+client,88 if mirror else 72),
                          ("_ZN17OrchardNativeGate8retainedER11IOPCIDeviceb",56),
                          ("_ZN7orchard6fusion10RadioPhase11claimMappedEyy",8),
                          ("_ZNK7orchard6fusion10RadioPhase6mappedEyyb",8)):
            check([n for symbol,n in cpp if symbol==name]==[size], f"Recheck station handoff frame: {name}")
    if lease:
        # Only the retained-mapper build has this comparison and two-argument parent check.
        for name, size in (("_ZNK7orchard11DomainLeaseI8IOMapperE4sameERS1_", 24),
                           ("_ZN17OrchardNativeGate8parentIDER11IOPCIDeviceb", 56),
                           ("_ZN7orchard5radio8exerciseINS0_12_GLOBAL__N_15OwnerEEENS0_6ResultERT_", 456)):
            check([n for symbol,n in cpp if symbol == name] == [size], f"Recheck lease frame: {name}")
    if roles:
        for key in ("13roleConfirmed","12roleFinished","12completionHw","14completionInit",
                    "16networkCallFired","20orchard_role_history"):
            sizes=[size for symbol,size in cpp if key in symbol]
            check(len(sizes)==1 and 0<sizes[0]<=128, f"Recheck role host budget: {key}")
        for name in ("host_secondary_start","host_secondary_return","secondary_complete",
                     "secondary_idle","secondary_current","secondary_issue","port_locks","role_live"):
            sizes=[size for symbol,size in core if symbol=="orchard_"+name]
            expected=2 if name=="role_live" else 1  # PCI receipt and MLAN dispatch
            check(len(sizes)==expected and all(0<n<=96 for n in sizes),
                  f"Recheck role worker budget: {name}")
    if receipt:
        for rows, name in ((cpp, "_ZN20MarvellW8897MlanHost14stationReceiptEPNS_7ContextEbRA5_y"),
                           (cpp, "_ZN20MarvellW8897MlanHost12_GLOBAL__N_112receiptOwnerEPvPj"),
                           (core, "wlan_process_pcie_int_status_ext"), (core, "orchard_rx_observe"),
                           (core, "orchard_rx_kind"), (core, "orchard_rx_timestamp")):
            sizes = [size for symbol, size in rows if symbol == name]
            check(len(sizes)==1 and 0 < sizes[0] <= 128, f"Recheck station receipt budget: {name}")
    if fusion:
        for key in ("10companions", "13willTerminate", "21powerStateDidChangeTo",
                    "22powerStateWillChangeTo", "4stop", "8checkMap", "8parentID"):
            sizes = [size for symbol, size in cpp if symbol.startswith("_ZN17OrchardNativeGate"+key)]
            if lease and key == "10companions":
                # Includes the extra path, power-drain and domain-policy checks.
                check(sizes == [184 if pmu else 136], "Recheck direct mapper companion frame")
            else:
                check(len(sizes) == 1 and 0 < sizes[0] <= 128, f"Recheck combined gate budget: {key}")
        entries = [size for symbol, size in cpp if symbol.startswith("_ZN7orchard6fusion")
                   or symbol.startswith("_ZZN17OrchardNativeGate10companions")]
        check(len(entries) == (5 if owner else 4 if handoff else 3) and all(0 < size <= 128 for size in entries),
              "Combined handoff budget")
    if clock:
        check(mapped, "The station clock client needs a retained device mapper")
        for key, count in (("15stationTimebase", 2), ("10clockOwner", 1), ("15clockGeneration", 1),
                           ("sReportStationClock", 1), ("sMeasureStationClock", 1), ("11clockCaller", 1)):
            sizes = [size for symbol, size in cpp if key in symbol]
            check(len(sizes) == count and all(0 < size <= 128 for size in sizes),
                  f"Recheck station timebase budget: {key}")
        for key in ("mlan_main_process", "wlan_cmd_get_tsf", "wlan_ret_get_tsf",
                    "orchard_tsf_link", "orchard_tsf_compare", "orchard_command_envelope"):
            sizes = [size for symbol, size in core if key == symbol]
            check(bool(sizes) and all(0 < size <= 128 for size in sizes),
                  f"Recheck MLAN clock budget: {key}")
    if buffer or mapped:
        for key in ("11stationSpan", "11mapCallback", "13unmapCallback", "15receiveCallback",
                    "11takeMapping", "12syncMappedIn", "16allocDmaCallback"):
            sizes = [size for symbol, size in cpp if key in symbol]
            check(len(sizes) == (2 if key == "11stationSpan" else 1) and
                  all(0 < size <= 128 for size in sizes), f"Recheck mapping budget: {key}")
    if mapped:
        for key in ("13StationDomain4bind", "13StationDomain7current", "13StationDomain7decoded",
                    "13StationDomain6decode", "13StationDomain6detach", "13StationDomain3arm",
                    "13StationDomain7quiesce", "13StationDomain5owned",
                    "13releaseDomain", "13createMapping", "14releaseMapping", "15syncDmaCallback",
                    "13willTerminate", "22powerStateWillChangeTo", "21powerStateDidChangeTo",
                    "5radio7qualify"):
            sizes = [size for symbol, size in cpp if key in symbol]
            doubled = key == "13StationDomain7current" or (fusion and key in
                        ("13willTerminate", "22powerStateWillChangeTo", "21powerStateDidChangeTo"))
            check(len(sizes) == (2 if doubled else 1) and
                  all(0 < size <= 128 for size in sizes), f"Recheck mapper budget: {key}")
    for key in ("16connectCallFired", "6upload"):
        sizes = [size for symbol, size in cpp if key in symbol]
        check(len(sizes) == 1 and 0 < sizes[0] <= 512, f"Recheck scratch budget: {key}")
    return {name: {"static_frames": len(rows), "largest_bytes": max(n for _, n in rows)}
            for name, rows in (("cpp", cpp), ("mlan", core))}


def check_board_variant(binary, pmu, *, audit=False, handoff=False, owner=False, mirror=False, span=False, proof=False, step=False, bridge=False, dock=False):
    check(not span or mirror, "Physical BAR check requires mapped selection")
    check(not mirror or owner, "Mapped selection requires station ownership")
    check(not owner or handoff, "Ownership check requires the retained handoff")
    check(not handoff or audit, "Handoff requires the audit build")
    check(not audit or pmu, "Audit requires the PMU release gate")
    shared = (b"direct-survey-v1", b"twelve-direct-and-released",
              b"OrchardPmuResult", b"orchard,gp106-pmu-trial")
    old = (b"board-v1", b"direct-retain-v1")
    survey = (b"board-pmu-v1",)
    audited = (b"board-audit-v1", b"orchard,gp106-audit-trial", b"unused-and-retired",
               b"OrchardBoardStep", b"OrchardBoardTransaction", b"OrchardBoardFault", b"OrchardBoardCleanup")
    check(not proof or span, "Startup review requires physical BAR matching")
    wanted = shared + (audited if audit else survey) if pmu else old
    def contains(key):
        return key+b"\x00" in binary
    check(not step or proof, "Paired defaults require the startup boundary")
    check(not bridge or step, "Antenna plan requires station defaults")
    check(not dock or bridge, "Local readback requires paired startup")
    check(contains(b"local-v1")==dock and contains(b"OrchardInitialRoles")==dock and
          contains(b"readback-v4")==bool(bridge and not dock) and contains(b"readback-v3")==bool(step and not bridge)
          and contains(b"readback-v2")==bool(proof and not step)
          and contains(b"OrchardStartupBoundary")==proof
          and (not proof or not contains(b"readback-v1")), "Unexpected startup review")
    check(contains(b"OrchardRadioHandoff")==handoff and contains(b"lease-v1")==(handoff and not owner)
          and contains(b"owner-v2")==(owner and not mirror) and contains(b"selection-v3")==(mirror and not span)
          and contains(b"span-v4")==span and (not span or not contains(b"register-descriptor")),
          "Wrong retained station handoff policy")
    check(all(contains(k)==(k in wanted) for k in shared+old+survey+audited), "Wrong combined board gate")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    profile = parser.add_mutually_exclusive_group()
    profile.add_argument("--stack", action="store_true", help="check the binding-14 build reports")
    profile.add_argument("--buffer", action="store_true", help="check the binding-15 build reports")
    profile.add_argument("--mapped", action="store_true", help="check the device-mapped station reports")
    profile.add_argument("--clock", action="store_true", help="check the device-mapped station clock trial")
    profile.add_argument("--fusion", action="store_true", help="check the combined station trial")
    profile.add_argument("--receipt", action="store_true", help="check the combined receipt experiment")
    profile.add_argument("--roles", action="store_true", help="check the optional two-role survey")
    profile.add_argument("--lease", action="store_true", help="check the retained mapper role survey")
    profile.add_argument("--pmu", action="store_true", help="check the read-only PMU companion")
    profile.add_argument("--audit", action="store_true", help="check the unused or audited GTX companion")
    profile.add_argument("--handoff", action="store_true", help="check the mapped station handoff")
    profile.add_argument("--owner", action="store_true", help="check closed and open PCI mapper ownership")
    profile.add_argument("--mirror", action="store_true", help="check owned PCI mapper selection")
    profile.add_argument("--bridge", action="store_true", help="check paired 8897 startup plan")
    profile.add_argument("--dock", action="store_true", help="check isolated secondary role assignment")
    profile.add_argument("--step", action="store_true", help="check paired startup without reset configuration")
    profile.add_argument("--proof", action="store_true", help="check optional region GET and startup boundary")
    profile.add_argument("--span", action="store_true", help="check CPU physical BAR matching")
    args = parser.parse_args()
    args.bridge = args.bridge or args.dock
    args.step = args.step or args.bridge
    args.proof = args.proof or args.step
    args.span = args.span or args.proof
    args.mirror = args.mirror or args.span
    args.owner = args.owner or args.mirror
    args.handoff = args.handoff or args.owner
    args.audit = args.audit or args.handoff
    args.pmu = args.pmu or args.audit
    args.lease = args.lease or args.pmu
    args.roles = args.roles or args.lease
    source = args.source.resolve()
    kext = source / "build/xcode/Build/Products/Release/MarvellW8897Kext.kext"
    with (kext / "Contents/Info.plist").open("rb") as handle:
        info = plistlib.load(handle)
    personality = info["IOKitPersonalities"]["MarvellW8897-PCIe"]
    if args.roles:
        from verify_native_imports import check_personalities
        check_personalities(info,mapped=True,clock=True,fusion=True,roles=True)
    check(personality["MarvellAutoStart"] is False, "Firmware autostart must be disabled")
    check(personality["IOPCIPrimaryMatch"] == "0x2b3811ab", "Unexpected PCI match")
    executable = kext / "Contents/MacOS" / info["CFBundleExecutable"]
    if args.lease:
        check_board_variant(executable.read_bytes(),args.pmu,audit=args.audit,handoff=args.handoff,owner=args.owner,
                            mirror=args.mirror,span=args.span,proof=args.proof,step=args.step,bridge=args.bridge,dock=args.dock)
    objects = list((source / "build/mlan-core").glob("mlan_*.o"))
    check(len(objects) == 27, "Expected 27 compiled MLAN objects")
    for path in [*objects, executable]:
        assembly = subprocess.check_output(["xcrun", "otool", "-tv", str(path)], text=True)
        check("(__TEXT,__text) section" in assembly, f"No code disassembled: {path.name}")
        check(not re.search(r"%(?:[xyz]mm|mm)[0-9]+\b", assembly),
              f"SIMD register use in kernel code: {path.name}")
    firmware = source / "firmware/pcie8897_uapsta.bin"
    digest = hashlib.sha256(firmware.read_bytes()).hexdigest()
    check(digest == "cf4f51f41bd7ef4d7fe65fb76b8a2a0897bc70a0742bc4aea13d93b03fffd03a",
          "Unexpected firmware digest")
    result = {"build_directory": str(source), "kext": str(kext),
              "kext_sha256": hashlib.sha256(executable.read_bytes()).hexdigest(),
              "firmware_sha256": digest, "mlan_objects_checked": len(objects),
              "no_simd_registers_in_disassembly": True,
              "automatic_firmware_start": False, "pci_match": "11ab:2b38",
              "hardware_tested": False, "installed": False}
    receipt = args.receipt or args.roles
    fusion = args.fusion or receipt
    if args.stack or args.buffer or args.mapped or args.clock or fusion:
        result["stack"] = check_stack(source, objects, buffer=args.buffer,
                                      mapped=args.mapped or args.clock or fusion,
                                      clock=args.clock or fusion, fusion=fusion, receipt=receipt,
                                      roles=args.roles, lease=args.lease, pmu=args.pmu, handoff=args.handoff,
                                      owner=args.owner,mirror=args.mirror,span=args.span,proof=args.proof,dock=args.dock)
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
