import sys
import unittest
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]/"tools"))
from native_wifi_abi import peer_unsupported
from peer_controller import CREATE, MANAGEMENT_LINK, check_management, check_station
from peer_controller import ACTION_EVENT, ACTION_INPUT, verify_action_call, verify_action_layout
from peer_controller import PEER_INPUT, verify_action_consumer
from peer_controller import REFERENCE_LINK, check_reference
from peer_controller import GET_REFERENCE, SET_REFERENCE, check_reference_calls
from boot_imports import check_table, references
import peer_layout as layout
import peer_dispatch as dispatch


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
    def test_bind_guard_requires_relay(self):
        from check_peer_build import check
        with self.assertRaisesRegex(ValueError, "Guarded binding requires deferred binding"):
            check(None, None, None, bind_guard=True)
        with self.assertRaisesRegex(ValueError, "Hotspot overlay requires guarded binding"):
            check(None, None, None, hotspot=True)
        with self.assertRaisesRegex(ValueError, "Late station notice requires guarded hotspot"):
            check(None, None, None, late_notice=True)
        with self.assertRaisesRegex(ValueError, "Peer TX yield requires"):
            check(None, None, None, tx_yield=True)
        with self.assertRaisesRegex(ValueError, "Peer child identity requires"):
            check(None, None, None, child_id=True)

    def test_linked_bind_variants_must_not_mix(self):
        from build_peer_device import check_bind_symbols, FOLLOW_SYMBOLS, REPEAT_SYMBOLS
        legacy = ("__ZN15OrchardPeerPort14bindRegisteredERj", "__ZN15OrchardPeerPort5gatedENS_4StepE")
        guarded = (legacy[0]+"20OrchardPeerBindCheck", legacy[1]+"PK20OrchardPeerBindCheck",
                   "__ZNK15OrchardPeerPort9sameChildEP7__ifnet",
                   "__ZN15OrchardPeerPort4Turn7handoffENS_4StepE20OrchardPeerBindCheckRP7__ifnet")
        for mask in range(64):
            symbols = {name for i, name in enumerate(legacy+guarded) if mask & (1 << i)}
            for relay, guard in ((False, False), (True, False), (True, True), (False, True)):
                valid = (relay and mask == (60 if guard else 3)) or (not relay and not guard and mask in (0, 2))
                with self.subTest(mask=mask, relay=relay, guard=guard):
                    if valid:
                        check_bind_symbols(symbols, relay=relay, bind_guard=guard)
                    else:
                        with self.assertRaises(ValueError):
                            check_bind_symbols(symbols, relay=relay, bind_guard=guard)
        parser = "__ZN7orchard4wifi18transitionPersonalEPKhm"
        check_bind_symbols({*guarded,parser}, relay=True, bind_guard=True, hotspot=True)
        notice = ("__ZN12OrchardInfra17deferAvailabilityEv", "__ZN12OrchardInfra18repeatAvailabilityEv",
                  "__ZNK12OrchardInfra21canRepeatAvailabilityEv", "__ZN12OrchardInfra12availabilityEbb")
        before = {*guarded, parser, *notice}
        after = before | {"_orchard_peer_yield_once"}
        guarded_child = after | {"__ZNK15OrchardPeerPort13originalChildEP7__ifnet"}
        policy = dict(relay=True, bind_guard=True, hotspot=True, late_notice=True, tx_yield=True)
        check_bind_symbols(guarded_child, child_id=True, **policy)
        early = {"__ZN15OrchardPeerPort4Turn12addressChildEv",
                 "__ZNK15OrchardPeerPort14attachingChildEP7__ifnet"}
        check_bind_symbols(guarded_child | early, child_id=True, flow=True, **policy)
        delivery = {"__ZN15OrchardPeerPort8DeliveryC1ERS_b", "__ZN15OrchardPeerPort8DeliveryD1Ev",
                    "_orchard_follow_completion"}
        ready = guarded_child | early
        check_bind_symbols(ready | delivery, child_id=True, flow=True, reply=True, **policy)
        pair = {"_orchard_burst_hold", "__ZL21orchard_append_commitP14orchard_outboxP19orchard_publicationPK25orchard_peer_registrationyi"}
        for candidate in (pair, set(), *({item} for item in pair)):
            for enabled in (False, True):
                options = dict(child_id=True, flow=True, reply=True, burst=enabled, **policy)
                names = ready | delivery | candidate
                if candidate == (pair if enabled else set()):
                    check_bind_symbols(names, **options)
                else:
                    with self.assertRaises(ValueError):
                        check_bind_symbols(names, **options)
        with self.assertRaises(ValueError):
            check_bind_symbols(ready | pair, child_id=True, flow=True, burst=True, **policy)
        recipe = dict(child_id=True, flow=True, reply=True, burst=True, **policy)
        for present in (False, True):
            names = ready | delivery | pair | ({"_orchard_pair_status"} if present else set())
            check_bind_symbols(names, tx_receipt=present, **recipe)
            with self.assertRaises(ValueError):
                check_bind_symbols(names, tx_receipt=not present, **recipe)
        with self.assertRaises(ValueError):
            check_bind_symbols(ready | delivery, child_id=True, flow=True, reply=True, tx_receipt=True, **policy)
        for present in (True, False):
            names = ready | delivery | pair | {"_orchard_pair_status"}
            if present:
                names.add("_orchard_peer_envelope")
            check_bind_symbols(names, tx_receipt=True, rx_envelope=present, **recipe)
            with self.assertRaises(ValueError):
                check_bind_symbols(names, tx_receipt=True, rx_envelope=not present, **recipe)
        with self.assertRaises(ValueError):
            check_bind_symbols(ready | delivery | pair | {"_orchard_peer_envelope"}, rx_envelope=True, **recipe)
        entry = {"__ZN16OrchardPeerEntry7attemptEPFiP8OSObjectPvS2_S2_S2_ES2_",
                 "__ZNK16OrchardPeerEntry7currentEP8OSObjectP16IO80211WorkQueuey",
                 "__ZNK16OrchardPeerEntry9availableEv",
                 "__ZN16OrchardPeerOwner15attendedServiceEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEybR16OrchardPeerEntry",
                 "__ZN16OrchardPeerOwner7advanceEP22MarvellW8897ControllerPKNS_5StartEbP16OrchardPeerEntry"}
        names = ready | delivery | pair | {"_orchard_peer_envelope", "_orchard_pair_status"}
        check_bind_symbols(names | entry, tx_receipt=True, rx_envelope=True, try_entry=True, **recipe)
        drain = {"_orchard_tx_drain"}
        version = dict(recipe, tx_receipt=True, rx_envelope=True)
        check_bind_symbols(names | entry | drain, tx_drain=True, try_entry=True, **version)
        publish = {"__ZNK16OrchardPeerOwner8mayEnterEPKNS_5StartE"}
        for enabled in (False, True):
            linked = names | entry | drain | (publish if enabled else set())
            if enabled:
                linked = {name.replace("20OrchardPeerBindCheck", "17OrchardBindPermit") for name in linked}
            check_bind_symbols(linked, tx_drain=True, try_entry=True, try_publish=enabled, **version)
            session = {"__ZN16OrchardPeerOwner16admittedDispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyR16OrchardPeerEntryb",
                       "__ZN16OrchardPeerOwner8dispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyPbP16OrchardPeerEntryS5_"}
            step = dict(version, tx_drain=True, try_entry=True, try_publish=enabled)
            if enabled:
                check_bind_symbols(linked | session, try_session=True, **step)
                quality = linked | session | {"_orchard_aw_time_failure"}
                check_bind_symbols(quality, try_session=True, rx_quality=True, **step)
                info = quality | {"_orchard_peer_radio_info"}
                baseline = dict(step, try_session=True, rx_quality=True)
                check_bind_symbols(info, rx_info=True, **baseline)
                extended = info | {"__ZL22orchard_finish_overlapP14orchard_outboxP19orchard_publicationPK25orchard_peer_registrationyji"}
                check_bind_symbols(extended, rx_info=True, tx_overlap=True, **baseline)
                asked = extended | {"__ZN16OrchardPeerOwner13listenStandbyEv", "__ZN15OrchardPeerPort15resumeRequestedEv"}
                check_bind_symbols(asked, rx_info=True, tx_overlap=True, peer_intent=True, **baseline)
                latches = {"_orchard_latch_query", "_orchard_latch_reply"}
                sync = dict(baseline, rx_info=True, tx_overlap=True, peer_intent=True)
                check_bind_symbols(asked | latches, peer_latch=True, **sync)
                follower = asked | latches | FOLLOW_SYMBOLS
                check_bind_symbols(follower, peer_latch=True, peer_follow=True, **sync)
                both = dict(sync, peer_latch=True, peer_follow=True)
                check_bind_symbols(follower | REPEAT_SYMBOLS, peer_repeat=True, **both)
                repeated = follower | REPEAT_SYMBOLS
                compact = repeated | {"_orchard_aw_compact"}
                check_bind_symbols(compact, peer_embedded=True, peer_repeat=True, **both)
                control = {"__ZNK20OrchardPeerInterface14repeatedTimingEiRK16OrchardPeerSetup"}
                control_options = dict(both, peer_embedded=True, peer_repeat=True)
                check_bind_symbols(compact | control, peer_control_repeat=True, **control_options)
                candidate = compact | control
                options = dict(control_options, peer_control_repeat=True)
                turns = {"_orchard_receipt_defer"}
                check_bind_symbols(candidate | turns, tx_receipt_turns=True, **options)
                with self.assertRaisesRegex(ValueError, "Mismatched bounded receipt turns"):
                    check_bind_symbols(candidate, tx_receipt_turns=True, **options)
                with self.assertRaisesRegex(ValueError, "Mismatched bounded receipt turns"):
                    check_bind_symbols(candidate | turns, **options)
                with self.assertRaisesRegex(ValueError, "Mismatched pending AWDL controls"):
                    check_bind_symbols(compact, peer_control_repeat=True, **control_options)
                with self.assertRaisesRegex(ValueError, "Mismatched pending AWDL controls"):
                    check_bind_symbols(compact | control, **control_options)
                with self.assertRaisesRegex(ValueError, "Control repeats require embedded schedule support"):
                    check_bind_symbols(repeated, peer_repeat=True, peer_control_repeat=True, **both)
                with self.assertRaisesRegex(ValueError, "Embedded schedules require"):
                    check_bind_symbols(follower, peer_embedded=True, **both)
                with self.assertRaisesRegex(ValueError, "Mismatched embedded"):
                    check_bind_symbols(repeated, peer_embedded=True, peer_repeat=True, **both)
                with self.assertRaisesRegex(ValueError, "Mismatched embedded"):
                    check_bind_symbols(compact, peer_repeat=True, **both)
                for symbol in REPEAT_SYMBOLS:
                    with self.assertRaisesRegex(ValueError, "Mismatched pending peer"):
                        check_bind_symbols(follower | {symbol}, peer_repeat=True, **both)
                    with self.assertRaisesRegex(ValueError, "Mismatched pending peer"):
                        check_bind_symbols(follower | {symbol}, **both)
                with self.assertRaisesRegex(ValueError, "Repeat requires the direct follower"):
                    check_bind_symbols(asked | latches, peer_repeat=True, peer_latch=True, **sync)
                for symbol in FOLLOW_SYMBOLS:
                    with self.assertRaisesRegex(ValueError, "Mismatched typed follower"):
                        check_bind_symbols(follower-{symbol}, peer_latch=True, peer_follow=True, **sync)
                    with self.assertRaisesRegex(ValueError, "Mismatched typed follower"):
                        check_bind_symbols(asked | latches | {symbol}, peer_latch=True, **sync)
                with self.assertRaisesRegex(ValueError, "Follow requires paired firmware"):
                    check_bind_symbols(follower, peer_follow=True, **sync)
                for one in latches:
                    with self.assertRaisesRegex(ValueError, "Mismatched secondary clock"):
                        check_bind_symbols(asked | {one}, peer_latch=True, **sync)
                    with self.assertRaisesRegex(ValueError, "Mismatched secondary clock"):
                        check_bind_symbols(asked | {one}, **sync)
                with self.assertRaisesRegex(ValueError, "Paired clock requires sync demand"):
                    check_bind_symbols(extended | latches, rx_info=True, tx_overlap=True, peer_latch=True, **baseline)
                for missing in asked-extended:
                    with self.assertRaisesRegex(ValueError, "Mismatched Apple sync demand"):
                        check_bind_symbols(asked-{missing}, rx_info=True, tx_overlap=True, peer_intent=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched Apple sync demand"):
                    check_bind_symbols(asked, rx_info=True, tx_overlap=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched Apple sync demand"):
                    check_bind_symbols(extended, rx_info=True, tx_overlap=True, peer_intent=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Apple sync demand requires"):
                    check_bind_symbols(asked, rx_info=True, peer_intent=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched overlapping TX"):
                    check_bind_symbols(extended, rx_info=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched overlapping TX"):
                    check_bind_symbols(info, rx_info=True, tx_overlap=True, **baseline)
                with self.assertRaisesRegex(ValueError, "requires radio header RX"):
                    check_bind_symbols(quality, tx_overlap=True, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched data radio header"):
                    check_bind_symbols(info, **baseline)
                with self.assertRaisesRegex(ValueError, "Mismatched data radio header"):
                    check_bind_symbols(quality, rx_info=True, **baseline)
                with self.assertRaisesRegex(ValueError, "requires timing diagnostics"):
                    check_bind_symbols(linked | session, try_session=True, rx_info=True, **step)
                with self.assertRaisesRegex(ValueError, "RX quality diagnostics"):
                    check_bind_symbols(quality, try_session=True, **step)
                with self.assertRaisesRegex(ValueError, "RX quality diagnostics"):
                    check_bind_symbols(linked | session, try_session=True, rx_quality=True, **step)
                with self.assertRaisesRegex(ValueError, "requires bounded session"):
                    check_bind_symbols(linked, rx_quality=True, **step)
                for missing in session:
                    with self.assertRaisesRegex(ValueError, "session callbacks"):
                        check_bind_symbols(linked | (session - {missing}), try_session=True, **step)
                with self.assertRaisesRegex(ValueError, "Mixed session callbacks"):
                    check_bind_symbols(linked | session | {"__ZN16OrchardPeerOwner8dispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyPb"}, try_session=True, **step)
            else:
                with self.assertRaisesRegex(ValueError, "requires bounded publication"):
                    check_bind_symbols(linked | session, try_session=True, **step)
            with self.assertRaisesRegex(ValueError, "session callbacks"):
                check_bind_symbols(linked | session, **step)
            with self.assertRaisesRegex(ValueError, "publication turn"):
                check_bind_symbols(linked, tx_drain=True, try_entry=True, try_publish=not enabled, **version)
            for old in guarded:
                new = old.replace("20OrchardPeerBindCheck", "17OrchardBindPermit")
                if new == old:
                    continue
                for other in (linked | {old, new}, linked ^ {old, new}):
                    with self.assertRaisesRegex(ValueError, "binding callbacks"):
                        check_bind_symbols(other, tx_drain=True, try_entry=True, try_publish=enabled, **version)
        with self.assertRaisesRegex(ValueError, "requires TX drain"):
            check_bind_symbols(names | entry | publish, try_entry=True, try_publish=True, **version)
        for missing, enabled in ((names | entry, True), (names | entry | drain, False)):
            with self.assertRaisesRegex(ValueError, "TX drain"):
                check_bind_symbols(missing, tx_drain=enabled, try_entry=True, **version)
        with self.assertRaisesRegex(ValueError, "bounded admission"):
            check_bind_symbols(names | drain, tx_drain=True, **version)
        for field in entry:
            with self.assertRaises(ValueError):
                check_bind_symbols(names | (entry - {field}), tx_receipt=True, rx_envelope=True, try_entry=True, **recipe)
            with self.assertRaises(ValueError):
                check_bind_symbols(names | {field}, tx_receipt=True, rx_envelope=True, **recipe)
        for symbols, flow, reply in ((guarded_child | delivery, False, True),
                                     (ready | delivery, True, False), (ready, True, True),
                                     *((ready | (delivery - {name}), True, True) for name in delivery)):
            with self.assertRaises(ValueError):
                check_bind_symbols(symbols, child_id=True, flow=flow, reply=reply, **policy)
        for symbols, flow in [(guarded_child, True), (guarded_child | early, False),
                              *((guarded_child | {one}, True) for one in early)]:
            with self.assertRaisesRegex(ValueError, "early address"):
                check_bind_symbols(symbols, child_id=True, flow=flow, **policy)
        for symbols, flag in ((after, True), (guarded_child, False)):
            with self.assertRaisesRegex(ValueError, "peer child identity"):
                check_bind_symbols(symbols, child_id=flag, **policy)
        for symbols, enabled in ((before, False), (after, True)):
            check_bind_symbols(symbols, relay=True, bind_guard=True, hotspot=True, late_notice=True, tx_yield=enabled)
            with self.assertRaisesRegex(ValueError, "peer TX yield"):
                check_bind_symbols(symbols, relay=True, bind_guard=True, hotspot=True, late_notice=True,
                                   tx_yield=not enabled)
        for mask in range(16):
            names = {*guarded, parser} | {s for i, s in enumerate(notice) if mask & (1 << i)}
            for enabled in (True, False):
                valid = mask == (15 if enabled else 0)
                if valid:
                    check_bind_symbols(names, relay=True, bind_guard=True, hotspot=True, late_notice=enabled)
                else:
                    with self.assertRaisesRegex(ValueError, "late station"):
                        check_bind_symbols(names, relay=True, bind_guard=True, hotspot=True, late_notice=enabled)
        for symbols,guard,hotspot in ((guarded,True,True), ((*guarded,parser),True,False),
                                      ((*legacy,parser),False,True)):
            with self.assertRaisesRegex(ValueError, "[Hh]otspot"):
                check_bind_symbols(symbols, relay=True, bind_guard=guard, hotspot=hotspot)

    def test_controller_reference_requires_subtype_and_serialized_claims(self):
        from check_peer_build import check
        for subtype, turns in ((False, False), (True, False), (False, True)):
            with self.assertRaisesRegex(ValueError, "Controller peer needs subtype and claim turns"):
                check(None, None, None, device=True, private_station=True, independent=True, policy=True,
                      channel_map=True, home36=True, wireless_medium=True, controller_peer=True,
                      peer_subtype=subtype, claim_turns=turns)

    def test_controller_reference_requires_both_apple_methods_and_the_consumer(self):
        class Kernel:
            def read(self, offset, size):
                return bytes([offset])*size

        k = Kernel()
        names = list(REFERENCE_LINK)
        self.assertEqual(len(names), 2)
        slots = {name: pos for pos, name in enumerate(names, 1)}
        pins = {name: sha256(k.read(pos, 20)).hexdigest() for name, pos in slots.items()}
        with patch.dict(REFERENCE_LINK, pins):
            for name in names:
                k.symbols = slots.copy()
                del k.symbols[name]
                with self.assertRaisesRegex(ValueError, "reference lifetime"):
                    check_reference(k)
                k.symbols[name] = 3
                with self.assertRaisesRegex(ValueError, "reference lifetime"):
                    check_reference(k)
            k.symbols = slots.copy()
            with self.assertRaisesRegex(ValueError, "assisted discovery"):
                check_reference(k)
            k.symbols["__ZN17IO80211Controller30isAwdlAssistedDiscoveryEnabledEv"] = 4
            with self.assertRaisesRegex(ValueError, "assisted discovery"):
                check_reference(k)

    def test_linked_controller_assignment_and_release(self):
        class Link:
            symbols = {"__ZNK16OrchardPeerOwner17controllerCurrentEv": 16,
                       "__ZN16OrchardPeerOwner19associateControllerEv": 32,
                       "__ZN16OrchardPeerOwner19unpublishControllerEv": 64,
                       "__ZN16OrchardPeerOwner6retireEv": 96}
            names = {16, 32, 64, 96, 112}
            clear = 80

            def bindings(self, *, branches=False):
                assert branches
                return self.at

            def read(self, pos, size):
                return b"\xe8" if size == 1 else b"\x31\xf6" if pos == self.clear-3 else b"\x00\x00"

        d = Link()
        d.at = {}
        check_reference_calls(d, False)
        d.at = dict.fromkeys((24, 40, 72, 88, 104), GET_REFERENCE)
        d.at.update({56: SET_REFERENCE, 80: SET_REFERENCE})
        check_reference_calls(d, True)
        with self.assertRaises(ValueError):
            check_reference_calls(d, False)
        for addr in list(d.at):
            call = d.at.pop(addr)
            with self.assertRaises(ValueError):
                check_reference_calls(d, True)
            d.at[addr] = call
        for addr in (48, 120):
            d.at[addr] = SET_REFERENCE
            with self.assertRaises(ValueError):
                check_reference_calls(d, True)
            del d.at[addr]
        for d.clear in (0, 56):
            with self.assertRaisesRegex(ValueError, "setter argument"):
                check_reference_calls(d, True)

    def test_subtype_must_reach_each_linked_attachment_once(self):
        class Link:
            symbols = {"__ZN11OrchardPort21attachToDataLinkLayerEjPv": 16,
                       "__ZN15OrchardPeerPort21attachToDataLinkLayerEjPv": 64}
            names = {16, 64, 128}
            request = b"\xbe\x03\x00\x00\x00\xe8"
            def bindings(self, *, branches=False):
                assert branches
                return dict.fromkeys(self.at, layout.SUBTYPE)

            def read(self, pos, size):
                assert pos+size in self.at
                return self.request

        d = Link()
        d.at = (36,)
        layout.check_linked_subtypes(d, peer_subtype=False)
        for d.at in ((), (36,), (84,), (36, 40), (36, 68), (36, 84, 96), (36, 84, 140)):
            with self.assertRaises(ValueError):
                layout.check_linked_subtypes(d, peer_subtype=True)
        d.at = (36, 84)
        layout.check_linked_subtypes(d, peer_subtype=True)
        with self.assertRaises(ValueError):
            layout.check_linked_subtypes(d, peer_subtype=False)
        d.request = b"\xbe\x02\x00\x00\x00\xe8"
        with self.assertRaises(ValueError):
            layout.check_linked_subtypes(d, peer_subtype=True)

    def test_action_consumer_requires_peer_overload_and_reviewed_time(self):
        kernel = Family()
        with self.assertRaisesRegex(ValueError, "peer input slot"):
            verify_action_consumer(kernel)
        kernel.family_names = lambda slot: {PEER_INPUT} if slot == ("IO80211AWDLPeerManager", 70) else set()
        kernel.symbols = {}
        with self.assertRaisesRegex(ValueError, "timestamp convention"):
            verify_action_consumer(kernel)
        kernel.symbols[PEER_INPUT] = 4096
        kernel.read = lambda address, length: bytes(length)
        with self.assertRaisesRegex(ValueError, "timestamp convention"):
            verify_action_consumer(kernel)

    def test_action_path_requires_reviewed_record_and_direct_call(self):
        start = 8192
        data = bytearray(2060)
        data[1657:1663] = b"\x41\xb8" + (72).to_bytes(4, "little")
        data[1669:1675] = b"\xba" + (12).to_bytes(4, "little") + b"\xe8"
        for target in (4096, 16384):
            data[1675:1679] = (target-start-1679).to_bytes(4, "little", signed=True)
            verify_action_call(data, start, target)
            for index in (*range(1657, 1663), *range(1669, 1679)):
                data[index] ^= 1
                with self.assertRaisesRegex(ValueError, "buffer handoff"):
                    verify_action_call(data, start, target)
                data[index] ^= 1
            with self.assertRaisesRegex(ValueError, "buffer handoff"):
                verify_action_call(data[:1678], start, target)

        kernel = Family()
        kernel.read = lambda address, count: data[:count]
        for key in (ACTION_EVENT, ACTION_INPUT):
            kernel.symbols = {key: start}
            with self.assertRaisesRegex(ValueError, "Missing action"):
                verify_action_layout(kernel)
        kernel.symbols = {ACTION_EVENT: start, ACTION_INPUT: target}
        with self.assertRaisesRegex(ValueError, "record layout"):
            verify_action_layout(kernel)

    def test_management_requires_exact_pool_and_selector(self):
        class Buffers(Family):
            symbols = dict.fromkeys(MANAGEMENT_LINK)
            replace = None

            def table(self, name, count):
                expected = 35 if name == "IO80211Buffer" else 42
                if count != expected:
                    raise ValueError(name)
                return super().table(name, count)

            def family_names(self, value):
                name, i = value
                if i != 35 or self.replace == name:
                    return {"__Z7missingv"}
                return {f"__ZN{len(name)}{name}9getBufferEv"}

        kernel = Buffers()
        check_management(kernel)
        for operation in MANAGEMENT_LINK:
            kernel.symbols = dict.fromkeys(MANAGEMENT_LINK - {operation})
            with self.assertRaisesRegex(ValueError, "Missing management"):
                check_management(kernel)
        kernel.symbols = dict.fromkeys(MANAGEMENT_LINK)
        for name in ("IO80211BufferPool", "IO80211StaticBufferPool", "IO80211DynamicBufferPool"):
            kernel.replace = name
            with self.assertRaisesRegex(ValueError, "allocation slot"):
                check_management(kernel)

    def test_import_table_is_only_sorted_pointer_references(self):
        names = {"_z", "__a"}
        self.assertEqual(references(names), ".data\n.quad __a\n.quad _z\n")
        for bad in (set(), {"missing"}, {"_x\n"}, {"_x+4"}, {"_a b"}, {"_x:", "_z"}):
            with self.assertRaises(ValueError):
                references(bad)

        class Table:
            symbols = {}
            calls = {}
            data = bytes(16)
            slots = {4096: "__a", 4104: "_z"}

            def bindings(self, *, branches=False):
                return self.calls if branches else self.slots

            def read(self, start, size):
                return self.data[start-4096:start-4096+size]

        check_table(Table(), names)
        for change in [dict(symbols={"_start": 1}), dict(calls={1: "_z"}), dict(data=bytes(15)),
                       dict(data=b"\1"+bytes(15)), dict(slots={}), dict(slots={4096: "__a"}),
                       dict(slots={4096: "_z", 4104: "__a"}), dict(slots={4096: "__a", 4112: "_z"}),
                       dict(slots=Table.slots | {4112: "_z"})]:
            table = Table()
            vars(table).update(change)
            with self.assertRaises(ValueError):
                check_table(table, names)

    def test_timing_table_and_slot(self):
        code = bytearray(85)
        code[16:21] = bytes.fromhex("be75000000")
        code[21:27] = bytes.fromhex("ff90c00c0000")
        code[59:66] = bytes.fromhex("488b80c80f0000")
        dispatch.check_thunk(code, 117, 505)
        for number, slot in ((116, 505), (117, 530), (117, 504), (94, 546)):
            with self.assertRaises(ValueError):
                dispatch.check_thunk(code, number, slot)
        for i in [*range(16, 27), *range(59, 66)]:
            damaged = code[:]
            damaged[i] ^= 1
            with self.assertRaises(ValueError):
                dispatch.check_thunk(damaged, 117, 505)

    def test_indirect_calls_only_have_one_internal_setter(self):
        expected = {149: 541, 151: 542, 225: 550}
        self.assertEqual({n: slot for n, _, _, slot in dispatch.INDIRECT}, expected)
        for route in dispatch.INDIRECT:
            with self.subTest(command=route[0]):
                self.check_indirect(route)

    def check_indirect(self, route):
        number, suffix, _, slot = route
        kernel = Family()
        tables = ("__ZL16gGetHandlerTable", "__ZL16gSetHandlerTable",
                  "_gGetHandlerTableLegacy", "_gSetHandlerTableLegacy",
                  "__ZL24gInternalGetHandlerTable", "__ZL24gInternalSetHandlerTable")
        name = next(n for n, size, _ in dispatch.TEMPLATE_METHODS + dispatch.INDICATION_METHODS
                    if "apple80211set"+suffix+"P" in n and size == 85)
        setter = 100
        kernel.symbols = {n: i * 4096 for i, n in enumerate(tables, 1)} | {name: setter}
        entries = {kernel.symbols[n]+8*(number-1): int(n == tables[-1])*setter for n in tables}
        code = bytearray(85)
        code[16:27] = bytes([0xbe, number, 0, 0, 0])+bytes.fromhex("ff90c00c0000")
        code[59:66] = bytes.fromhex("488b80")+(8*slot).to_bytes(4, "little")
        kernel.read = lambda a, n: code[:n] if a == setter else entries[a].to_bytes(n, "little")
        kernel.family_names = lambda a: {name} if a == setter else set()
        dispatch.check_indirect(kernel, *route)
        for address in entries:
            entries[address] ^= setter
            with self.assertRaisesRegex(ValueError, f"handler {number}"):
                dispatch.check_indirect(kernel, *route)
            entries[address] ^= setter
        code[62] ^= 8
        with self.assertRaisesRegex(ValueError, f"request {number} slot {slot}"):
            dispatch.check_indirect(kernel, *route)

    def test_one_based_tables_and_empty_legacy(self):
        family = Family()
        family.symbols = {"T": 80}
        family.read = lambda address, size: (81 if address == 80+8*116 else 0).to_bytes(size, "little")
        family.family_names = lambda value: {"typed"} if value == 81 else set()
        dispatch.check_entry(family, "T", 117, "typed")
        dispatch.check_entry(family, "T", 116, None)
        for number, expected in ((116, "typed"), (118, "typed"), (117, "wrong"), (117, None)):
            with self.assertRaises(ValueError):
                dispatch.check_entry(family, "T", number, expected)
        self.assertEqual(dispatch.targets(94, "VIRTUAL_IF_CREATE", "virt_if_create_data", "get"),
                         (None, None, None))
        for number, suffix, record, *_ in dispatch.ROUTES:
            for op in ("get", "set"):
                legacy = dispatch.targets(number, suffix, record, op)[2]
                self.assertEqual(bool(legacy), number == 94 and op == "set")

    def test_port_and_output_routing(self):
        self.assertEqual(layout.PORT_LOCK_LINK, {
            "_IORecursiveLockAlloc", "_IORecursiveLockFree", "_IORecursiveLockLock",
            "_IORecursiveLockTryLock", "_IORecursiveLockUnlock"})
        family = Family()
        family.symbols = {f"kernel{i}": i for i in range(372)}
        family.symbols.update(dict.fromkeys(layout.PORT_GROUP_LINK, 1))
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
        family.symbols["another"] = 1
        for link in layout.PORT_GROUP_LINK:
            with self.assertRaises(ValueError):
                layout.check_port(family, table, imports-{link} | {"another"}, layout.PORT_LINK)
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
        names.extend(("setAWDL_SYNC_FRAME_TEMPLATE", "setAWDL_OOB_REQUEST", "setAWDL_OOB_AUTO_REQUEST"))
        names.extend(f"getOP{i}" for i in range(48))
        methods = [dict(name=n,kind="CXXMethodDecl",virtual=True,pure=True,
                        type={"qualType":"IOReturn (void *)"}) for n in names]
        ast = dict(kind="CXXRecordDecl",name="IO80211AWDLProtocol",completeDefinition=True,inner=methods)
        code = peer_unsupported(ast)
        self.assertNotIn("AWDL_",code)
        self.assertEqual(code.count("kIOReturnUnsupported"),48)
        for i in (12, 13, 14):
            with self.assertRaisesRegex(ValueError, "Missing AWDL"):
                peer_unsupported(ast | dict(inner=methods[:i]+[methods[i] | {"name":"getOP50"}]+methods[i+1:]))
        for change in (dict(inner=methods[:-1]), dict(name="IO80211InfraProtocol"),
                       dict(inner=[methods[0] | {"name":"setOTHER"}, *methods[1:]]),
                       dict(inner=[methods[1],*methods[1:]])):
            with self.assertRaises(ValueError):
                peer_unsupported(ast | change)
