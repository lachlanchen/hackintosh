"""Check isolated peer data, address and channel paths. Never build or install a kext."""
import argparse
from collections import Counter
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from native_layout import Image, KERNEL, check_class_size, require, signature
from peer_dispatch import verify_dispatch
from peer_controller import verify_action_layout

ROOT = Path(__file__).resolve().parents[1]
MLAN = Path("nxp-mwifiex/mlan")
WIFI = Path("Contents/MacOS")
HEADERS = Path("driver/AirportItlwm/include/Airport/macOS15")
INPUTS = {
    MLAN / "mlan_txrx.c": "c9ced8299b149ce1aabbeef27bb7db55925f4dd5a8c03a04b961aac06db6ce55",
    MLAN / "mlan_cmdevt.c": "3026770d587bb748504add15841c3bd83c48a1094a87f408826f2f0a5bd85cb7",
    WIFI / "MarvellW8897MlanHost.cpp": "1aca955ce84a464c68fa7bfcb772c1b0caf528c1d3d1abcfabbc9304e05411f6",
}
PROTOCOL_INPUTS = {
    "mlan_sta_event.c": "355c93ee0dfa0fcce75ec9b862f649736d68dbb4ea064f7cb4d619ae927a41b0",
    "mlan_join.c": "26ce99a3b263d823c095d40d3e53647d92dcfec85bccd6cd638f1ee83666859d",
    "mlan_hostcmd_ids.h": "15eb63d72eefe6ef297140504f44b36c4b5da9eee98270567a2cf77e2847bf65",
    "mlan_sta_rx.c": "1f6ac2c183cf1ce57a22e17d0cf783559be795b2c5979a94982c1b10222d9536",
    "mlan_init.c": "f74b0041dbec2acd01bcbfa04b0437d4cdf035a56b04ed19b004414273b47efa",
    "mlan_pcie.h": "c1493405c5c0283b9644de89314918f58bb9d8f110e966ada99b54d7b4961be8",
    "mlan_shim.c": "2dc4e07e778dccbedbba947b3730889cf6cd8b82bb1111953e8d5ffd0c3c1204",
    "mlan_sta_tx.c": "f2c48048545a6ac72f5316add3c98d81540ef040ee9d2c737f958e49e679c20f",
    "mlan_wmm.h": "4e055908f22e03df37c7e895f592b1f70ab4a306d660737d1e6d550361f0d310",
    "mlan_util.h": "0affb7f33f55a541f49a91237f70193c1cabaa2b051679d24215f49fc8c11af3",
    "mlan.h": "0338602a3a99ceb9c03168eec666065c4c6520103c084488c1cd3b4f39f9080a",
    "mlan_pcie.c": "9cecc0988692e07d5dbfe7d6509ffb12ab2a916b482f948fe93ce891bbcf3851",
    "mlan_sta_cmd.c": "deed7da8691830bd8c2cf1f9d0cb1ed5416e4aab808c57ffab9a905ae16b5f2e",
    "mlan_sta_cmdresp.c": "5757fd40f010e619a9cff151c8da87ef3f5bc3636ff733c4a1eea2c649cd9899",
    "mlan_sta_ioctl.c": "868afc00cd50667c7fa1260a0bc1bc230d6584fd0dd1137c2c61637c91c32697",
    "mlan_fw.h": "d3c9ba15aeca18adb0a4c4ae1cac7e96f735c76e262a9666be1ef83338a1ca95",
    "mlan_main.h": "015d32c60e2bfb792b1ecbe8ae2b25529a5c2723a8475f06eb5b6ef46760bf93",
    "mlan_decl.h": "4e8441586d54240ce3c402ae106415c400a9db433ad8527e11de69a71a7aefc2",
    "mlan_ioctl.h": "7e04a2d406a10bb1a426f39238f3c6e3eceed52dc437eb11e860611e16da2e5d",
}
SESSION_HOST = "493dd4e9b40c33628fc88fc3b52af247188d5febece4c7b6fef489cc82562dfa"
SESSION_DELTA = {
    "mlan_cmdevt.c": "099779aa76e8c32b51bb339b89d12fba3c52c2b480c73f63717fe99f8a739dc7",
    "mlan_join.c": "12129ab9541ba7806fd64ee78b1b06b723e0a8e3003f4f62d26aa32c6f0dd6cf",
    "mlan_shim.c": "313c900d7b3fa9260fe2e9a5691010853765e82fe177a135ae1cd5e2b9b4c89d",
    "mlan_sta_cmd.c": "e73a84f381bde3fce0d170ae425b2c48716a21aaba0abd2f223b624660514324",
    "mlan_sta_ioctl.c": "d55c3b10765b37e73cb968e0afb800ec0134adc9999b253ad23a72aad064abb5",
    "mlan_main.h": "4bde3962b5b878bb34b828879950af70c7992d12f06b6b622c5698392202b203",
}
RECOVERY_HOST = "44203b6befb1234b2750997b27c696ea31065eef06edbc42856423d52ca46be8"
RECOVERY_CPP = "913caacc96915c95afab1f9174cf067f636fbe056e8c30bf86f0bae122617ea6"
FUSION_HOST = "0d27710a5d8e071c9437cd398e8ada5fb4514843748623eae3f87f21080c2992"
FUSION_DELTA = {
    "mlan_cmdevt.c": "4cb851d44d6fa5430c8e1d86bf71259ed7650bfa91dfae48b3a40598b8705ea5",
    "mlan_decl.h": "e2ae8d3bc17624896bda2c01b4cb6d5b7ddd3f39b40bcc2fd4c55662c120a32b",
    "mlan_pcie.c": "2820bdcd8d16d2167d361c1e653f2fbcd384dc066c58793590065c271f7ab440",
    "mlan_shim.c": "b04ae11f23d70ed95aa0a9b480b43cb76e9385270636fd299985e0d31e6f27cf",
}
CONTROLLERS = {12: RECOVERY_CPP,
               18: "3754471e5f6fc1017e4a47b53955452189d7d60e47e88efe3e7243b26c97740b"}
IMPORTS = {12: 930, 18: 941}
IMAGE_SYMBOL = "__ZN25MarvellW8897FirmwareImage9kEmbeddedE"
PROBES = {"_orchard_host_probe_arm", "_orchard_host_probe_bind", "_orchard_host_probe_history",
          "_orchard_host_probe_renew", "_orchard_host_probe_read",
          "_orchard_host_clock_arm", "_orchard_host_clock_return",
          "_orchard_host_secondary_start", "_orchard_host_secondary_return",
          "_orchard_host_defer_rx", "_orchard_host_delivery"}
RECOVERY_JOIN = "4a77aa837fdd2ac84bb00c436f994c7eff8932cdd0708cd801e06ed8c3383c31"
TREES = {7:"13115cc512cf0089599a0d32a97f58e04910e5f5c3f7226c305412f336d5df7b",
         11:"d840406a17727afb6ce56dc464c9690026cf4fd5fb2fa5f2596b1ec91753e218",
         12:"67490638473fc865021b4af1bcff22a5060dd6f65fb9862f862d2bea3e371648",
         18:"6a56e40e8a709de224b68ddda85749a7e3842ef7a83f0617edbaee53109f54c3"}
PEER = {
    "IO80211AWDLProtocol.h": "ba02a5a2fd4b0aa37030be93a350d675e5f8468292c8f6aa5c9941b4588de823",
    "IO80211VirtualInterface.h": "791f4cbf9e5027d00673b15f3bcf3f8792e68c6fc495b2c37f9417703ea5e96e",
}
UNITS = ("shim init txrx cmdevt misc cfp wmm pcie 11n_aggr 11n_rxreorder 11n 11ac 11ax 11d 11h "
         "meas scan sta_ioctl sta_rx sta_tx sta_event sta_cmd sta_cmdresp join uap_ioctl uap_cmdevent uap_txrx").split()


