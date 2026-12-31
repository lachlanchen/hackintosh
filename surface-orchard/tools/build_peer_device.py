"""Private SB2 peer candidate, never install, request power or write boot media."""
import argparse
from hashlib import sha256
import os
from pathlib import Path
import plistlib
import tempfile
from uuid import UUID

from check_peer_final import BASE, ROOT, check, finish, regular, require, reviewed, uuid
from native_layout import Image
from peer_layout import check_linked_subtypes
from verify_native_imports import check_personalities, verify

SOURCE_INFO = "f2bd080413936c2798f4c7751071829dc0b2157a78b94a0249c5ba426103ac45"
POLICY = dict(mapped=True,clock=True,fusion=True,roles=True)
REPEAT_SYMBOLS = {
    "__ZN20MarvellW8897MlanHost10repeatPeerEPNS_7ContextERK25orchard_peer_registrationPK19orchard_follow_plan",
    "__ZNK20OrchardPeerInterface16pendingSelectionERK16OrchardPeerSetup",
}
FOLLOW_SYMBOLS = {
    "_orchard_follow_apply", "_orchard_follow_sample",
    "__ZN20MarvellW8897MlanHost10invitePeerEPNS_7ContextERK25orchard_peer_registrationyyR21orchard_follow_source",
    "__ZN20MarvellW8897MlanHostL14resumeFollowerEPvmjyy",
    "__ZN20OrchardPeerInterface14followerEnableEP28apple80211_awdl_sync_enabledb",
    "__ZN20OrchardPeerInterface8nominateEv",
}


