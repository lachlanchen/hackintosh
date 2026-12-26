"""Build-time checks for the isolated binding-18 owner with the board's DMA and release policy."""
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path
import plistlib
import shlex
import subprocess

from native_layout import require

WIFI = Path("Contents/MacOS")
BASE = Path("build/xcode/Build/Products/Release/MarvellW8897Kext.kext/Contents")
MAPPER = tuple(WIFI/name for name in ("RadioMapper.inc", "RadioTrial.hpp", "StationDomain.hpp"))
GATE = tuple(Path("orchard")/name for name in (
    "BoardGate.inc", "DomainLease.hpp", "EngineReport.h", "RadioGate.inc", "TrialPeers.hpp"))
PMU = (Path("orchard/BootLimits.h"), Path("orchard/PmuReport.h"))
HANDOFF = (Path("orchard/RadioPhase.hpp"),)
SELECTION = (Path("orchard/StationOwnership.hpp"),Path("orchard/StationSelection.hpp"))
BARS = (Path("orchard/StationBars.hpp"),)
# Digests of the final controller headers, after the session, recovery
# and hotspot overlays. The client selection path must stay unchanged.
HOTSPOT = {
    "StationHotspot.inc": "0891b34fe2c30947ca3471023749f701bad81f109eb26bd26396c3b6ddaffe0e",
    "StationPolicy.inc": "466afad3801482a7b4d5538399c583b67ab8d1b40b2d1f8c2c21b10dc426609b",
    "StationBss.inc": "138ddd7b68a3035f3d501f8cff594a2b99d3bb52d6817fd9d2335a38b49f411d",
}
HOSTS = {
    "76dde57a7df7b1dc9af34baf98b379cd525d3dcdb1fa64cd164d0ad501af2ccc": "dock",
    "b07b0ea2d25d567ea8c12348513f38fe792ea61ca75f56862f54beda202c58ec": "bridge",
    "85465891c08839279adde8499bdb3ba674d0c9af58682a4286eb768c96e7ceb1": "step",
    "201b25fece67808650420d1c4d1369f3340f2174f7e32411d26a600ac1244b7e": "proof",
    "3d3e2d96624ef9cc4f2b8d02cd1f74556dd7075aff243b55a4a949d18fb094c5": "span",
    "8f477b49bab29e306de0830d914717b0900ab82043236354043ac91258ffcfa4": "lease",
    "14e39cba7d910add42685423b3fb39c12f82cbedf13bec5ebbafcf84f3169945": "pmu",
    "877b97c10d0912336b50222ee38d39d4618493395dbf76a4a5bc67aec8eb669a": "audit",
    "ca9a6d2faaf9598b70df5fdae49147657e85eb70b9d00d24d3352d5d9af3496c": "handoff",
    "9ba57a562b619dc40beea08e3a4ab54a64c89129d63a0870ea6134e9c4e5dde1": "mirror",
}


def regular(path):
    require(path.is_file() and path.resolve(strict=True) == path, "Not a plain board artifact")
    return path.read_bytes()


def hotspot_inputs(owner):
    headers = {name: owner/"orchard"/name for name in HOTSPOT}
    for name, path in headers.items():
        require(sha256(regular(path)).hexdigest() == HOTSPOT[name], f"Unexpected hotspot input: {name}")
    return headers