# Length alone cannot establish a control record layout. Pin the reviewed
# field readers and the peer manager's construction of the master record.
SYNC_METHODS = (
    # 24G720 GET 117: forwards the checked 12-byte typed record to
    # do_ioctl and consumes the enabled word at offset 8 on success.
    ("__ZN22IO80211AWDLPeerManager18getAwdlSyncEnabledEP28apple80211_awdl_sync_enabled", 204,
     "247c18ef52469dca78d7254599a3f580db45be0bf088f2d52bfda49a925b08e1"),
    ("__ZN22IO80211AWDLPeerManager18setAwdlSyncEnabledEP28apple80211_awdl_sync_enabled", 966,
     "e6e7a84fe7bf29a31a3868cc82b1c1615bb1724f315363313c6610ac1d1ccd07"),
    ("__ZN22IO80211AWDLPeerManager17setAwdlSyncParamsEP27apple80211_awdl_sync_params", 234,
     "f962d0002b2e2c9bd1e29b8ac923669ea17df3ca8e6b65ce981e02be81c2b9ab"),
    ("__ZN22IO80211AWDLPeerManager16setAwdlSyncStateEP26apple80211_awdl_sync_state", 976,
     "050d27ad1f1c554ffaad158a71d8c5fa2cdbc07747604db3b921b357084c22ba"),
    ("__ZN30AppleBCMWLANProximityInterface20setAWDL_SYNC_ENABLEDEP28apple80211_awdl_sync_enabled", 152,
     "c86d5c34a7394d6f32332d7e2550a99780f3385ecae5a0d7cd055e1611f17b80"),
    ("__ZN30AppleBCMWLANProximityInterface19setAWDL_SYNC_PARAMSEP27apple80211_awdl_sync_params", 466,
     "1a394485519ffcfcf3c7a01e0c55a9648e04a09e65dc9d32cac225ad9f5db17f"),
    ("__ZN30AppleBCMWLANProximityInterface18setAWDL_SYNC_STATEEP26apple80211_awdl_sync_state", 710,
     "4a2e668c83de57fb8925a69f98c7bea72446f746f467429cec092d4a0cc63093"),
    ("__ZN22IO80211AWDLPeerManager24programChipWithNewMasterEv", 1960,
     "af79ce3a8d917163369ddacbc6f5676f0e3fa88177a6a947b60aaca6238411c5"),
    ("__ZN22IO80211AWDLPeerManager19setAwdlPresenceModeEP29apple80211_awdl_presence_mode", 142,
     "854ef65fe9bd8c845f87628fcd6441ee2157a9ddcaf7169d1ff7a0b4566ea5d9"),
    ("__ZN22IO80211AWDLPeerManager20setAwdlMasterChannelEP30apple80211_awdl_master_channel", 330,
     "212cc841e0f9df2e2245b264567dafc95dddda5d44b83129472558291bc34b12"),
    ("__ZN30AppleBCMWLANProximityInterface21setAWDL_PRESENCE_MODEEP29apple80211_awdl_presence_mode", 478,
     "cb178efd2fad89936440edea20acc7a34ac740219fcfddcc9e971506f3cbc94c"),
    ("__ZN30AppleBCMWLANProximityInterface22setAWDL_MASTER_CHANNELEP30apple80211_awdl_master_channel", 502,
     "35443312984e88f0a809fe77321413576a5de688373e8eb75cf7f3939b0d5db4"),
)


def verify_controls(kernel):
    for key, span, digest in SYNC_METHODS:
        require(key in kernel.symbols and
                sha256(kernel.read(kernel.symbols[key], span)).hexdigest() == digest,
                "Recheck the native AWDL control layout for this OS")


def verify_timeline(kernel):
    # These lengths gate the user-IOCTL envelopes only. In particular,
    # the two 24-byte values do not establish the layout of their fields.
    reads = {
        "AWDL_SYNC_PARAMS": (98, 11, "ccdc3dc03a6b4e22a266c8adc2553601f17651ee514abf77f0362868ea00d4f2"),
        "AWDL_SYNC_ENABLED": (98, 11, "a729fef6c511bd7c6a14d075f465060d3d5909d77e42b0298c38c77e4b688b52"),
        "AWDL_MASTER_CHANNEL": (98, 11, "8ce59569736643e162fb2b6a576b09ce2835f7aaa6dd5255c4b3bc70d406986c"),
        "AWDL_SYNC_STATE": (98, 11, "eed7c15e1d5329946858128c13cbfec3e9cfa0cf86d84a06b6617b40783027ea"),
        "AWDL_PRESENCE_MODE": (132, 5, "587c9e6842d7c8d8d3fce2cb3f04b060cb3b16c15daa160368c9de31187b0670"),
        "AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE": (
            101, 11, "14a3d2fa6a32768f629a744a30f5f2cc67ce0db3b7bbfce9482c1c78ff65c37e"),
    }
    for suffix, size, span, digest in (
        ("AWDL_SYNC_PARAMS", 24, 98,
         "8bd96a3c8c1bab0dadef7488a10a841d15ddc26dc8d0b9167885ddebc6e2748d"),
        ("AWDL_SYNC_ENABLED", 12, 98,
         "6707901aafe4332b4190c8a36930b3c68049cc5d6d2570d3b22541c3e5e62f8d"),
        ("AWDL_MASTER_CHANNEL", 8, 98,
         "1dc487f94e6b205dbe0ef4cadb8aa8b031b03de898690b01b497e75dd2378d35"),
        ("AWDL_SYNC_STATE", 24, 98,
         "62fd4e1b1c2467b35faa52f43b67152a6d7e907e63dc3bc4379c628e89c313e4"),
        ("AWDL_PRESENCE_MODE", 8, 98,
         "be1dd4d191b2b721cd1100013a8bfb3b233e18f265186a3702df23c418f4ae8d"),
        ("AWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE", 400, 101,
         "34e604f9904e3ffa472915dc978d8dbde265c0a4eba3c70c442530a0b1f426cb"),
    ):
        # Reviewed x86_64 check of the apple80211req length against an immediate.
        width = 1 if size < 128 else 4
        compare = (b"\x83" if width == 1 else b"\x81")+b"\x7a\x18"+size.to_bytes(width, "little")
        for method, (length, offset, expected) in (("set"+suffix, (span, 11, digest)),
                                                   ("get"+suffix, reads[suffix])):
            key = f"__ZL{len(method)}{method}P17IO80211ControllerP23IO80211SkywalkInterfaceP13apple80211req"
            require(key in kernel.symbols, f"Missing {method} envelope")
            code = kernel.read(kernel.symbols[key], length)
            require(code[offset:offset+len(compare)] == compare and sha256(code).hexdigest() == expected,
                    f"Unreviewed {method} envelope")

    # Both independently reviewed readers use byte 5 as a count, a
    # 12-byte stride from byte 12 and the first channel at byte 16.
    for key, span, digest in (
        ("__ZN22IO80211AWDLPeerManager22setAwdlChannelSequenceE"
         "P37apple80211_awdl_sync_channel_sequence", 830,
         "851ce0068e22c45a35cb80ae501cc0ec324843493e8849263cc5cf4417983412"),
        ("__ZN30AppleBCMWLANProximityInterface21buildAWDLChanSequenceE"
         "P37apple80211_awdl_sync_channel_sequenceP21awdl_channel_sequencePt", 2534,
         "b67bb51bbcd2cc4caa4135a4de604375804acdcb4ab33c3b81a711f6a455dc30"),
    ):
        require(key in kernel.symbols and
                sha256(kernel.read(kernel.symbols[key], span)).hexdigest() == digest,
                "Recheck the native AWDL schedule layout for this OS")


def verify_peer(kernel, ast):
    verify_dispatch(kernel)
    verify_timeline(kernel)
    verify_action_layout(kernel)
    verify_controls(kernel)
    for name in ("IO80211VirtualInterface", "IO80211AWDLProtocol"):
        check_class_size(kernel, name, 0x120)
    require(ast.get("kind") == "CXXRecordDecl" and ast.get("completeDefinition") and
            ast.get("name") == "IO80211AWDLProtocol", "Missing typed peer declaration")
    methods = [decl for decl in ast["inner"] if decl.get("pure")]
    base = kernel.table("IO80211AWDLProtocol", 563)[1]
    concrete = kernel.table("AppleBCMWLANProximityInterface", 566)[1]
    abstract = [i for i, v in enumerate(base) if "___cxa_pure_virtual" in kernel.family_names(v)]
    require(len(methods) == 63 and abstract == [415, *range(500, 563)], "Different peer protocol")
    for i in abstract:
        expected = "13setMacAddressER10ether_addr"
        if i != 415:
            decl = methods[i - 500]
            require(decl["kind"] == "CXXMethodDecl" and decl.get("virtual") and
                    decl["type"]["qualType"].startswith("IOReturn ("), "Unexpected peer method")
            expected = signature(decl["mangledName"])
        names = {signature(s) for s in kernel.family_names(concrete[i])}
        require(expected and expected in names, f"Unverified peer argument types at slot {i}")


