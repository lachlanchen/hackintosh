from pathlib import Path
import shlex
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from peer_board import BARS, Board, GATE, HANDOFF, MAPPER, PMU, SELECTION, WIFI


class BoardTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name).resolve()
        self.root = self.temp/"board"
        self.owner = self.temp/"peer experiment"
        for path in (self.root, self.owner):
            (path/WIFI).mkdir(parents=True)
            (path/"orchard").mkdir()
            (path/WIFI/"MarvellW8897Controller.cpp").write_bytes(b"controller")
        for name in MAPPER + GATE + PMU + HANDOFF + SELECTION + BARS:
            (self.root/name).write_bytes(name.name.encode())
        self.board = Board(self.root, "lease")

    def report(self, name, paths):
        file = self.temp/(name+".o.d")
        deps = [shlex.quote(str(p)) for p in paths]
        file.write_text(name+".o: " + " \\\n  ".join(deps))
        return file

    def test_owns_mapper_and_gate(self):
        for kind in ("lease", "pmu", "audit"):
            b = Board(self.root, kind)
            old = self.owner/MAPPER[0]
            old.write_bytes(b"earlier mapper")
            b.apply(self.owner)
            self.assertEqual(old.read_bytes(), MAPPER[0].name.encode())
            self.assertEqual("-DORCHARD_PMU_WINDOW" in b.flags, kind != "lease")
            self.assertEqual((self.owner/PMU[0]).is_file(), kind != "lease")
            reports = [self.report("main", [self.owner/p for p in b.policy[:3]]),
                       self.report("host", [self.owner/p for p in b.policy[3:]])]
            b.dependencies(self.owner, reports)
            reports[0].write_text("other.o: " + shlex.quote(str(old)))
            with self.assertRaisesRegex(ValueError, "Missing controller"):
                b.dependencies(self.owner, reports)

    def test_different_policy_and_mixed_role(self):
        self.board.apply(self.owner)
        active = [self.owner/p for p in self.board.policy]
        for case, inputs in (
            ("different policy", [*active, self.root/MAPPER[0]]),
            ("Incomplete", active[:-1]),
            ("Unexpected hotspot", [*active, self.root/"StationHotspot.inc"]),
            ("cannot share", [*active, self.root/"RoleLink.h"]),
            ("cannot share", [*active, self.root/"RoleOwner.inc"]),
            ("cannot share", [*active, self.root/"RoleSurvey.h"]),
        ):
            with self.subTest(case=case), self.assertRaisesRegex(ValueError, case):
                self.board.dependencies(self.owner, [self.report("bad", inputs)])
        active[0].write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "Policy changed"):
            self.board.dependencies(self.owner, [self.report("bad", active)])

    def test_retained_controller_and_gate_must_travel_together(self):
        board=Board(self.root,"handoff")
        self.assertIn("-DORCHARD_PMU_WINDOW",board.flags)
        board.apply(self.owner)
        gate=self.owner/"orchard/NativeGate.inc"
        data=b'!setProperty("OrchardRadioHandoff","lease-v1") trial.claimMapped('
        gate.write_bytes(data)
        active=[self.owner/p for p in board.policy]
        reports=[self.report("main",active+[gate])]
        with self.assertRaisesRegex(ValueError,"retained peer gate"):
            board.dependencies(self.owner,reports)
        (self.owner/WIFI/"MarvellW8897Controller.cpp").write_bytes(b"!handoffRadio("*4)
        board.dependencies(self.owner,reports)
        with self.assertRaisesRegex(ValueError,"Incomplete"):
            board.dependencies(self.owner,[self.report("old",active)])
        for invalid in (b"",data+b"OrchardStationRoles",data+b"orchard,station-roles",data+b"orchard,peer-home"):
            gate.write_bytes(invalid)
            with self.assertRaisesRegex(ValueError,"retained peer gate"):
                board.dependencies(self.owner,reports)

    def test_hotspot_checks_content_and_refuses_aliases(self):
        from hashlib import sha256
        from unittest.mock import patch
        from peer_board import HOTSPOT, hotspot_inputs

        headers = {name: self.owner/"orchard"/name for name in
                   ("StationPolicy.inc", "StationBss.inc", "StationHotspot.inc")}
        self.assertEqual(set(headers), set(HOTSPOT))
        for name, path in headers.items():
            path.write_bytes(name.encode())
        fixture = {name: sha256(path.read_bytes()).hexdigest() for name, path in headers.items()}
        with patch.dict(HOTSPOT, fixture):
            self.assertEqual(hotspot_inputs(self.owner), headers)
            for name, path in headers.items():
                path.write_bytes(b"stale")
                with self.assertRaisesRegex(ValueError, "Unexpected hotspot input"):
                    hotspot_inputs(self.owner)
                original = self.root/name
                original.write_bytes(name.encode())
                path.unlink()
                path.symlink_to(original)
                with self.assertRaisesRegex(ValueError, "Not a plain board artifact"):
                    hotspot_inputs(self.owner)
                path.unlink()
                path.write_bytes(original.read_bytes())

    def test_only_the_reviewed_dock_headers_are_shared(self):
        from check_peer_build import MLAN,ROOT
        board=Board(self.root,"dock")
        folder=self.root/MLAN
        folder.mkdir(parents=True)
        for name in ("RoleMode.h","PeerSecondaryHost.h","PeerCommand.h","PeerAddress.h","PeerSecondary.h"):
            data=(ROOT/"radio/peer"/name).read_bytes()
            if name=="PeerSecondaryHost.h":
                data=data.replace(b'#include "RoleMode.h"\n', b'#include "RoleMode.h"\n'
                                  b'#define ORCHARD_REGION_REVIEW 1\nt_u32 orchard_start_note(void *);\n')
            if name=="RoleMode.h":
                data=data.replace(b'#elif defined(ORCHARD_PEER_DEVICE)\n#include "PeerTarget.h"\n',b'')
            (folder/name).write_bytes(data)
        board.check_secondary()
        for path in folder.iterdir():
            data=path.read_bytes()
            path.write_bytes(data+b"\n")
            self.assertRaises(ValueError,board.check_secondary)
            path.write_bytes(data)

    def test_peer_uses_both_selection_headers_without_station_survey(self):
        self.selection("mirror")
        self.selection("span")
        self.selection("proof")

    def selection(self,kind):
        board=Board(self.root,kind)
        board.apply(self.owner)
        gate=self.owner/"orchard/NativeGate.inc"
        gate.write_bytes(b'!setProperty("OrchardRadioHandoff","selection-v3") trial.claimMapped('
                         b' fusion::mapperOwner( fusion::stationSelection( copyProperty("iommu-selection")'
                         b' const uint32_t zero=0,selected=0x11; data->isEqualTo(&selected,sizeof(selected))')
        source=self.owner/WIFI/"MarvellW8897Controller.cpp"
        source.write_bytes(b"!handoffRadio("*2+b"!handoffRadio(fPCIDevice,this)"*2)
        if board.mapping=="span":
            gate.write_bytes(gate.read_bytes().replace(b"selection-v3",b"span-v4"))
            bars=WIFI/"MarvellW8897PciBars.cpp"
            sample=b"stationBars(*pciDevice,state,kIOMemoryMapperNone)"
            (self.root/bars).write_bytes(sample)
            (self.owner/bars).write_bytes(b"stale")
        active=[self.owner/p for p in board.policy]+[gate]
        good=self.report(kind,active)
        if board.mapping=="span":
            with self.assertRaisesRegex(ValueError,"BAR mapping"):
                board.dependencies(self.owner,[good])
            (self.owner/bars).write_bytes(sample)
        board.dependencies(self.owner,[good])
        saved=gate.read_bytes()
        for old in (b'copyProperty("iommu-selection")',b"selected=0x11",b"sizeof(selected)"):
            gate.write_bytes(saved.replace(old,b"stale"))
            with self.assertRaisesRegex(ValueError,"mapper selection"):
                board.dependencies(self.owner,[good])
        gate.write_bytes(saved)
        for header in SELECTION+(BARS if board.mapping=="span" else ()):
            partial=[p for p in active if p!=self.owner/header]
            with self.assertRaisesRegex(ValueError,"Incomplete"):
                board.dependencies(self.owner,[self.report("partial",partial)])
        with self.assertRaisesRegex(ValueError,"cannot share"):
            board.dependencies(self.owner,[self.report("mixed",active+[self.root/"RoleSurvey.h"])])
        source.write_bytes(b"!handoffRadio("*4)
        with self.assertRaisesRegex(ValueError,"mapper selection"):
            board.dependencies(self.owner,[good])

    def test_no_installable_or_aliased_destination(self):
        for marker in (WIFI/"MarvellW8897EmbeddedFirmware.cpp", Path("Contents/info.plist")):
            (self.owner/marker).touch()
            with self.assertRaisesRegex(ValueError, "Invalid peer"):
                self.board.apply(self.owner)
            (self.owner/marker).unlink()
        with self.assertRaises(ValueError):
            self.board.apply(self.root)
        (self.owner/MAPPER[0]).symlink_to(self.root/MAPPER[0])
        with self.assertRaisesRegex(ValueError, "Invalid policy"):
            self.board.apply(self.owner)
        self.assertEqual((self.root/MAPPER[0]).read_bytes(), MAPPER[0].name.encode())

    def test_reject_other_target_before_compilation(self):
        with self.assertRaisesRegex(ValueError, "mapped Fusion"):
            Board.checked(self.root, self.owner, 12)
        with self.assertRaisesRegex(ValueError, "Unknown board"):
            Board.checked(self.root, self.owner, 18)


if __name__ == "__main__":
    unittest.main()