def check_bind_symbols(symbols, *, relay, bind_guard, hotspot=False, late_notice=False, tx_yield=False,
                       child_id=False, flow=False, reply=False, burst=False, tx_receipt=False, rx_envelope=False,
                       try_entry=False, tx_drain=False, try_publish=False, try_session=False, rx_quality=False, rx_info=False, tx_overlap=False, peer_intent=False, peer_latch=False, peer_follow=False, peer_repeat=False, peer_embedded=False, peer_control_repeat=False, tx_receipt_turns=False):
    # The property name is shared. Verify the owning worker and the in-gate
    # callback are from the same variant, not just the marker in the plist.
    old = "__ZN15OrchardPeerPort14bindRegisteredERj"
    gate = "__ZN15OrchardPeerPort5gatedENS_4StepE"
    guarded = (old + "20OrchardPeerBindCheck", gate + "PK20OrchardPeerBindCheck",
               "__ZNK15OrchardPeerPort9sameChildEP7__ifnet",
               "__ZN15OrchardPeerPort4Turn7handoffENS_4StepE20OrchardPeerBindCheckRP7__ifnet")
    require(not bind_guard or relay, "Guarded binding requires deferred binding")
    require(not hotspot or bind_guard, "Hotspot overlay requires guarded binding")
    require(not late_notice or hotspot, "Late availability requires the guarded hotspot candidate")
    require(not tx_yield or late_notice, "TX yield requires late station availability")
    require(not child_id or tx_yield, "Child identity requires TX yield")
    require(not flow or child_id, "Early address assignment requires child identity")
    require(not reply or flow, "Reply handoff requires early address assignment")
    require(not burst or reply, "Bounded second frame requires the reply path")
    require(not tx_receipt or burst, "TX receipt requires the bounded second frame")
    require(("_orchard_pair_status" in symbols) == tx_receipt, "Mismatched PCIe completion receipt")
    require(not tx_receipt_turns or (tx_receipt and tx_yield), "Extra receipt turns require PCIe TX receipts and yield")
    require(("_orchard_receipt_defer" in symbols) == tx_receipt_turns, "Mismatched bounded receipt turns")
    require(not rx_envelope or tx_receipt, "RX envelope requires TX receipts")
    require(("_orchard_peer_envelope" in symbols) == rx_envelope, "Mismatched receive envelope")
    require(not try_entry or rx_envelope, "Peer admission requires the RX envelope")
    require(not tx_drain or try_entry, "TX drain requires bounded admission")
    require(not try_publish or tx_drain, "Bounded publication requires TX drain")
    continuation = "__ZNK16OrchardPeerOwner8mayEnterEPKNS_5StartE"
    require((continuation in symbols) == try_publish, "Mismatched publication turn")
    session = {"__ZN16OrchardPeerOwner16admittedDispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyR16OrchardPeerEntryb",
               "__ZN16OrchardPeerOwner8dispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyPbP16OrchardPeerEntryS5_"}
    require(not try_session or try_publish, "Bounded session requires bounded publication")
    require(not rx_quality or try_session, "RX quality requires bounded session")
    require(not rx_info or rx_quality, "Radio header RX requires timing diagnostics")
    require(not tx_overlap or rx_info, "Overlapping TX requires radio header RX")
    require(not peer_intent or tx_overlap, "Apple sync demand requires overlapping TX")
    require(not peer_latch or peer_intent, "Paired clock requires sync demand")
    require(not peer_follow or peer_latch, "Follow requires paired firmware clocks")
    require(not peer_repeat or peer_follow, "Repeat requires the direct follower")
    require(not peer_embedded or peer_repeat, "Embedded schedules require repeat selection")
    require(("_orchard_aw_compact" in symbols)==peer_embedded, "Mismatched embedded schedule decoder")
    require(not peer_control_repeat or peer_embedded, "Control repeats require embedded schedule support")
    control = "__ZNK20OrchardPeerInterface14repeatedTimingEiRK16OrchardPeerSetup"
    require((control in symbols)==peer_control_repeat, "Mismatched pending AWDL controls")
    require(REPEAT_SYMBOLS.intersection(symbols)==(REPEAT_SYMBOLS if peer_repeat else set()),
            "Mismatched pending peer check")
    require(FOLLOW_SYMBOLS.intersection(symbols)==(FOLLOW_SYMBOLS if peer_follow else set()),
            "Mismatched typed follower")
    latches={"_orchard_latch_reply", "_orchard_latch_query"}
    require(latches.intersection(symbols)==(latches if peer_latch else set()), "Mismatched secondary clock")
    overlap = "__ZL22orchard_finish_overlapP14orchard_outboxP19orchard_publicationPK25orchard_peer_registrationyji"
    require((overlap in symbols) == tx_overlap, "Mismatched overlapping TX producer")
    intent = {"__ZN16OrchardPeerOwner13listenStandbyEv", "__ZN15OrchardPeerPort15resumeRequestedEv"}
    require(intent.intersection(symbols) == (intent if peer_intent else set()), "Mismatched Apple sync demand")
    require(("_orchard_peer_radio_info" in symbols) == rx_info, "Mismatched data radio header")
    require(("_orchard_aw_time_failure" in symbols) == rx_quality, "Mismatched RX quality diagnostics")
    require(session.intersection(symbols) == (session if try_session else set()), "Mismatched session callbacks")
    if try_session:
        require("__ZN16OrchardPeerOwner8dispatchEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEyPb" not in symbols, "Mixed session callbacks")
    require(("_orchard_tx_drain" in symbols) == tx_drain, "Mismatched TX drain")
    entry = {"__ZN16OrchardPeerEntry7attemptEPFiP8OSObjectPvS2_S2_S2_ES2_",
             "__ZNK16OrchardPeerEntry7currentEP8OSObjectP16IO80211WorkQueuey",
             "__ZNK16OrchardPeerEntry9availableEv",
             "__ZN16OrchardPeerOwner15attendedServiceEP22MarvellW8897ControllerPN20MarvellW8897MlanHost7ContextEybR16OrchardPeerEntry",
             "__ZN16OrchardPeerOwner7advanceEP22MarvellW8897ControllerPKNS_5StartEbP16OrchardPeerEntry"}
    require(entry.intersection(symbols) == (entry if try_entry else set()), "Mismatched peer admission")
    producer = "__ZL21orchard_append_commitP14orchard_outboxP19orchard_publicationPK25orchard_peer_registrationyi"
    require(("_orchard_burst_hold" in symbols) == burst and (producer in symbols) == burst,
            "Mismatched bounded burst producer or consumer")
    delivery = ("__ZN15OrchardPeerPort8DeliveryC1ERS_b", "__ZN15OrchardPeerPort8DeliveryD1Ev")
    require(all((name in symbols) == reply for name in delivery), "Mismatched input delivery guards")
    require(("_orchard_follow_completion" in symbols) == reply, "Mismatched TX completion handoff")
    early = ("__ZN15OrchardPeerPort4Turn12addressChildEv",
             "__ZNK15OrchardPeerPort14attachingChildEP7__ifnet")
    require(all((name in symbols) == flow for name in early), "Mismatched early address callbacks")
    require(("__ZNK15OrchardPeerPort13originalChildEP7__ifnet" in symbols) == child_id,
            "Mismatch in peer child identity")
    require(("_orchard_peer_yield_once" in symbols) == tx_yield, "Mismatch in peer TX yield path")
    notices = ("__ZN12OrchardInfra17deferAvailabilityEv", "__ZN12OrchardInfra18repeatAvailabilityEv",
               "__ZNK12OrchardInfra21canRepeatAvailabilityEv", "__ZN12OrchardInfra12availabilityEbb")
    require(all((name in symbols) == late_notice for name in notices),
            "Linked late station notice does not match the requested variant")
    parser = "__ZN7orchard4wifi18transitionPersonalEPKhm"
    require((parser in symbols) == hotspot, "Linked hotspot parser does not match the requested variant")
    bounded = {name.replace("20OrchardPeerBindCheck", "17OrchardBindPermit") for name in guarded}
    wanted = (bounded if try_publish else set(guarded)) if bind_guard else set()
    require((bounded | set(guarded)).intersection(symbols) == wanted
            and (old in symbols) == (relay and not bind_guard)
            and (not relay or (gate in symbols) != bind_guard),
            "Linked peer binding callbacks do not match the requested variant")