def copy_checked(src, dest, digest):
    require(not src.is_symlink() and src.is_file(), f"Missing {src.name}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(src, dest)
    require(sha256(dest.read_bytes()).hexdigest() == digest, f"Unexpected input: {src.name}")


def station_inputs(host_digest):
    host = WIFI/"MarvellW8897MlanHost.cpp"
    revision = {INPUTS[host]: 7, SESSION_HOST: 11, RECOVERY_HOST: 12, FUSION_HOST: 18}.get(host_digest)
    require(revision in TREES, "Unexpected station host")
    inputs = {MLAN/k:v for k,v in PROTOCOL_INPUTS.items()} | INPUTS
    if revision != 7:
        inputs.update({MLAN/k:v for k,v in SESSION_DELTA.items()})
        inputs[host] = host_digest
    if revision in CONTROLLERS:
        inputs[MLAN/"mlan_join.c"] = RECOVERY_JOIN
    if revision == 18:
        inputs.update({MLAN/k:v for k,v in FUSION_DELTA.items()})
    return revision, inputs


def host_sources(source):
    # The power candidate has the same MLAN tree and main host file as
    # binding-12 but a different controller and included station code.
    paths = [*(source/WIFI).glob("*.cpp"), *(source/WIFI).glob("*.hpp"), *(source/WIFI).glob("*.inc"),
             *(source/"orchard").glob("*")]
    tree = sha256()
    for file in sorted(paths):
        if file == source/WIFI/"MarvellW8897EmbeddedFirmware.cpp":
            continue
        require(file.is_file() and file.resolve(strict=True) == file, "Unexpected host input")
        tree.update(file.relative_to(source).as_posix().encode()+b"\0"+sha256(file.read_bytes()).digest())
    return tree.hexdigest()


def stage(source, reference, tmp):
    host = source/WIFI/"MarvellW8897MlanHost.cpp"
    require(not host.is_symlink() and host.is_file(), "Unexpected station host path")
    revision, inputs = station_inputs(sha256(host.read_bytes()).hexdigest())
    if revision in CONTROLLERS:
        require(host_sources(source) == CONTROLLERS[revision], f"Unexpected binding-{revision} controller or station sources")
    for path, digest in inputs.items():
        copy_checked(source / path, tmp / path, digest)
    # All translation units must resolve the patched command prototype.
    for path in (source / MLAN).glob("*.h"):
        if path.name not in PROTOCOL_INPUTS:
            require(not path.is_symlink(), f"Unexpected symlink: {path.name}")
            shutil.copyfile(path, tmp / MLAN / path.name)
    for unit in UNITS:
        path = MLAN / f"mlan_{unit}.c"
        if not (tmp / path).exists():
            require(not (source / path).is_symlink(), f"Unexpected symlink: {path.name}")
            shutil.copyfile(source / path, tmp / path)
    # The IOCTL fixture links every MLAN unit. Pin the full tree it compiles,
    # including the headers, not just the files touched by a patch.
    root = tmp / MLAN
    tree = sha256()
    for p in sorted([root/f"mlan_{u}.c" for u in UNITS]+list(root.glob("*.h"))):
        tree.update(p.name.encode()+b"\0"+sha256(p.read_bytes()).digest())
    require(tree.hexdigest() == TREES[revision],
            "Unexpected MLAN unit or header set")
    if revision != 7:
        # The station exports copies of these pragma-once headers. The peer
        # headers include their siblings, so use one physical file per name.
        for name in ("PeerCommand.h","PeerAddress.h"):
            shared=ROOT/"radio/peer"/name
            require(not shared.is_symlink() and shared.read_bytes()==(root/name).read_bytes(),
                    "Station and peer address checks differ")
            (root/name).unlink()
    for name, digest in PEER.items():
        copy_checked(reference / HEADERS / name, tmp / name, digest)
    shutil.copyfile(tmp/MLAN/"mlan_sta_rx.c", tmp/MLAN/"mlan_legacy_rx.c")
    # The session tree already includes the station MAC readback patch.
    first = {7: ("station-mac.patch",), 18: ("peer-fusion-host.patch",)}.get(revision, ())
    # Binding-12 retained the binding-11 completion callback.
    completion = 7 if revision == 7 else 11
    for patch in (*first, "peer-rx.patch", "peer-tx.patch", f"peer-complete-{completion}.patch",
                  "peer-lifetime.patch", "peer-ports.patch", "peer-dwell.patch",
                  "peer-ipv6.patch", "peer-fusion-clock.patch" if revision==18 else "peer-clock.patch", "peer-association.patch",
                  "peer-profile.patch", "peer-startup.patch"):
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials"/patch],
                       cwd=tmp, check=True, stdin=subprocess.DEVNULL, timeout=10)
    if revision in CONTROLLERS:
        copy_checked(source/"orchard/NativeHost.inc", tmp/WIFI/"NativeHost.inc",
                     "905b26cf116cb6b48a3535c606b705710a7bd63a6c7cd16fa62f3c85f3fd37fc")
        # Keep descriptor lifetime and rollback identical as well as the
        # callbacks. Otherwise a refused doorbell wedges binding 12's TX.
        station = ("station-submit.patch", "station-receive.patch",
                   "station-lifetime.patch") if revision == 12 else ()
        for patch in ("peer-mailbox.patch", "peer-worker.patch", "peer-history.patch", "peer-secondary.patch",
                      "peer-renew.patch", "peer-publish.patch", *station, "peer-prediction.patch",
                      "peer-clock-worker.patch", "peer-delivery.patch", "peer-dispatch.patch",
                      "peer-groups.patch", "peer-action.patch"):
            subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials"/patch],
                           cwd=tmp, check=True, stdin=subprocess.DEVNULL, timeout=10)
        require(sha256((tmp/MLAN/"mlan_pcie.c").read_bytes()).hexdigest() ==
                "07c0487e1ef99f1d7838412b22a204f0b0cb0712514bc7e1deacd9d30fc42150",
                "Different peer descriptor lifetime or PCIe delivery logic")
    return revision


def check_link(baseline, host, provided, imports, revision=12):
    require(len(baseline) == IMPORTS.get(revision) and IMAGE_SYMBOL not in baseline,
            f"Unexpected binding-{revision} import set")
    require(PROBES <= host and PROBES <= provided, "Missing C++ to MLAN worker binding")
    require(imports == baseline | {IMAGE_SYMBOL}, "Unexpected peer object dependencies")
    require(not provided.intersection({IMAGE_SYMBOL, "_MarvellW8897_start", "_MarvellW8897_stop",
                                       "_kmod_info", "__realmain", "__antimain"}),
            "Unexpected firmware or driver entry point")


def warnings_from(log):
    warnings = Counter()
    for line in log.splitlines():
        if "error:" in line:
            raise ValueError(line)
        if "warning:" in line:
            key = re.sub(r"^.*?/([^/]+):\d+:\d+: warning: ", r"\1: ", line)
            warnings[key] += 1
    return warnings


