import sys
import unittest
from contextlib import redirect_stdout
from io import StringIO
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from native_wifi_abi import peer_unsupported
from peer_controller import CREATE, check_station
import peer_layout as layout


class Family:
    def table(self, name, count):
        return 0, [(name,i) for i in range(count)]

    def family_names(self, value):
        family, i = value
        if family == "IO80211AWDLProtocol" and (i == 415 or i >= 500):
            return {"___cxa_pure_virtual"}
        return {"__ZN6Family9method%03dEv" % i}


def complete():
    table = {}
    for i in range(layout.COUNT):
        if i not in layout.LOCAL:
            table[i] = 1, "__ZN6Family9method%03dEv" % i
            continue
        prefix = "__ZN20OrchardPeerInterface"
        if i in layout.READERS or i in layout.WRITERS:
            prefix = layout.TEMPLATE[0 if i in layout.READERS else 1]
        table[i] = 14 if i >= 500 else 15, prefix+"9method%03dEv" % i
    return table


class PeerLayoutTests(unittest.TestCase):
    def test_port_and_output_routing(self):
        family = Family()
        family.symbols = {f"kernel{i}": i for i in range(372)}
        imports = family.symbols.keys() | layout.PORT_LINK
        table = {}
        for i in range(340):
            if i in layout.PORT_LOCAL:
                table[i] = 14 if i == 276 else 15, "__ZN15OrchardPeerPort9method%03dEv" % i
            else:
                table[i] = 1, "__ZN6Family9method%03dEv" % i
        with redirect_stdout(StringIO()):
            layout.check_port(family, table, imports, layout.PORT_LINK)
        for i in range(340):
            wrong = table | {i: table[(i+1)%340]}
            with self.subTest(i=i), self.assertRaises(ValueError):
                layout.check_port(family, wrong, imports, layout.PORT_LINK)
        for link in layout.PORT_LINK:
            with self.assertRaises(ValueError):
                layout.check_port(family, table, imports, layout.PORT_LINK-{link})
        with self.assertRaises(ValueError):
            layout.check_port(family, table, imports-{"kernel1"} | {"foreign"}, layout.PORT_LINK)
        with self.assertRaises(ValueError):
            layout.check_port(family, table | {275: (1,"__ZN6Family9method275Ev")}, imports, layout.PORT_LINK)

    def test_controller_overlay_preserves_station(self):
        for cls,count in (("OrchardInfra",655), ("MarvellW8897Controller",463), ("OrchardPort",340)):
            old = {i:(1,f"signature{i}") for i in range(count)}
            new = old.copy()
            if cls == "OrchardInfra":
                old[546],new[546] = (14, CREATE),(15, CREATE)
            check_station(old, new, cls)
            for i in range(count):
                with self.subTest(cls=cls, slot=i), self.assertRaises(ValueError):
                    check_station(old, new | {i:(15,"otherMethod")}, cls)
            with self.assertRaises(ValueError):
                check_station(old, new | {count:(15,"extraMethod")}, cls)

    def test_all_slots(self):
        valid = complete()
        layout.check_entries(Family(), valid)
        for i in range(layout.COUNT):
            wrong = valid.copy()
            wrong[i] = valid[(i+1)%layout.COUNT]
            with self.subTest(i=i), self.assertRaises(ValueError):
                layout.check_entries(Family(), wrong)
        del valid[415]
        with self.assertRaises(ValueError):
            layout.check_entries(Family(), valid)

    def test_typed_timing_methods_cannot_be_replaced_by_stubs(self):
        for i in layout.READERS | layout.WRITERS:
            table = complete()
            table[i] = 14, "__ZN20OrchardPeerInterface9method%03dEv" % i
            with self.assertRaises(ValueError):
                layout.check_entries(Family(), table)

    def test_peer_generation(self):
        names = [action+"AWDL_"+name for action in ("get","set") for name in (
            "SYNC_ENABLED", "SYNC_PARAMS", "SYNC_STATE", "PRESENCE_MODE",
            "MASTER_CHANNEL", "SYNCHRONIZATION_CHANNEL_SEQUENCE")]
        names.extend(f"getOP{i}" for i in range(51))
        methods = [dict(name=n,kind="CXXMethodDecl",virtual=True,pure=True,
                        type={"qualType":"IOReturn (void *)"}) for n in names]
        ast = dict(kind="CXXRecordDecl",name="IO80211AWDLProtocol",completeDefinition=True,inner=methods)
        code = peer_unsupported(ast)
        self.assertNotIn("AWDL_",code)
        self.assertEqual(code.count("kIOReturnUnsupported"),51)
        for change in (dict(inner=methods[:-1]), dict(name="IO80211InfraProtocol"),
                       dict(inner=[methods[0] | {"name":"setOTHER"}, *methods[1:]]),
                       dict(inner=[methods[1],*methods[1:]])):
            with self.assertRaises(ValueError):
                peer_unsupported(ast | change)