@dataclass(frozen=True)
class Board:
    root: Path
    kind: str

    @property
    def reference(self):
        return self.root/BASE/"MacOS/MarvellW8897Kext"

    @property
    def mapping(self):
        return "span" if self.kind in ("proof","step","bridge","dock") else self.kind

    @property
    def policy(self):
        extra = PMU if self.mapping in ("pmu","audit","handoff","mirror","span") else ()
        if self.mapping in ("handoff","mirror","span"):
            extra += HANDOFF
        if self.mapping in ("mirror","span"):
            extra += SELECTION
        return MAPPER + GATE + extra + (BARS if self.mapping=="span" else ())

    @property
    def flags(self):
        extra = ["-DORCHARD_HOST_SURVEY", "-DORCHARD_BOOT_LIMITS", "-DORCHARD_PMU_WINDOW"]
        return ["-DORCHARD_DOMAIN_LEASE"] + (extra if self.mapping in ("pmu","audit","handoff","mirror","span") else [])

    @classmethod
    def checked(cls, root, station, revision):
        from check_peer_build import host_sources
        from stage_fusion import WIFI_BIN, WIFI_INFO
        from stage_lease_all import CHANGES, PMU_CHANGES
        from stage_audit import CHANGES as AUDIT_CHANGES
        from stage_link import WIFI as HANDOFF_WIFI
        from stage_owner import MIRROR_WIFI, SPAN_WIFI, PROOF_WIFI, STEP_WIFI, BRIDGE_WIFI
        from stage_dock import WIFI as DOCK_WIFI
        from stage_paths_all import RADIO

        require(revision == 18, "A board comparison requires the mapped Fusion station")
        kind = HOSTS.get(host_sources(root))
        require(kind is not None, "Unknown board policy source set")
        board = cls(root, kind)
        pinned = {"lease": CHANGES[WIFI_BIN], "pmu": PMU_CHANGES[WIFI_BIN],
                  "audit": AUDIT_CHANGES[WIFI_BIN], "handoff": HANDOFF_WIFI, "mirror": MIRROR_WIFI, "span": SPAN_WIFI, "proof": PROOF_WIFI,
                  "step": STEP_WIFI, "bridge": BRIDGE_WIFI, "dock": DOCK_WIFI}[kind]
        require(sha256(regular(board.reference)).hexdigest() == pinned,
                "Wrong board station binary")
        info = regular(root/BASE/"Info.plist")
        require(sha256(info).hexdigest() == RADIO[WIFI_INFO] and
                plistlib.loads(info)["OSBundleLibraries"] ==
                plistlib.loads(regular(station.parent.parent/"Info.plist"))["OSBundleLibraries"],
                "Board station libraries changed")
        return board

    def startup(self, mlan):
        """Share the tested reply parser, never the station's slot owner or status hook."""
        if self.kind not in ("proof","step","bridge","dock"):
            return
        from check_peer_build import MLAN, copy_checked
        require(mlan.resolve(strict=True)==mlan and mlan!=self.root/MLAN,
                "Expected a separate peer build directory")
        for name,digest in (
            ("PeerStartup.h","83db8f0621850ae4052ec361210726b1a6c54c052c2ef2a8d1f127229a69ddbc"),
            ("StartupRegion.h","b8e67290c3cb9ae84d9435c27dfae01c084fa8272d41ada503ef47d8573a89a5"),
        ):
            require(not (mlan/name).exists() and not (mlan/name).is_symlink(),"Duplicate startup header")
            copy_checked(self.root/MLAN/name,mlan/name,digest)
        if self.kind in ("step","bridge","dock"):
            copy_checked(self.root/MLAN/"StationDefaults.h",mlan/"StationDefaults.h",
                         "7ea6402441574250f7aa356ae69026f1a3e42d21c93dd2cc9371335324c524ef")
        if self.kind=="dock":
            self.check_secondary()
        if self.kind in ("bridge","dock"):
            overlay=Path(__file__).resolve().parents[1]/"trials/paired-antenna.patch"
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",overlay],cwd=mlan.parents[1],check=True,
                           stdin=subprocess.DEVNULL,timeout=10)
        # The peer branch independently owns mlan_main.h. Place the local
        # diagnostic word next to its secondary owner in every translation unit.
        header=mlan/"mlan_main.h"
        before=regular(header)
        field=b"\tt_void *orchard_secondary_owner;\n"
        require(before.count(field)==1 and b"orchard_start_note" not in before,
                "Unexpected peer startup owner")
        header.write_bytes(before.replace(field,field+b"\tt_u32 orchard_start_note;\n"))

    def check_secondary(self):
        from check_peer_build import MLAN, ROOT
        for name in ("PeerCommand.h","PeerAddress.h","PeerSecondary.h","PeerSecondaryHost.h","RoleMode.h"):
            expected=regular(ROOT/"radio/peer"/name)
            if name=="RoleMode.h":
                # Remove exactly the new, inactive device branch when checking
                # the already built, station-only Dock source.
                branch=b'#elif defined(ORCHARD_PEER_DEVICE)\n#include "PeerTarget.h"\n'
                require(expected.count(branch)==1,"Missing peer device build guard")
                expected=expected.replace(branch,b"")
            if name=="PeerSecondaryHost.h":
                # The station patch declares its separate startup diagnostic.
                # Neither its observer nor the role-survey owner goes into the peer.
                anchor=b'#include "RoleMode.h"\n'
                require(expected.count(anchor)==1, "Missing secondary mode selection")
                expected=expected.replace(anchor,anchor+b"#define ORCHARD_REGION_REVIEW 1\nt_u32 orchard_start_note(void *);\n")
            require(regular(self.root/MLAN/name)==expected,
                    "Dock and peer secondary policies differ: "+name)

    def apply(self, owner):
        # Only the policy goes into a fresh owner overlay. The station
        # survey and the peer controller must never share the second slot.
        require(self.kind in HOSTS.values() and owner.resolve() != self.root and
                (owner/WIFI/"MarvellW8897Controller.cpp").is_file() and
                not (owner/WIFI/"MarvellW8897EmbeddedFirmware.cpp").exists() and
                not (owner/"Contents/info.plist").exists(), "Invalid peer overlay")
        if self.kind in ("step","bridge","dock"):
            patch=Path(__file__).resolve().parents[1]/"trials/paired-defaults.patch"
            subprocess.run(["/usr/bin/patch","-F","0","-p1","-i",patch],cwd=owner,check=True,
                           stdin=subprocess.DEVNULL,timeout=10)
        for name in self.policy:
            dest = owner/name
            require(dest.parent.resolve(strict=True) == owner.resolve()/name.parent and
                    not dest.is_symlink() and (not dest.exists() or dest.is_file()),
                    "Invalid policy destination")
            data = regular(self.root/name)
            if dest.exists():
                dest.unlink()
            with dest.open("xb") as f:
                f.write(data)

    def dependencies(self, owner, reports, *, device=False, independent=False, policy=False, hotspot=False):
        # A stale sibling reached via a quoted include can compile and link
        # successfully. Require the actual header paths from every object.
        expected = {name.name: (owner/name).resolve(strict=True) for name in self.policy}
        if hotspot:
            require(device and independent and policy, "Hotspot parser requires the independent peer driver")
            expected.update(hotspot_inputs(owner))
        if independent:
            require(device and self.kind=="dock","Automatic station must be a separate peer device build")
            source=Path(__file__).resolve().parents[1]/"radio/fusion"
            for name in ("IndependentBoot.hpp", "IndependentGate.inc"):
                expected[name]=(source/name).resolve(strict=True)
        if self.mapping in ("handoff","mirror","span"):
            gate=owner/"orchard/NativeGate.inc"
            expected[gate.name]=gate.resolve(strict=True)
            data=regular(gate)
            controller=regular(owner/WIFI/"MarvellW8897Controller.cpp")
            marker={"mirror":b"selection-v3","span":b"span-v4","handoff":b"lease-v1"}[self.mapping]
            if device:
                require(self.kind=="dock" and data.count(b'!setProperty("OrchardStationRoles","peer-home-v1")')==1
                        and data.count(b'!marked(device,"orchard,station-roles")')==1
                        and data.count(b'!marked(device,"orchard,peer-home")')==1,
                        "Missing private peer admission policy")
            else:
                require(b'OrchardStationRoles' not in data and b'orchard,station-roles' not in data and
                        b'orchard,peer-home' not in data,"Unexpected activation marker in retained peer gate")
            if independent:
                require(b'!marked(device,"orchard,independent-station")' in data and
                        b'AttachStationV18' not in data and b'Check8897HostMapping' not in data and
                        b'#include "IndependentGate.inc"' in data and
                        b'!scheduleBoot(*device)' in data, "Unexpected automatic startup path")
            claim=regular(expected["IndependentGate.inc"]) if independent else data
            require(b'!setProperty("OrchardRadioHandoff","'+marker+b'")' in data and
                    claim.count(b'trial.claimMapped(')==1 and
                    controller.count(b'!handoffRadio(')==4,
                    "Missing or mixed retained peer gate")
            if self.mapping=="span":
                bars=regular(owner/WIFI/"MarvellW8897PciBars.cpp")
                require(bars==regular(self.root/WIFI/"MarvellW8897PciBars.cpp") and
                        bars.count(b"stationBars(*pciDevice,state,kIOMemoryMapperNone)")==1 and
                        b"register-descriptor" not in bars, "Different station BAR mapping")
            if self.mapping in ("mirror","span"):
                require(controller.count(b"!handoffRadio(fPCIDevice,this)")==2 and
                        b"fusion::mapperOwner(" in data and b"fusion::stationSelection(" in data and
                        data.count(b'copyProperty("iommu-selection")')==1 and
                        b'const uint32_t zero=0,selected=0x11;' in data and
                        b'data->isEqualTo(&selected,sizeof(selected))' in data and b"owner-v2" not in data and
                        b"lease-v1" not in data, "Incomplete peer mapper selection")
        if self.kind in ("step","bridge","dock"):
            expected["StationDefaults.h"]=(owner.parent/"nxp-mwifiex/mlan/StationDefaults.h").resolve(strict=True)
        if self.kind=="dock":
            self.check_secondary()
            peer=Path(__file__).resolve().parents[1]/"radio/peer"
            for name in ("PeerSecondaryHost.h","RoleMode.h"):
                expected[name]=(peer/name).resolve(strict=True)
            if device:
                for name in ("PeerDeviceStatus.h","PeerTarget.h","PeerHome.h"):
                    expected[name]=(peer/name).resolve(strict=True)
                if policy:
                    require(independent,"Policy observer requires independent startup")
                    for name in ("PeerPolicyHost.h","PeerPolicyPump.inc"):
                        expected[name]=(peer/name).resolve(strict=True)
        seen = set()
        for report in reports:
            target, sep, files = report.read_text().replace("\\\n", " ").partition(":")
            require(sep and shlex.split(target) == [report.stem] and files.strip(),
                    "Missing controller dependencies")
            for raw in shlex.split(files):
                path = Path(raw)
                require(hotspot or path.name != "StationHotspot.inc", "Unexpected hotspot policy")
                if path.name in expected:
                    require((report.parent/path).resolve(strict=True) == expected[path.name],
                            "Controller or mapper used a different policy header")
                    seen.add(path.name)
                require(path.name not in {"RoleOwner.inc", "RoleLink.h", "RoleSurvey.h"},
                        "Station and peer owners cannot share the second role")
        require(seen == set(expected), "Incomplete controller policy: " + str(sorted(set(expected)-seen)))
        for path in self.policy:
            staged=regular(owner/path)
            if independent and path == Path("orchard/RadioGate.inc"):
                require(sha256(staged).hexdigest()=="3a7f7cca473e0220b091df1969d3f54c3ae5c23f88f85c28d232844d173db100",
                        "Unexpected independent gate")
            else:
                require(regular(self.root/path)==staged,"Policy changed during compilation")