def link_host(source, tmp, core, cpp, direct, checked, revision, *, slow_host=False, board=None, device=False,
              independent=False, policy=False, channel_map=False, wireless_medium=False, hotspot=False,
              late_notice=False):
    """An MH_OBJECT, never a kext. No firmware, entry point, bundle or loader."""
    from stage_station import RADIO_12
    from stage_fusion import EXTRA, WIFI_BIN
    expected = {12: RADIO_12, 18: EXTRA[WIFI_BIN]}[revision]
    reference = source/"build/xcode/Build/Products/Release/MarvellW8897Kext.kext/Contents/MacOS/MarvellW8897Kext"
    require(reference.resolve(strict=True) == reference and sha256(reference.read_bytes()).hexdigest() == expected,
            f"Need the verified binding-{revision} binary for import comparison")
    work = tmp/"objects"
    work.mkdir()
    warnings = Counter()

    def run(*args):
        result = subprocess.run(["/usr/bin/xcrun", *args], text=True, capture_output=True,
                                timeout=1800 if slow_host else 180, cwd=work)
        if result.returncode:
            raise ValueError(f"{args[0]} failed: {result.stderr[-1800:]}")
        warnings.update(warnings_from(result.stderr))
        return result.stdout

    def names(flags, obj):
        return set(run("nm", flags, obj).splitlines())

    # Only MLAN C is built without the stack protector. Keep the station's
    # C++ ABI and stack checks, and force all units to see the patched MLAN.
    common = [*direct, "-I", tmp/MLAN, "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2",
              "-fno-builtin", "-fno-common", "-fno-caret-diagnostics"]
    host = tmp/WIFI/"MarvellW8897MlanHost.cpp"
    sources = [host, *(p for p in sorted((source/WIFI).glob("*.cpp"))
                       if p.name not in (host.name, "MarvellW8897EmbeddedFirmware.cpp"))]
    cxx = [*(arg for arg in cpp if arg != "-fsyntax-only"), "-Os", "-DDRIVER_PRIVATE",
           "-DAPPLE", "-DNeXT", "-fapple-kext", "-fasm-blocks", "-Wframe-larger-than=2048"]
    run("clang++", *common, *cxx, "-fstack-usage", "-c", *sources)
    reference_cpp = warnings.copy()
    frames = Counter({text:n for text,n in reference_cpp.items() if "[-Wframe-larger-than]" in text})
    if revision == 12:
        require(len(frames)==2 and sum(frames.values())==2 and
                any("stack frame size (2296)" in s and "connectCallFired(" in s for s in frames) and
                any("stack frame size (2680)" in s and "MarvellW8897FirmwareProtocol::upload(" in s for s in frames),
                "Recheck binding-12 kernel stack sizes")
    else:
        require(not frames, "Mapped station stack exceeds 2 KiB")
    for warning in frames:
        print(f"Reference kernel stack: {warning}", flush=True)
    warnings.subtract(frames)
    if device:
        require(revision==18 and board and board.kind=="dock" and common.count("-DORCHARD_PEER_FIXTURE")==1,
                "Device build requires the reviewed SB2 Dock source")
        common[common.index("-DORCHARD_PEER_FIXTURE")]="-DORCHARD_PEER_DEVICE"
        common.extend(["-include",ROOT/"radio/peer/PeerTarget.h"])
        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-device-slot.patch"],
                       cwd=tmp,stdin=subprocess.DEVNULL,check=True,timeout=10)
        if "-DORCHARD_PEER_STANDBY" in common:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-standby-slot.patch"],
                           cwd=tmp,stdin=subprocess.DEVNULL,check=True,timeout=10)
        if policy:
            require(independent, "Policy read requires independent startup")
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-policy.patch"],
                           cwd=tmp,stdin=subprocess.DEVNULL,check=True,timeout=10)
            common.append("-DORCHARD_PEER_POLICY")
            if channel_map:
                subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-channel-map.patch"],
                               cwd=tmp,stdin=subprocess.DEVNULL,check=True,timeout=10)
                common.append("-DORCHARD_CHANNEL_MAP")
    units = [tmp/MLAN/f"mlan_{u}.c" for u in UNITS]
    device_flags=["-DORCHARD_DOMAIN_LEASE"] if device else []
    run("clang", *common, *device_flags, *core, "-target", "x86_64-apple-macos15.4", "-mkernel", "-DKERNEL",
        "-DDEBUG_LEVEL1", "-O2", "-fno-stack-protector", "-c", *units)
    obj = work/"peer.o"
    run("ld", "-r", "-arch", "x86_64", "-o", obj, *(p.stem+".o" for p in sources + units))
    require(host_sources(source) == CONTROLLERS[revision], "Station changed while compiling")
    check_link(names("-ju", reference), names("-ju", host.stem+".o"), names("-jgU", obj), names("-ju", obj), revision)
    for warning, count in (warnings - checked).items():
        print(f"New at link ({count}): {warning}")
    require(not warnings - checked, "New diagnostics building the peer object")
    print(f"Linked {len(sources)} C++ and {len(units)} C units. All {len(PROBES)} probe callbacks resolved. "
          f"Matched all {IMPORTS[revision]} station imports; firmware deliberately absent.", flush=True)

    from peer_controller import TRANSLATED_BAR, check_combined, stage_owner
    span=bool(board and board.mapping=="span")
    overlay = tmp/"controller"
    changed = stage_owner(source, tmp, overlay, revision,
                          handoff=bool(board and board.mapping in ("handoff","mirror","span")),
                          mirror=bool(board and board.mapping in ("mirror","span")), span=span)
    warnings.clear()
    flags = [*common, "-I", overlay/WIFI, "-I", overlay/"orchard", "-I", tmp, *cxx]
    if board:
        require(names("-ju", reference) - ({TRANSLATED_BAR} if span else set()) == names("-ju", board.reference),
                "Board and Fusion station imports differ")
        board.apply(overlay)
        flags.extend(board.flags)
        if device:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-device-controller.patch"],
                           cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
            if independent:
                subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/independent-station.patch"],
                               cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
                flags.extend(["-DORCHARD_INDEPENDENT_STATION", "-I", ROOT/"radio/fusion"])
                if policy:
                    subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-policy-controller.patch"],
                                   cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
                    if channel_map:
                        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-channel-map-controller.patch"],
                                       cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
    if wireless_medium:
        require(device and channel_map and "-DORCHARD_HOME_36" in flags,
                "Wireless medium requires the mapped Home candidate")
        if "-DORCHARD_PEER_TURNS" in flags:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-claim-turns.patch"],
                           cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
        if "-DORCHARD_PEER_STANDBY" in flags:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-standby.patch"],
                           cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
        if "-DORCHARD_PEER_START" in flags:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-start.patch"],
                           cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
        if "-DORCHARD_PEER_LATE" in flags:
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-late.patch"],
                           cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
        controller = overlay/WIFI/"MarvellW8897Controller.cpp"
        before = controller.read_bytes()
        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-ieee80211.patch"],
                       cwd=overlay,stdin=subprocess.DEVNULL,check=True,timeout=10)
        body = controller.read_bytes()
        require(controller in changed and before.count(b"kIOMediumEthernetAuto")==2 and
                b"kIOMediumEthernetAuto" not in body and body.count(b"kIOMediumIEEE80211Auto")==3,
                "Expected one wireless auto medium at publication and link update")
    if hotspot:
        from peer_board import HOTSPOT, hotspot_inputs
        require(device and independent and "-DORCHARD_PEER_BIND_GUARD" in flags,
                "Hotspot parsing requires the guarded automatic station")
        copy_checked(ROOT/"radio/personal/StationHotspot.inc", overlay/"orchard/StationHotspot.inc",
                     HOTSPOT["StationHotspot.inc"])
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/native-hotspot.patch"],
                       cwd=overlay, stdin=subprocess.DEVNULL, check=True, timeout=10)
        hotspot_inputs(overlay)
    if late_notice:
        require(hotspot and "-DORCHARD_PEER_LATE" in flags, "Need guarded desktop station")
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-late-notice.patch"],
                       cwd=overlay, stdin=subprocess.DEVNULL, check=True, timeout=10)
    if "-DORCHARD_PEER_WAKE" in flags:
        require(device and independent and policy and "-DORCHARD_PEER_CHILD_ID" in flags,
                "Station wake requires the guarded desktop driver")
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-wake.patch"],
                       cwd=overlay, stdin=subprocess.DEVNULL, check=True, timeout=10)
    if "-DORCHARD_PEER_JOIN" in flags:
        require("-DORCHARD_PEER_WAKE" in flags, "A connect receipt requires the guarded wake")
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-join-host.patch"],
                       cwd=overlay, stdin=subprocess.DEVNULL, check=True, timeout=10)
    outputs = []
    for path in changed:
        output = "owner-"+path.stem+".o"
        deps = ["-MMD", "-MF", output+".d"] if board else []
        run("clang++", *flags, *deps, "-fstack-usage", "-c", path, "-o", output)
        outputs.append(output)
    if board:
        from peer_board import Board
        board.dependencies(overlay, [work/(o+".d") for o in outputs], device=device, independent=independent,
                           policy=policy, hotspot=hotspot)
        require(Board.checked(board.root, reference, revision) == board, "Board changed during link")
        print(f"Verified {board.kind} policy, {len(board.policy)} active dependencies. No role survey linked.",
              flush=True)
    combined = work/"controller.o"
    run("ld", "-r", "-arch", "x86_64", "-o", combined, *outputs, *(p.stem+".o" for p in units))
    require(host_sources(source) == CONTROLLERS[revision], "Station changed during controller comparison")
    for warning, count in (warnings - reference_cpp).items():
        print(f"New in combined controller ({count}): {warning}")
    require(not warnings - reference_cpp, "New diagnostics building the integrated controller")
    require(not any("[-Wframe-larger-than]" in text for text in warnings),
            "Combined kernel stack frame exceeds 2 KiB")
    for unit, symbol, previous in (("MlanHost", "16connectCallFired", 2296),
                                    ("FirmwareProtocol", "6upload", 2680)):
        sizes = []
        for prefix in ("", "owner-"):
            report = work/f"{prefix}MarvellW8897{unit}.su"
            rows = [line.split("\t") for line in report.read_text().splitlines() if symbol in line]
            require(len(rows) == 1 and len(rows[0]) == 3 and rows[0][2] == "static",
                    "Unexpected static stack report")
            sizes.append(int(rows[0][1]))
        require((sizes[0] == previous if revision==12 else 0 < sizes[0] <= 512) and
                0 < sizes[1] <= 512, "Recheck radio stack budgets")
        print(f"{unit}: {sizes[0]} to {sizes[1]} stack bytes in controller build.", flush=True)
    wake = (work/"owner-MarvellW8897MlanHost.su").read_text().splitlines()
    for symbol in ("peerWindowSchedule", "peerWindowFired"):
        rows = [line.split("\t") for line in wake if symbol in line]
        require(len(rows) == 1 and len(rows[0]) == 3 and rows[0][2] == "static" and
                0 < int(rows[0][1]) <= 256, f"Missing or oversized {symbol} callback")
        print(f"{symbol}: {rows[0][1]} static stack bytes.", flush=True)
    from peer_imports import compare
    imports = names("-ju", combined)
    check_combined(tmp, obj, combined, names("-ju", reference), imports, names("-jgU", combined),
                   revision,span=span,independent=independent,policy=policy,
                   controller_peer="-DORCHARD_CONTROLLER_PEER" in flags,
                   try_entry="-DORCHARD_PEER_ADMISSION" in flags)
    count = compare(imports - {IMAGE_SYMBOL}, reference, revision)
    print(f"Resolved {count} system imports in a data-only table. No peer driver packaged.", flush=True)