def personality(original, *, independent=False):
    require(sha256(original).hexdigest()==SOURCE_INFO, "Unconfirmed Dock personality")
    info=plistlib.loads(original)
    check_personalities(info,**POLICY)
    for p in info["IOKitPersonalities"].values():
        p["IOPropertyMatch"]["orchard,peer-home"]=b"\x01"
        if independent:
            p["IOPropertyMatch"]["orchard,independent-station"]=b"\x01"
    if independent:
        info["IOKitPersonalities"]["MarvellW8897-PCIe"]["MarvellAutoStart"]=True
    check_personalities(info,peer=True,independent=independent,**POLICY)
    return plistlib.dumps(info)


def build(source,reference,audit,threads,*,private_station=False,independent=False,policy=False,channel_map=False,
          home36=False,wireless_medium=False,rx_evidence=False,rx_erp=False,claim_turns=False,defer_home=False,
          peer_subtype=False,controller_peer=False,standby=False,demand=False,idle_query=False,setup=False,
          peer_start=False,late=False,home_receipts=False,single_visit=False,steady=False,relay=False,
          bind_guard=False,hotspot=False,late_notice=False,tx_yield=False,child_id=False,wake=False,join=False,
          flow=False, reply=False, burst=False, tx_receipt=False, rx_envelope=False, try_entry=False, tx_drain=False, try_publish=False, try_session=False, rx_quality=False, rx_info=False, tx_overlap=False, peer_intent=False, peer_latch=False, peer_follow=False, peer_repeat=False, peer_embedded=False, peer_control_repeat=False, tx_receipt_turns=False):
    _,board=reviewed(source,audit)
    parent=ROOT/"build"
    require(board.kind=="dock" and parent.resolve(strict=True)==parent and
            os.getuid()==os.geteuid()!=0, "Use the local, unprivileged Dock checkout")
    require(not independent or private_station, "Use --private-station for independent startup")
    require(not policy or independent,"Use --independent for --observe-policy")
    require(not channel_map or policy,"Use --observe-policy for --observe-map")
    require(not home36 or channel_map,"Use --observe-map for --home-36")
    require(not wireless_medium or home36,"Use --home-36 for --wireless-medium")
    require(not rx_evidence or wireless_medium,"Use --wireless-medium for --rx-evidence")
    require(not rx_erp or rx_evidence,"Use --rx-evidence for --rx-erp")
    require(not claim_turns or wireless_medium,"Use --wireless-medium for --claim-turns")
    require(not defer_home or claim_turns,"Use --claim-turns for --defer-home")
    require(not peer_subtype or wireless_medium,"Use --wireless-medium for --peer-subtype")
    require(not controller_peer or (peer_subtype and claim_turns),
            "Use --peer-subtype and --claim-turns for --controller-peer")
    require(not standby or controller_peer,"Use --controller-peer for --standby")
    require(not demand or standby,"Use --standby for --on-demand")
    require(not idle_query or demand,"Use --on-demand for --idle-query")
    require(not setup or idle_query,"Use --idle-query for --peer-setup")
    require(not peer_start or setup,"Use --peer-setup for --peer-start")
    require(not late or (peer_start and defer_home),"Use --peer-start and --defer-home for --late")
    require(not home_receipts or (late and rx_evidence),"Use --late and --rx-evidence for --home-receipts")
    require(not single_visit or home_receipts,"Use --home-receipts for --single-visit")
    require(not steady or single_visit,"Use --single-visit for --steady")
    require(not relay or steady,"Use --steady for --relay")
    require(not bind_guard or relay,"Use --relay for --bind-guard")
    require(not hotspot or bind_guard,"Use --bind-guard for --hotspot")
    require(not late_notice or hotspot,"Use --hotspot for --late-notice")
    require(not tx_yield or late_notice,"Use --late-notice for --tx-yield")
    require(not child_id or tx_yield,"Use --tx-yield for --child-id")
    require(not wake or child_id,"Use --child-id for --wake")
    require(not join or wake,"Use --wake for --join")
    require(not flow or join,"Use --join for --flow")
    require(not reply or flow,"Use --flow for --reply")
    require(not burst or reply,"Use --reply for --burst")
    require(not tx_receipt or burst,"Use --burst for --tx-receipt")
    require(not rx_envelope or tx_receipt,"Use --tx-receipt for --rx-envelope")
    require(not try_entry or rx_envelope,"Use --rx-envelope for --try-entry")
    require(not tx_drain or try_entry,"Use --try-entry for --tx-drain")
    require(not try_publish or tx_drain,"Use --tx-drain for --try-publish")
    require(not try_session or try_publish,"Use --try-publish for --try-session")
    require(not rx_quality or try_session,"Use --try-session for --rx-quality")
    require(not rx_info or rx_quality,"Use --rx-quality for --rx-info")
    require(not tx_overlap or rx_info,"Use --rx-info for --tx-overlap")
    require(not peer_intent or tx_overlap,"Use --tx-overlap for --peer-intent")
    require(not peer_latch or peer_intent,"Use --peer-intent for --peer-latch")
    require(not peer_follow or peer_latch,"Use --peer-latch for --peer-follow")
    require(not peer_repeat or peer_follow,"Use --peer-follow for --peer-repeat")
    require(not peer_embedded or peer_repeat,"Use --peer-repeat for --peer-embedded")
    require(not peer_control_repeat or peer_embedded, "Use --peer-embedded for --peer-control-repeat")
    require(not tx_receipt_turns or (tx_receipt and tx_yield), "Use --tx-receipt and --tx-yield for --tx-receipt-turns")
    info=personality(regular(board.root/BASE/"Info.plist"),independent=independent)
    with tempfile.TemporaryDirectory(dir=parent,prefix="peer-private.") as tmp:
        path=Path(tmp)
        check(source,reference,path,threads=threads,slow_host=True,board_source=audit,device=True,
              private_station=private_station,independent=independent,policy=policy,channel_map=channel_map,
              home36=home36,wireless_medium=wireless_medium,rx_evidence=rx_evidence,rx_erp=rx_erp,
              claim_turns=claim_turns,defer_home=defer_home,peer_subtype=peer_subtype,
              controller_peer=controller_peer,standby=standby,demand=demand,idle_query=idle_query,setup=setup,
              peer_start=peer_start,late=late,home_receipts=home_receipts,single_visit=single_visit,steady=steady,
              relay=relay,bind_guard=bind_guard,hotspot=hotspot,late_notice=late_notice,tx_yield=tx_yield,
              child_id=child_id,wake=wake,join=join,flow=flow,reply=reply,burst=burst,tx_receipt=tx_receipt,
              rx_envelope=rx_envelope,try_entry=try_entry,tx_drain=tx_drain,
              try_publish=try_publish,try_session=try_session,rx_quality=rx_quality,rx_info=rx_info,tx_overlap=tx_overlap,peer_intent=peer_intent,peer_latch=peer_latch,peer_follow=peer_follow,peer_repeat=peer_repeat,peer_embedded=peer_embedded,peer_control_repeat=peer_control_repeat, tx_receipt_turns=tx_receipt_turns)
        binary=finish(source,board,path,device=True,independent=independent,policy=policy,channel_map=channel_map,
                      controller_peer=controller_peer,try_entry=try_entry)
        markers=(b"orchard,independent-station\0",b"independent-ac-v1\0",b"OrchardStationBootConsumed\0")
        require(all((marker in binary)==independent for marker in markers), "Mismatched startup code")
        if independent:
            require(not any(marker in binary for marker in (b"AttachStationV18\0",b"Check8897HostMapping\0",
                    b"OrchardGP106Qualification\0",b"OrchardCameraMapState\0")), "Manual startup dependency")
        bundle=path/"MarvellW8897Kext.kext"
        dest=bundle/"Contents/MacOS/MarvellW8897Kext"
        dest.parent.mkdir(parents=True)
        with (bundle/"Contents/Info.plist").open("xb") as output:
            output.write(info)
        with dest.open("xb") as output:
            output.write(binary)
        dest.chmod(0o700)
        count=verify(bundle,peer=True,independent=independent,**POLICY)
        expected=1085 if try_entry else 1084 if controller_peer else 1081 if independent and not policy else 1082
        require(count==expected and regular(dest)==binary
                and regular(bundle/"Contents/Info.plist")==info, "Changed bundle or unresolved dependencies")
        final = Image(dest,11)
        check_linked_subtypes(final,peer_subtype=peer_subtype)
        check_bind_symbols(final.symbols, relay=relay, bind_guard=bind_guard, hotspot=hotspot,
                           late_notice=late_notice,tx_yield=tx_yield,child_id=child_id,flow=flow,reply=reply,
                           burst=burst,tx_receipt=tx_receipt,rx_envelope=rx_envelope,try_entry=try_entry,tx_drain=tx_drain,
                           try_publish=try_publish,try_session=try_session,rx_quality=rx_quality,rx_info=rx_info,tx_overlap=tx_overlap,peer_intent=peer_intent,peer_latch=peer_latch,peer_follow=peer_follow,peer_repeat=peer_repeat,peer_embedded=peer_embedded,peer_control_repeat=peer_control_repeat, tx_receipt_turns=tx_receipt_turns)
        print("Peer marker plist:",sha256(info).hexdigest())
        print("Peer build UUID:",str(UUID(bytes=uuid(final))).upper())
        prefix="station-map." if channel_map else "station-policy." if policy else "station-ac." if independent else "peer-device."
        if home36:
            prefix="station-wireless." if wireless_medium else "station-home36."
        if rx_evidence:
            prefix="station-erp." if rx_erp else "station-evidence."
        if claim_turns:
            prefix="station-turns."
        if defer_home:
            prefix="station-defer."
        if peer_subtype:
            prefix="station-subtype."
        if controller_peer:
            prefix="station-controller."
        if standby:
            prefix="station-standby."
        if demand:
            prefix="station-demand."
        if idle_query:
            prefix="station-idle."
        if setup:
            prefix="station-setup."
        if peer_start:
            prefix="station-start."
        if late:
            prefix="station-late."
        if home_receipts:
            prefix="station-receipts."
        if single_visit:
            prefix="station-visit."
        if steady:
            prefix="station-steady."
        if relay:
            prefix="station-relay."
        if bind_guard:
            prefix="station-bind-guard."
        if hotspot:
            prefix="station-hotspot-guard."
        if late_notice:
            prefix="station-late-notice."
        if tx_yield:
            prefix="station-tx-yield."
        if child_id:
            prefix="station-child-id."
        if wake:
            prefix="station-wake."
        if join:
            prefix="station-join."
        if flow:
            prefix="station-flow."
        if reply:
            prefix="station-reply."
        if burst:
            prefix="station-burst."
        if tx_receipt:
            prefix="station-tx-receipt."
        if rx_envelope:
            prefix="station-rx-envelope."
        if try_entry:
            prefix="station-peer-entry."
        if tx_drain:
            prefix="station-tx-drain."
        if tx_receipt_turns:
            prefix="station-tx-receipt-turns."
        elif peer_control_repeat:
            prefix="station-peer-control-repeat."
        elif peer_embedded:
            prefix="station-peer-embedded."
        elif peer_repeat:
            prefix="station-peer-repeat."
        elif peer_follow:
            prefix="station-peer-follow."
        elif peer_latch:
            prefix="station-peer-latch."
        elif peer_intent:
            prefix="station-peer-intent."
        elif tx_overlap:
            prefix="station-tx-overlap."
        elif rx_info:
            prefix="station-rx-info."
        elif rx_quality:
            prefix="station-rx-quality."
        elif try_session:
            prefix="station-try-session."
        elif try_publish:
            prefix="station-try-publish."
        require((b"OrchardPeerHandoff\0" in binary)==wake, "Mismatched desktop handoff")
        require((b"OrchardPeerBindHistory\0" in binary)==relay, "Unexpected BSD binding overlay")
        require((b"OrchardPeerHomeReceipts\0" in binary)==home_receipts, "Unexpected home receipt overlay")
        require((b"OrchardPeerFollow\0" in binary)==peer_follow, "Unexpected peer election overlay")
        out=Path(tempfile.mkdtemp(dir=parent,prefix=prefix))
        bundle.rename(out/bundle.name)
        print("Private candidate:",out.name,"No driver loaded or boot change.")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__,allow_abbrev=False)
    for name in ("fusion","reference","dock"):
        parser.add_argument(name,type=Path)
    parser.add_argument("--thread-sanitizer",action="store_true")
    parser.add_argument("--private-station",action="store_true",
                        help="Use paired station SET/GET evidence for the first peer address observation")
    parser.add_argument("--independent",action="store_true",help="Build AC startup, never install or activate")
    parser.add_argument("--observe-policy",action="store_true",help="Include a manual, one-shot DRCS policy GET")
    parser.add_argument("--observe-map",action="store_true",help="Also classify firmware channel assignment events")
    parser.add_argument("--home-36",action="store_true",help="Experimental station-primary 36; no retune")
    parser.add_argument("--wireless-medium",action="store_true",help="Publish IEEE 802.11 media on the Home station")
    parser.add_argument("--rx-evidence",action="store_true",help="Include aggregate discovery rejection reasons")
    parser.add_argument("--rx-erp",action="store_true",help="Bound explicit 2.4 GHz ERP-OFDM RX sampling on primary 6")
    parser.add_argument("--claim-turns",action="store_true",help="Separate peer worker lifetime from a family CREATE")
    parser.add_argument("--defer-home",action="store_true",help="Skip an unsupported first primary until one clean rejoin")
    parser.add_argument("--peer-subtype",action="store_true",help="Request the Wi-Fi subtype before peer attachment")
    parser.add_argument("--controller-peer",action="store_true",help="Bind a confirmed Apple claim to its controller")
    parser.add_argument("--standby",action="store_true",help="Prepare an inactive firmware-verified peer before station join")
    parser.add_argument("--on-demand",action="store_true",help="Wait for the family before probing an offered DOWN port")
    parser.add_argument("--idle-query",action="store_true",help="Answer GET 117 on the unsynchronized named port")
    parser.add_argument("--peer-setup",action="store_true",help="Accept the inactive Apple discovery settings")
    parser.add_argument("--peer-start",action="store_true",help="Verify the peer controller after Skywalk start")
    parser.add_argument("--late",action="store_true",help="Keep peer creation dormant until an attended request")
    parser.add_argument("--home-receipts",action="store_true",
                        help="Report station timestamp classes during the existing Apple peer observation")
    parser.add_argument("--single-visit",action="store_true",
                        help="Project within one visit only with two independently timed direct claims")
    parser.add_argument("--steady",action="store_true",
                        help="Separate peer preparation, network attachment and registration")
    parser.add_argument("--relay",action="store_true",
                        help="Bind the peer on the worker after data-link registration")
    parser.add_argument("--bind-guard",action="store_true",
                        help="Recheck registration, identity and original deadline across BSD binding callbacks")
    parser.add_argument("--hotspot",action="store_true",
                        help="Also check mixed AP advertisements for an explicit WPA2 Personal selection")
    parser.add_argument("--late-notice",action="store_true",
                        help="Test one deferred availability notice for an idle, already-powered station")
    parser.add_argument("--tx-yield",action="store_true",
                        help="Let one peer frame wait one turn for a single occupied transmit descriptor")
    parser.add_argument("--wake", action="store_true", help="Wake the retained station worker on an attended peer request")
    parser.add_argument("--join", action="store_true", help="Bind peer startup to the verified station connect event")
    parser.add_argument("--flow", action="store_true", help="Assign the peer address outside the port turn at attach")
    parser.add_argument("--reply", action="store_true", help="Release the peer turn before input delivery")
    parser.add_argument("--burst", action="store_true", help="Queue a bounded second peer frame for one completion")
    parser.add_argument("--tx-receipt", action="store_true", help="Check the first descriptor across TX completion orders")
    parser.add_argument("--tx-receipt-turns", action="store_true", help="Retain a pending second frame for up to three existing main turns")
    parser.add_argument("--rx-envelope", action="store_true", help="Verify one added RFC1042 header before MLAN conversion")
    parser.add_argument("--try-entry", action="store_true", help="Try the first attended peer gate without sleeping")
    parser.add_argument("--tx-drain", action="store_true", help="Read BAR2 once after a posted 8897 data descriptor")
    parser.add_argument("--try-publish", action="store_true", help="Try the Wi-Fi gate through publication")
    parser.add_argument("--try-session", action="store_true", help="Try the Wi-Fi gate during standby, dispatch and teardown")
    parser.add_argument("--rx-quality", action="store_true", help="Report aggregate time rejection classes on discovery")
    parser.add_argument("--rx-info", action="store_true", help="Check complete radio headers on peer data")
    parser.add_argument("--peer-intent", action="store_true", help="Wait for Apple sync demand on an already joined station")
    parser.add_argument("--peer-latch", action="store_true", help="Bracket a peer receipt with station and secondary firmware times")
    parser.add_argument("--peer-control-repeat", action="store_true", help="Keep exact repeated timing writes from cancelling a pending peer")
    parser.add_argument("--peer-embedded", action="store_true", help="Check direct embedded channel sequences on home receipts")
    parser.add_argument("--peer-repeat", action="store_true", help="Retain an identical, still-pending Apple master selection")
    parser.add_argument("--peer-follow", action="store_true", help="Accept an Apple election for a directly measured peer")
    parser.add_argument("--tx-overlap", action="store_true", help="Retain the second frame through a concurrent first post")
    parser.add_argument("--child-id", action="store_true",
                        help="Check the original registered peer child across both Wi-Fi queue waits")
    opts=parser.parse_args()
    build(*(p.resolve(strict=True) for p in (opts.fusion,opts.reference,opts.dock)),opts.thread_sanitizer,
          private_station=opts.private_station,independent=opts.independent,policy=opts.observe_policy,
          channel_map=opts.observe_map,home36=opts.home_36,wireless_medium=opts.wireless_medium,
          rx_evidence=opts.rx_evidence,rx_erp=opts.rx_erp,claim_turns=opts.claim_turns,defer_home=opts.defer_home,
          peer_subtype=opts.peer_subtype,controller_peer=opts.controller_peer,standby=opts.standby,
          demand=opts.on_demand,idle_query=opts.idle_query,setup=opts.peer_setup,peer_start=opts.peer_start,
          late=opts.late,home_receipts=opts.home_receipts,single_visit=opts.single_visit,steady=opts.steady,
          relay=opts.relay,bind_guard=opts.bind_guard,hotspot=opts.hotspot,late_notice=opts.late_notice,
          tx_yield=opts.tx_yield,child_id=opts.child_id,wake=opts.wake,join=opts.join,flow=opts.flow,
          reply=opts.reply,burst=opts.burst,tx_receipt=opts.tx_receipt,rx_envelope=opts.rx_envelope,
          try_entry=opts.try_entry,tx_drain=opts.tx_drain,try_publish=opts.try_publish,try_session=opts.try_session,
          rx_quality=opts.rx_quality,rx_info=opts.rx_info,tx_overlap=opts.tx_overlap,peer_intent=opts.peer_intent,peer_latch=opts.peer_latch,peer_follow=opts.peer_follow,peer_repeat=opts.peer_repeat,peer_embedded=opts.peer_embedded, peer_control_repeat=opts.peer_control_repeat, tx_receipt_turns=opts.tx_receipt_turns)