def check(source, reference, tmp, *, slow_host=False, threads=False, board_source=None, device=False,
          private_station=False, independent=False, policy=False, channel_map=False, home36=False,
          wireless_medium=False, rx_evidence=False, rx_erp=False, claim_turns=False, defer_home=False,
          peer_subtype=False, controller_peer=False, standby=False, demand=False, idle_query=False, setup=False,
          peer_start=False, late=False, home_receipts=False, single_visit=False, steady=False, relay=False,
          bind_guard=False, hotspot=False, late_notice=False, tx_yield=False, child_id=False, wake=False, join=False,
          flow=False, reply=False, burst=False, tx_receipt=False, rx_envelope=False, try_entry=False, tx_drain=False, try_publish=False, try_session=False, rx_quality=False, rx_info=False, tx_overlap=False, peer_intent=False, peer_latch=False, peer_follow=False, peer_repeat=False, peer_embedded=False, peer_control_repeat=False, tx_receipt_turns=False):
    from native_wifi_abi import peer_unsupported
    from peer_layout import PORT, check_port, entries, verify_object
    require(not independent or (device and private_station), "Automatic station requires private peer build")
    require(not policy or independent, "Policy observer requires automatic peer build")
    require(not channel_map or policy, "Channel mapping requires the policy overlay")
    require(not home36 or channel_map, "Primary 36 requires the isolated mapped station")
    require(not wireless_medium or home36, "Wireless medium requires the Home overlay")
    require(not rx_evidence or wireless_medium, "Discovery reasons require wireless media")
    require(not rx_erp or rx_evidence, "ERP reception needs discovery reasons")
    require(not claim_turns or wireless_medium, "Peer turns require the isolated wireless station")
    require(not defer_home or claim_turns, "Deferred home requires the paired turn worker")
    require(not peer_subtype or wireless_medium, "Peer subtype requires the isolated wireless station")
    require(not controller_peer or (peer_subtype and claim_turns), "Controller peer needs subtype and claim turns")
    require(not standby or controller_peer, "Standby requires the isolated controller peer")
    require(not demand or standby, "On-demand address checks require the standby port")
    require(not idle_query or demand, "Idle status requires the on-demand port")
    require(not setup or idle_query, "Discovery setup requires verified idle status")
    require(not peer_start or setup, "Deferred controller check requires peer setup")
    require(not late or (peer_start and defer_home),
            "Attended startup requires the post-start controller check and join event history")
    require(not home_receipts or (late and rx_evidence), "Receipt classes need the attended evidence build")
    require(not single_visit or home_receipts, "Short visits require the attended receipt overlay")
    require(not steady or single_visit, "Staged publication requires the short visit build")
    require(not relay or steady, "Deferred binding requires staged publication")
    require(not bind_guard or relay, "Guarded binding requires deferred binding")
    require(not hotspot or bind_guard, "Hotspot overlay requires guarded binding")
    require(not late_notice or hotspot, "Late station notice requires guarded hotspot overlay")
    require(not tx_yield or late_notice, "Peer TX yield requires the late-notice candidate")
    require(not child_id or tx_yield, "Peer child identity requires the TX yield candidate")
    require(not wake or child_id, "Station wake requires peer child identity")
    require(not join or wake, "A connect receipt requires the guarded wake")
    require(not flow or join, "Early peer addressing requires the reviewed Join path")
    require(not reply or flow, "Reply handoff requires the reviewed Flow path")
    require(not burst or reply, "Second frame requires the reviewed Reply path")
    require(not tx_receipt or burst, "Completion receipt requires the bounded second frame")
    require(not rx_envelope or tx_receipt, "An additional RX envelope requires TX receipts")
    require(not try_entry or rx_envelope, "Peer admission requires the RX envelope")
    require(not tx_drain or try_entry, "TX drain requires bounded admission")
    require(not try_publish or tx_drain, "Bounded publication requires TX drain")
    require(not try_session or try_publish, "Bounded session requires bounded publication")
    require(not rx_quality or try_session, "RX quality requires bounded session")
    require(not rx_info or rx_quality, "Radio header RX requires timing diagnostics")
    require(not tx_overlap or rx_info, "Overlapping TX requires radio header RX")
    require(not peer_intent or tx_overlap, "Apple sync demand requires overlapping TX")
    require(not peer_latch or peer_intent, "Paired clock requires sync demand")
    require(not peer_follow or peer_latch, "Follow requires paired firmware clocks")
    require(not peer_repeat or peer_follow, "Repeat requires the direct follower")
    require(not peer_embedded or peer_repeat, "Embedded schedules require repeat selection")
    require(not peer_control_repeat or peer_embedded, "Control repeats require embedded schedule support")
    require(not tx_receipt_turns or (tx_receipt and tx_yield), "Extra receipt turns require PCIe TX receipts and yield")
    revision = stage(source, reference, tmp)
    if peer_latch:
        require(revision==18 and device and channel_map, "Only the mapped peer trial supports secondary reads")
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-latch.patch"],
                       cwd=tmp, check=True, stdin=subprocess.DEVNULL, timeout=10)
    board = None
    if board_source is not None:
        from peer_board import Board, BASE
        board = Board.checked(board_source, source/BASE/"MacOS/MarvellW8897Kext", revision)
        board.startup(tmp/MLAN)
    require(not device or board and board.kind=="dock" and revision==18,"Missing device board reference")
    if private_station:
        require(device,"Address continuity requires the Dock device overlay")
        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-station.patch"],
                       cwd=tmp,check=True,stdin=subprocess.DEVNULL,timeout=10)
    if defer_home:
        subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",ROOT/"trials/peer-first-home.patch"],
                       cwd=tmp,check=True,stdin=subprocess.DEVNULL,timeout=10)
    if join:
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-join-mlan.patch"],
                       cwd=tmp, stdin=subprocess.DEVNULL, check=True, timeout=10)
    if tx_receipt:
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-tx-receipt.patch"],
                       cwd=tmp, stdin=subprocess.DEVNULL, check=True, timeout=10)
        require(sha256((tmp/MLAN/"mlan_pcie.c").read_bytes()).hexdigest() ==
                "0a5005269a2f817d528abc4d6cf71b3b367fcd5cb17c15d3e411f6216d6df2eb" and
                sha256((tmp/MLAN/"mlan_main.h").read_bytes()).hexdigest() ==
                "59bb0493292d8deac2b642da76399f74faf0db90697b77310934486b5b036575",
                "Different PCIe TX receipt placement or adapter layout")
    if tx_drain:
        subprocess.run(["/usr/bin/patch", "-F", "0", "-p1", "-i", ROOT/"trials/peer-tx-drain.patch"],
                       cwd=tmp, stdin=subprocess.DEVNULL, check=True, timeout=10)
        require(sha256((tmp/MLAN/"mlan_pcie.c").read_bytes()).hexdigest() ==
                "0a66d0b3cd2f6d9556d366c4a2bb1197853146c446b5237234b6d50e972cbe3d",
                "Different PCIe TX drain placement")
    require(not threads or revision in CONTROLLERS, "Concurrent timing fixtures require a supported controller")
    print(f"Verified binding-{revision} inputs for the isolated peer experiment.", flush=True)

    # Only host timeouts: simulators still use their original device deadlines.
    run_limit = 300 if slow_host else 15
    build_limit = 900 if slow_host else 120

    def clang(args, cxx=False, *, timeout=120):
        return subprocess.check_output(["/usr/bin/xcrun", "clang++" if cxx else "clang", *args],
                                       cwd=tmp, timeout=max(timeout, build_limit))

    paths = [source / "MacKernelSDK/Headers", source / "wcl/include", source / "wcl/include/Airport",
             source / "wcl/AirportItlwm", source / "wcl/include/Airport/macOS15"]
    cpp = ["-target", "x86_64-apple-macos15.4", "-mkernel", "-std=gnu++20", "-nostdinc",
           "-fno-exceptions", "-fno-rtti", "-DKERNEL", "-DKERNEL_PRIVATE", "-fsyntax-only",
           "-Wno-deprecated-anon-enum-enum-conversion", "-Wno-inconsistent-missing-override",
           *[flag for path in paths for flag in ("-isystem", path)],
           "-I", source / WIFI, "-I", source / "orchard", "-I", ROOT / "radio/peer"]
    if setup:
        import peer_setup
        cpp.extend(peer_setup.records(source, tmp))
    ast = clang([*cpp, "-include", "NativeApple.hpp", "-include", tmp / "IO80211AWDLProtocol.h",
                 "-Xclang", "-ast-dump=json", "-Xclang", "-ast-dump-filter=IO80211AWDLProtocol",
                 "-x", "c++", "/dev/null"], cxx=True)
    kernel, peer = Image(KERNEL, 12), json.loads(ast)
    verify_peer(kernel, peer)
    if setup:
        peer_setup.verify(kernel)
        print("Matched twelve inactive peer setup routes on 24G720.", flush=True)
    if peer_intent:
        peer_setup.verify_intent(kernel)
        print("Matched both peer activation sequences on 24G720.", flush=True)
    if peer_start:
        from peer_layout import check_peer_start
        check_peer_start(kernel)
        print("Matched late Skywalk controller attachment on 24G720.", flush=True)
    clang([*cpp, "-I", tmp, ROOT/"tests/peer_protocol.cpp"], cxx=True)
    clang([*cpp, "-I", tmp, ROOT/"tests/peer_create.cpp"], cxx=True)
    with (tmp/"PeerUnsupported.inc").open("x") as output:
        output.write(peer_unsupported(peer, setup=setup))
    def peer_symbols(flags, obj):
        result = subprocess.check_output(["/usr/bin/xcrun", "nm", flags, obj], text=True, timeout=60)
        return set(result.splitlines())

    peer_object, port_object = tmp/"peer-if.o", tmp/"peer-port.o"
    port_flags = ["-DORCHARD_PEER_SUBTYPE"] if peer_subtype else []
    standby_flags = ["-DORCHARD_PEER_STANDBY"] if standby else []
    if demand:
        standby_flags.append("-DORCHARD_PEER_DEMAND")
    if idle_query:
        standby_flags.append("-DORCHARD_PEER_IDLE_QUERY")
    if setup:
        standby_flags.append("-DORCHARD_PEER_SETUP")
    if peer_start:
        standby_flags.append("-DORCHARD_PEER_START")
    if late:
        standby_flags.append("-DORCHARD_PEER_LATE")
    if home_receipts:
        standby_flags.append("-DORCHARD_HOME_RECEIPTS")
    if steady:
        standby_flags.append("-DORCHARD_PEER_STEADY")
    if relay:
        standby_flags.append("-DORCHARD_PEER_RELAY")
    if bind_guard:
        standby_flags.append("-DORCHARD_PEER_BIND_GUARD")
    if tx_yield:
        standby_flags.append("-DORCHARD_PEER_TX_YIELD")
    if child_id:
        standby_flags.append("-DORCHARD_PEER_CHILD_ID")
    if wake:
        standby_flags.append("-DORCHARD_PEER_WAKE")
    if join:
        standby_flags.append("-DORCHARD_PEER_JOIN")
    if flow:
        standby_flags.extend(("-DORCHARD_PEER_EARLY_MAC","-DORCHARD_PEER_FULL_RX"))
    if reply:
        standby_flags.extend(("-DORCHARD_PEER_REPLY", "-DORCHARD_PEER_PASS"))
    if burst:
        standby_flags.append("-DORCHARD_PEER_BURST")
    if tx_receipt:
        standby_flags.append("-DORCHARD_TX_RECEIPT")
    if tx_receipt_turns:
        standby_flags.append("-DORCHARD_TX_RECEIPT_TURNS")
    if tx_overlap:
        standby_flags.append("-DORCHARD_TX_OVERLAP")
    if peer_intent:
        standby_flags.append("-DORCHARD_PEER_INTENT")
    if peer_follow:
        standby_flags.append("-DORCHARD_PEER_FOLLOW")
    if peer_repeat:
        standby_flags.append("-DORCHARD_PEER_REPEAT")
    if peer_embedded:
        standby_flags.append("-DORCHARD_PEER_EMBEDDED")
    if peer_control_repeat:
        standby_flags.append("-DORCHARD_PEER_CONTROL_REPEAT")
    if rx_envelope:
        standby_flags.append("-DORCHARD_PEER_RFC1042")
    if try_entry:
        standby_flags.append("-DORCHARD_PEER_ADMISSION")
    if try_publish:
        standby_flags.append("-DORCHARD_PEER_TRY_PUBLISH")
    if try_session:
        standby_flags.append("-DORCHARD_PEER_TRY_SESSION")
    for name, obj in (("PeerVirtual", peer_object), ("PeerPort", port_object)):
        clang([*(a for a in cpp if a != "-fsyntax-only"), "-I", tmp,
               "-mno-red-zone", "-mno-mmx", "-mno-sse", "-mno-sse2", "-fno-builtin", "-fno-common",
               "-Os", "-DDRIVER_PRIVATE", "-DAPPLE", "-DNeXT", "-fapple-kext", "-fasm-blocks",
               "-Werror", "-Wframe-larger-than=2048", "-DORCHARD_PEER_FIXTURE", "-c",
               *standby_flags, *(port_flags if name=="PeerPort" else []), ROOT/f"radio/peer/{name}.cpp", "-o", obj], cxx=True)
    verify_object(kernel, peer_object, peer_symbols("-ju", peer_object))
    check_port(kernel, entries(Image(port_object, 1), PORT, 340), peer_symbols("-ju", port_object),
               peer_symbols("-jgU", peer_object), peer_subtype=peer_subtype, flow=flow)
    del kernel
    print("Matched both peer class sizes and six typed timing setter/getter pairs.", flush=True)
    print("Matched 63 peer declarations and the additional address slot on 24G720.", flush=True)
    print("Matched twelve AWDL envelope lengths and both channel sequence readers.", flush=True)
    print(f"Matched {len(SYNC_METHODS)} reviewed AWDL synchronization routines.", flush=True)

    core = ["-std=gnu99", "-fgnu89-inline", "-Wno-pointer-sign", "-Wno-address-of-packed-member",
            "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897", "-DSTA_SUPPORT", "-DUAP_SUPPORT",
            "-Dfallthrough=__attribute__((fallthrough))", "-I", ROOT / "radio/peer"]

    def diagnostics(base, flags):
        warnings = Counter()
        units = [base / MLAN / f"mlan_{name}.c" for name in UNITS]
        for compiler, args in (
            ("clang", [*core, "-target", "x86_64-apple-macos15.4", "-mkernel", "-DKERNEL",
                       "-DDEBUG_LEVEL1", "-fsyntax-only", *units]),
            ("clang++", [*cpp, base / WIFI / "MarvellW8897MlanHost.cpp"]),
        ):
            result = subprocess.run(["/usr/bin/xcrun", compiler, "-fno-caret-diagnostics",
                                     "-I", base / MLAN, *flags, *args],
                                    cwd=tmp, timeout=build_limit, capture_output=True, text=True)
            warnings.update(warnings_from(result.stderr))
            result.check_returncode()
        return warnings

    # stage_owner recompiles PeerPort.cpp for the final network controller.
    direct = ["-DWIFI_DIRECT_SUPPORT", "-DORCHARD_PEER_FIXTURE", *port_flags, *standby_flags]
    if peer_latch:
        direct.append("-DORCHARD_PEER_LATCH")
    if home36:
        direct.append("-DORCHARD_HOME_36")
    if rx_evidence:
        direct.append("-DORCHARD_RX_EVIDENCE")
    if rx_quality:
        direct.append("-DORCHARD_RX_QUALITY")
    if rx_info:
        direct.append("-DORCHARD_PEER_RX_INFO")
    if single_visit:
        direct.append("-DORCHARD_SINGLE_VISIT")
    if rx_erp:
        direct.append("-DORCHARD_RX_ERP")
    if claim_turns:
        direct.append("-DORCHARD_PEER_TURNS")
    if defer_home:
        direct.append("-DORCHARD_DEFER_HOME")
    if controller_peer:
        direct.append("-DORCHARD_CONTROLLER_PEER")
    if private_station:
        direct.append("-DORCHARD_PEER_STATION")
    if revision in CONTROLLERS:
        direct.append("-DORCHARD_HOST_MAILBOX")
    if revision == 18:
        direct.append("-DORCHARD_PEER_FUSION")
        if board and board.kind in ("proof","step","bridge","dock"):
            direct.append("-DORCHARD_REGION_REVIEW")
            if board.kind in ("bridge","dock"):
                direct.append("-DORCHARD_PAIRED_ANTENNA")
            if board.kind in ("step","bridge","dock"):
                direct.append("-DORCHARD_STATION_DEFAULTS")
    clang(["-I", ROOT/"radio/native", *cpp, *direct, "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897",
           "-DSTA_SUPPORT", "-DUAP_SUPPORT", "-DDEBUG_LEVEL1", "-isystem", tmp/MLAN,
           "-Wall", "-Wextra", "-Werror", "-include", "NativeApple.hpp", "-include", "PeerVisit.hpp",
           "-x", "c++", "/dev/null"], cxx=True)
    # Binding-11 already uses PeerCommand for the station address readback.
    # Match its kernel flags only in the unmodified, single-interface tree.
    station = ["-DORCHARD_SINGLE_STATION"] if revision != 7 else []
    baseline = diagnostics(source, station)
    trial = diagnostics(tmp, direct)
    for warning, count in (trial - baseline).items():
        print(f"New ({count}): {warning}")
    require(not trial - baseline, "New compiler diagnostics in the peer experiment")
    print(f"Syntax checked {len(UNITS)} MLAN units + C++ host. Warnings: {sum(baseline.values())} normal,"
          f" {sum(trial.values())} experimental.", flush=True)
    if revision in CONTROLLERS:
        link_host(source, tmp, core, cpp, direct, trial, revision, slow_host=slow_host, board=board, device=device,
                  independent=independent,policy=policy,channel_map=channel_map,wireless_medium=wireless_medium,
                  hotspot=hotspot, late_notice=late_notice)
    if tx_receipt:
        # link_host overlays policy and channel receipts after the syntax check.
        expected_pcie = ("647197c06eae0a1dcecb377cd1ee113f3e641a1e0c2af6d9384d8765ee791378" if tx_drain else
                         "18429e9b2328a98bc5600cf3024007230de67de39802d70f143e9ab1c07007ce")
        require(sha256((tmp/MLAN/"mlan_pcie.c").read_bytes()).hexdigest() ==
                expected_pcie and
                sha256((tmp/MLAN/"mlan_main.h").read_bytes()).hexdigest() ==
                "6b9d9187b59fa81f6e9ae9d61e50a954d1648678a31c46c395af0bfb25647f88",
                "Policy or channel overlay changed the reviewed TX receipt path")
    if policy:
        direct.append("-DORCHARD_PEER_POLICY")
        if channel_map:
            direct.append("-DORCHARD_CHANNEL_MAP")
    # Drop unused transport routines in LLVM, before emitting UBSan callback
    # type prefixes. Mach-O dead_strip detached a prefix in the IOCTL test.
    sanitize = ["-O1", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
                "-fno-sanitize-recover=all", "-flto"]
    if threads:
        sanitize = ["-O1", "-gline-tables-only", "-fno-omit-frame-pointer", "-fsanitize=thread", "-flto"]
        print("Host fixtures under ThreadSanitizer (separate from ASan/UBSan).", flush=True)
    ring = []
    if revision in CONTROLLERS:
        test_flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-I", ROOT/"radio/peer", *sanitize]
        if peer_start:
            flags = [*test_flags, "-DORCHARD_PEER_START", "-D__IO80211_TARGET=150200", "-D__MAC_15_2=150200",
                     "-I", tmp/"controller/orchard", "-I", source/"wcl/AirportItlwm",
                     *["-DORCHARD_"+key for key in ("CONFIRM", "JOIN", "SINGLE_STATION", "PERSONAL",
                                                   "CHANNEL", "SESSION", "RECOVERY", "TOGGLE")]]
            fixtures = ["native_station"]
            if hotspot:
                flags.append("-DORCHARD_HOTSPOT_TEST")
                fixtures.append("native_wifi")
            if late_notice:
                flags.append("-DORCHARD_LATE_NOTICE_TEST")
            for name in fixtures:
                test = tmp/name
                clang([*flags, ROOT/"tests"/(name+".cpp"), "-o", test], cxx=True)
                subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        if private_station:
            test = tmp/"peer-station"
            clang([*test_flags, *direct, "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897", "-DSTA_SUPPORT",
                   "-DUAP_SUPPORT", "-isystem", tmp/MLAN, "-I", source/"orchard",
                   "-Wno-gnu-variable-sized-type-not-at-end", ROOT/"tests/peer_station.cpp", "-o", test], cxx=True)
            subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        test = tmp/"peer-outbox"
        clang([*test_flags, *direct, ROOT/"tests/peer_outbox.cpp", "-o", test], cxx=True)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        test = tmp/"peer-groups"
        clang([*test_flags, *direct, ROOT/"tests/peer_groups.cpp", "-o", test], cxx=True)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        scratch = ["-DORCHARD_SCRATCH_TEST"]
        for folder, options in ((source/WIFI, scratch if revision==18 else []), (tmp/"controller"/WIFI, scratch)):
            test = tmp/("reference-upload" if folder==source/WIFI else "peer-upload")
            clang([*test_flags, *options, "-I", folder, ROOT/"tests/firmware_fault_test.cpp",
                   folder/"MarvellW8897FirmwareProtocol.cpp", "-o", test], cxx=True)
            subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        test = tmp/"peer-scratch"
        clang([*test_flags, "-I", tmp/"controller"/WIFI, "-DORCHARD_SCRATCH_TEST",
               "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897",
               "-DSTA_SUPPORT", "-DUAP_SUPPORT", "-DDEBUG_LEVEL1", *direct, "-isystem", tmp/MLAN,
               ROOT/"tests/peer_scratch.cpp", "-o", test], cxx=True)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        from station_span import station_callbacks
        station_callbacks(tmp/"controller", tmp/"controller")
        if revision == 18:
            test_flags.append("-DORCHARD_MAPPED")
        test = tmp/"station-span"
        clang([*test_flags, "-I", tmp/"controller", "-I", tmp/"controller"/WIFI,
               ROOT/"tests/station_span.cpp", "-o", test], cxx=True)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        clang([*test_flags, "-I", tmp/"controller", "-I", tmp/"controller"/WIFI,
               "-DORCHARD_STATION_RING", "-c", ROOT/"tests/station_span.cpp",
               "-o", tmp/"station-ring.o"], cxx=True)
        ring = ["-DORCHARD_STATION_RING", tmp/"station-ring.o", "-lc++"]
    for name in ("port", "owner"):
        test = tmp/f"peer-{name}-test"
        station_flags = ["-DORCHARD_PEER_STATION"] if private_station else []
        station_flags.extend(standby_flags)
        if name=="port":
            station_flags.extend(port_flags)
            if flow:
                station_flags.append("-DORCHARD_PEER_REPLY_TEST")
        if name=="owner" and controller_peer:
            station_flags.append("-DORCHARD_CONTROLLER_PEER")
        if home36:
            station_flags.append("-DORCHARD_HOME_36")
        if rx_evidence:
            station_flags.append("-DORCHARD_RX_EVIDENCE")
        if rx_erp:
            station_flags.append("-DORCHARD_RX_ERP")
        if claim_turns:
            station_flags.append("-DORCHARD_PEER_TURNS")
        if policy and name=="owner":
            station_flags.append("-DORCHARD_PEER_POLICY")
            if channel_map:
                station_flags.append("-DORCHARD_CHANNEL_MAP")
        clang(["-std=c++17", "-Wall", "-Wextra", "-Werror", "-fno-rtti", "-fno-exceptions",
               "-DORCHARD_PEER_FIXTURE", "-I", ROOT/"radio/peer", *station_flags, *sanitize, ROOT/f"tests/peer_{name}.cpp",
               "-o", test], cxx=True)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
    visit = tmp/"visit.o"
    protocol = []
    for role in ("protocol", "create"):
        output = tmp/(role+".o")
        clang(["-std=c++17", "-Wall", "-Wextra", "-Werror", "-fno-rtti", "-fno-exceptions",
               "-I", ROOT/"radio/peer", *sanitize, "-c", ROOT/f"tests/peer_{role}.cpp",
               "-o", output], cxx=True)
        protocol.append(output)
    host_flags = ["-std=c++17", "-Wall", "-Wextra", "-Werror", "-fno-rtti", "-fno-exceptions",
                  "-DMLAN_64BIT", "-DPCIE", "-DPCIE8897", "-DSTA_SUPPORT", "-DUAP_SUPPORT", *direct,
                  "-D__IO80211_TARGET=150200", "-D__MAC_15_2=150200", "-isystem", tmp/MLAN,
                  "-I", source/"wcl/AirportItlwm", "-I", ROOT/"radio/native", "-I", ROOT/"radio/peer",
                  *sanitize, "-c"]
    clang([*host_flags, ROOT/"tests/peer_visit.cpp", "-o", visit], cxx=True)
    if revision in CONTROLLERS:
        gate = tmp/"gate.o"
        clang([*host_flags, "-DDEBUG_LEVEL1", ROOT/"tests/peer_gate.cpp", "-o", gate], cxx=True)
        protocol.append(gate)
    for unit in ("legacy_rx", "sta_rx"):
        test = tmp / ("peer-" + unit)
        flags = ["-DORCHARD_LEGACY_RX"] if unit == "legacy_rx" else []
        clang([*core, *direct, *flags, "-I", tmp / MLAN, *sanitize, tmp/MLAN/f"mlan_{unit}.c",
               ROOT/"tests/peer_ipv6.c", "-o", test])
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
    for direction, units, tree in (("clock", ["cmdevt"], source), ("clock", ["cmdevt"], tmp),
                                   ("dwell", ["cmdevt"], source), ("dwell", ["cmdevt"], tmp),
                                   ("lifetime", ["init"], tmp), ("tx", ["shim", "txrx", "sta_tx", "scan"], tmp),
                                   ("rx", ["txrx", "cmdevt"], tmp)):
        stock = ["-DORCHARD_STOCK_"+direction.upper(), *station] if tree == source else []
        test = tmp / (f"peer-{direction}-stock" if stock else f"peer-{direction}")
        objects = [visit] if direction == "dwell" and not stock else []
        if direction == "tx":
            objects.extend(ring)
        clang([*core, *direct, *stock, "-I", tree / MLAN, *sanitize, *objects,
               *[tree / MLAN / f"mlan_{u}.c" for u in units],
               ROOT / f"tests/peer_{direction}.c", "-o", test])
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
    if revision in CONTROLLERS:
        test = tmp/"peer-channel-policy"
        clang([*core, *direct, "-I", tmp/MLAN, *sanitize, tmp/MLAN/"mlan_cmdevt.c",
               ROOT/"tests/peer_policy.c", "-o", test])
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
    # Both fixtures use the station's debug-level declarations. The radio
    # fixture includes mlan_pcie.c to reach its file-local response routine.
    flags = [*core, *direct, "-DDEBUG_LEVEL1", "-I", tmp / MLAN, *sanitize]
    # One compiler and one timeout per source.  A throttled Surface can
    # exceed a single invocation's timeout even with every unit healthy.
    for index, unit in enumerate(UNITS, 1):
        clang([*flags, "-c", tmp / MLAN / f"mlan_{unit}.c"])
        if index % 9 == 0 or index == len(UNITS):
            print(f"Sanitized MLAN objects: {index}/{len(UNITS)}", flush=True)
    if device:
        # Run the same slot checks at both IOCTL and command construction.
        # Leave the broad synthetic tests free to supply negative inputs.
        special = [*flags, "-DORCHARD_SLOT_REHEARSAL"]
        units = {"cmdevt","shim"}
        for unit in sorted(units):
            clang([*special, "-c", tmp/MLAN/f"mlan_{unit}.c","-o", tmp/f"slot-{unit}.o"])
        objects = [tmp/(f"slot-{u}.o" if u in units else f"mlan_{u}.o") for u in UNITS]
        test = tmp/"slot-check"
        clang([*special,ROOT/"tests/peer_profile.c",*objects,"-o",test],timeout=1800)
        subprocess.run([test],cwd=tmp,timeout=run_limit,check=True)
        if policy:
            test = tmp/"policy-queue"
            queues = [obj for obj in objects if obj.name!="mlan_pcie.o"]
            clang([*special,"-DORCHARD_POLICY_QUEUE",ROOT/"tests/peer_radio.c",*queues,"-o",test],timeout=1800)
            subprocess.run([test],cwd=tmp,timeout=run_limit,check=True)
            if channel_map:
                # The test transport adds two adapter-owned command cells.
                # Recompile every MLAN user of this private layout together.
                visit_flags = [*special, "-DORCHARD_VISIT_REHEARSAL"]
                sender = tmp/"visit_cmdevt.c"
                subprocess.run(["/usr/bin/patch", "-F", "0", "-o", sender,
                                tmp/MLAN/"mlan_cmdevt.c", ROOT/"trials/peer-visit-dispatch.patch"],
                               cwd=tmp, check=True, timeout=15)
                visits = []
                for unit in UNITS:
                    if unit == "pcie":
                        continue
                    obj = tmp/f"visit-{unit}.o"
                    unit_source = sender if unit == "cmdevt" else tmp/MLAN/f"mlan_{unit}.c"
                    clang([*visit_flags, "-c", unit_source, "-o", obj])
                    visits.append(obj)
                worker = tmp/"visit-worker.o"
                clang([*host_flags, "-DORCHARD_SLOT_REHEARSAL", "-DORCHARD_VISIT_REHEARSAL",
                       ROOT/"tests/peer_visit_queue.cpp", "-o", worker], cxx=True)
                test = tmp/"visit-queue"
                clang([*visit_flags, "-DORCHARD_POLICY_QUEUE", ROOT/"tests/peer_radio.c",
                       ROOT/"radio/peer/PeerVisitTransport.c", *visits, worker, "-lc++", "-o", test],
                      timeout=1800)
                subprocess.run([test],cwd=tmp,timeout=run_limit,check=True)
    for name in ("profile", "radio"):
        objects = [tmp/f"mlan_{u}.o" for u in UNITS if u != "pcie" or name == "profile"]
        if name == "radio":
            objects.extend((*protocol, *(ring or ["-lc++"]), "-lz"))
        test = tmp/f"peer-{name}"
        # Whole-driver sanitizer LTO can take over two minutes at low priority.
        clang([*flags, ROOT/f"tests/peer_{name}.c", *objects, "-o", test], timeout=1800 if slow_host else 900)
        subprocess.run([test], cwd=tmp, timeout=run_limit, check=True)
        if name == "radio" and home36 and not single_visit:
            # Exercise a second, fixture-only projector. The device and the
            # ordinary full radio test above retain the two-EAW rule.
            visit = tmp/"peer-radio-intra"
            clang([*flags, "-DORCHARD_INTRA_EAW", ROOT/"tests/peer_radio.c", *objects, "-o", visit],
                  timeout=1800 if slow_host else 900)
            subprocess.run([visit], cwd=tmp, timeout=run_limit, check=True)
    print("No device access, peer registration, physical address assignment or AWDL transport.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_source", type=Path)
    parser.add_argument("peer_reference", type=Path)
    parser.add_argument("--board", type=Path, help="require a verified lease, PMU, audit, handoff, mirror or span board policy")
    parser.add_argument("--slow-host", action="store_true", help="Allow longer compiler and host fixture wall times")
    parser.add_argument("--thread-sanitizer", action="store_true", help="Run the controller host fixtures with TSan")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        check(args.native_source.resolve(strict=True), args.peer_reference.resolve(strict=True), Path(tmp).resolve(strict=True),
              slow_host=args.slow_host, threads=args.thread_sanitizer,
              board_source=args.board.resolve(strict=True) if args.board else None)
