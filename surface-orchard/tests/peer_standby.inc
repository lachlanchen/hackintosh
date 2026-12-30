// SPDX-License-Identifier: GPL-2.0-only
// Keep one physical address pair across delayed station joins. No
// management, input, output or second MLAN read while waiting.
static void publishStandby(Scenario &s) {
    auto &c=s.c;
#ifdef ORCHARD_PEER_STEADY
    fire();
    assert(!c.client && c.startReport==8 && !c.reportCalls && !s.host.accepted);
    fire();
    assert(c.client && !s.client()->waiting && c.startReport==9 && !c.reportCalls);
#endif
    fire();
    assert(c.client && s.client()->waiting);
#ifdef ORCHARD_PEER_STEADY
    assert(c.startReport==10 && !c.reportCalls && !s.host.accepted);
#endif
}

#ifdef ORCHARD_PEER_STEADY
#ifdef ORCHARD_PEER_ADMISSION
#include "peer_admission.inc"
#endif
static void interruptedStandby() {
    for (bool network:{false,true}) for (unsigned mode=0;mode<5;++mode) {
        Scenario s;
        auto &c=s.c;
        const auto retained=objects;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&s.host));
        fire();
        assert(!c.client && c.startReport==8);
        if (network) {
            fire();
            assert(c.client && c.startReport==9 && !s.client()->waiting);
        }
        if (mode) {
            if (mode==1) now+=5000000000ULL;
            if (mode==2) c.radioState=0;
            if (mode==3) ++s.host.start.epoch[0];
            if (mode==4) s.station.bsd=false;
            fire();
            assert(s.owner.stopping());
        }
        assert(!c.cache.loads && !s.host.accepted && !s.host.second.probe);
        assert(network ? c.client && !s.client()->waiting : !c.client);
        bool defer=false;
        assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33) &&
               p->didTerminate(&c,33,&defer) && defer);
        for (unsigned n=0;n<6 && scheduled->pending;++n) {
            fire();
            if (network && c.terminations && scheduled->pending) {
                auto *port=s.client();
                assert(!port->waiting && !port->accepted);
                port->inactive=true;
                port->base=port->open=port->parent=false;
            }
        }
        assert(!scheduled->pending && p->notifications==1 && !blocks && c.refs==1);
        assert(c.terminations==unsigned(network) && c.startReport==(network ? 9u : 8u));
        assert(s.station.bsd==(mode!=4));
        s.station.bsd=true;
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && objects==retained);
    }
    puts("Staged standby: both off-gate boundaries refused shutdown, expiry, radio, epoch and BSD loss.");
}
#endif

static void standbyTurns() {
#ifdef ORCHARD_PEER_ADMISSION
    boundedAdmission();
#endif
#ifdef ORCHARD_PEER_STEADY
    interruptedStandby();
#endif
    using Advance=OrchardPeerOwner::Advance;
    enum { direct, delayed, fast, concurrent, privateBefore, privateDuring, restored,
           noWrite, unconfirmed, faulted, otherGlobal, wrongBSD, wrongFactory, notPublished,
           badAdapter, wrongStation, wrongPeer,
           oldStation, oldPeer, lostSlot, lostContext, changedStation, changedPeer,
           wrongName, duplicateMAC, notAllowed, radioOff, expired, noRenew, noJoin,
           changedJoin, unpaired, count };
    for (unsigned which=0;which<count;++which) {
        Scenario s;
        const auto retained=objects;
        auto &c=s.c;
        auto &h=s.host;
        auto updateAddress=[&] {
            h.first.local[0][3]=7;
            s.station.stationAddress(h.first.local[0],false);
        };
        if (which==privateBefore) updateAddress();
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && s.owner.service(&c,&h,0)==Advance::rejected);
        assert(!p->prime(&c,nullptr) && !p->prime(nullptr,&h));
        assert(p->prime(&c,&h) && !p->prime(&c,&h));
        assert(!p->measured(&c,&h,0) && !p->pulse(&c,&h,0,1) && !p->arm(&c,&h,0));
        publishStandby(s);
        auto *port=s.client();
        assert(port && !port->accepted && !port->peer->binding.adapter);
        if (which==fast) assert(p->arm(&c,&h,21));
#ifdef ORCHARD_PEER_RELAY
        fire();
        assert(!c.bindReport && !port->published() && !s.owner.stopping());
        port->open=port->base=true;
        for (unsigned i=1;i<=3;++i) {
            fire();
            assert(c.bindReport==i && c.startReport==10 && !port->accepted);
            assert(port->published()==(i==3) && !s.owner.stopping());
        }
#else
        port->open=port->base=port->peer->bsd=true;
#endif
        fire();
        if (which==delayed || which==noJoin) {
            now+=88000000000ULL;
            fire();
        }
        assert(!h.second.probe && !port->accepted && !h.accepted && !s.owner.stopping());
        assert(!p->measured(&c,&h,21) && !p->pulse(&c,&h,21,1));
        c.work.gate=true;
        assert(!s.owner.peerChannel(&s.station) && !port->peer->ops.current(&c,port->peer->binding));
        c.work.gate=false;
        if (which>=privateDuring && which<=notPublished) {
            updateAddress();
            if (which==privateDuring || which==restored) {
                fire();
                assert(!s.owner.stopping() && !port->accepted && !h.second.probe);
            }
            if (which==restored) {
                h.first.local[0][3]=0;
                s.station.stationAddress(h.first.local[0],false);
            }
            if (which==noWrite) s.station.joins={};
            if (which==unconfirmed) --s.station.joins.verified;
            if (which==faulted) ++s.station.joins.faults;
            if (which==otherGlobal) {
                h.first.local[0][0]=0x10;
                s.station.stationAddress(h.first.local[0],false);
            }
            if (which==wrongBSD) ++s.station.bsdMac[4];
            if (which==wrongFactory) ++s.station.mac[4];
            if (which==notPublished) s.station.published=false;
        }
        h.first.sampled_ns=now;
        h.first.requested_ns=now-1000;
        switch (which) {
        case badAdapter: ++h.first.adapter; break;
        case wrongStation: ++h.first.local[0][3]; break;
        case wrongPeer: ++h.first.local[1][3]; break;
        case oldStation: h.first.epoch[0]+=2; break;
        case oldPeer: h.first.epoch[1]+=2; break;
        case lostSlot: h.start.epoch[0]+=2; break;
        case lostContext: h.start.adapter=0; break;
        case changedStation: ++stationID; break;
        case changedPeer: ++peerID; break;
        case wrongName: ++port->peer->unit; break;
        case duplicateMAC: memcpy(h.start.local[1],h.start.local[0],6); break;
        case notAllowed: h.first.channel=52; break;
        case radioOff: c.radioState=0; break;
        case expired: now+=100000000; break;
        case noRenew: h.accept=false; break;
        case changedJoin: ++h.first.probe; break;
        default: break;
        }
        if (which!=noJoin) {
            if (which==concurrent) {
                std::atomic<unsigned> wins{0};
                auto arm=[&] { if (p->arm(&c,&h,21)) ++wins; };
                std::thread other(arm);
                arm();
                other.join();
                assert(wins==1);
            } else if (which!=fast) assert(p->arm(&c,&h,21));
            assert(!p->arm(&c,&h,21) && !p->arm(&c,&h,22) && scheduled->due==now);
            fire();
            assert(!port->accepted);
            if (which<=restored) {
                assert(h.second.probe==24 && !s.owner.stopping());
                h.ready=h.paired=true;
                fire();
                assert(!port->accepted);
                c.work.gate=c.work.thread=true;
                assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
                c.work.gate=c.work.thread=false;
                assert(port->accepted && h.accepted==1 && !strcmp(s.request.bsd_name,"awdl8"));
            } else {
                if (which==unpaired) {
                    h.ready=true;
                    now+=100000001;
                    fire();
                }
                assert(s.owner.stopping() && !h.accepted && !port->accepted);
            }
        }
        bool defer=false;
        assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33));
        assert(p->didTerminate(&c,33,&defer) && defer);
        for (unsigned n=0;n<5 && !c.terminations;++n) fire();
        assert(c.terminations && scheduled->pending && !p->notifications);
        port->inactive=true;
        port->base=port->open=port->parent=false;
        fire();
        assert(!scheduled->pending && p->notifications==1 && !blocks && c.refs==1);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled && objects==retained);
        if (which==changedStation) --stationID;
        if (which==changedPeer) --peerID;
    }
    assert(!objects);
    printf("Standby: %u port lifetimes, immediate, delayed and competing joins, no output before proof.\n",count);
}

// Exercise the normalized station callback on both Wi-Fi gate paths,
// before the station exposes a link or issues its first address probe.
#ifdef ORCHARD_PEER_SETUP
#include "peer_setup.inc"
#endif
static void standbyClaims() {
    enum { ok, foreign, stale, lost, wrongOwner, blocked, alreadyThere,
           late, withdrawn, aborted, revoked, expired, unpaired, conflict, count };
    unsigned accepted=0,refused=0,malformed=0;
    for (const unsigned home:{6u,36u,44u,149u}) for (unsigned mode=0;mode<count;++mode) {
        Scenario s;
        auto &c=s.c;
        auto &h=s.host;
        c.countryPlan.channels[home]=1;
        h.first.channel=home;
        c.work.gate=false;
        auto *p=installedPump(&c);
        assert(p && p->prime(&c,&h));
        publishStandby(s);
        auto *port=s.client();
        auto *peer=port->peer;
        port->open=port->base=peer->bsd=true;
        fire();
        assert(c.cache.loads==1 && c.cache.bits[4]==1 && !c.cache.bits[3]);
#ifdef ORCHARD_PEER_DEMAND
        assert(c.reportCalls==1 && c.reported==1);
        fire();
        assert(c.reportCalls==1 && c.reported==1 && !h.requested);
#endif
        assert(!h.second.probe && !h.accepted && !port->accepted && !h.pairChecks);
        c.work.gate=true;
        apple80211_capability_data caps{};
        auto idle=[&] { return s.owner.typedStandby(&s.station,s.request); };
#ifdef ORCHARD_PEER_IDLE_QUERY
        auto query=[&](bool ok) {
            struct Block {
                uint32_t left;
                apple80211_awdl_sync_enabled field;
                uint32_t right;
            } result{11,{13,17,19},23};
            auto expected=result;
            if (ok) expected.field={1,0,0};
            const auto before=s.owner.creationHistory();
            assert((peer->getAWDL_SYNC_ENABLED(&result.field)==kIOReturnSuccess)==ok);
            assert(!memcmp(&expected,&result,sizeof(result)) && before==s.owner.creationHistory());
            assert(peer->getAWDL_SYNC_ENABLED(nullptr)!=kIOReturnSuccess);
        };
        query(false);
#endif
        for (const auto onThread:{true,false}) {
            c.work.thread=onThread;
            assert(c.getCARD_CAPABILITIES(&s.station,&caps)==kIOReturnSuccess);
            assert(caps.capabilities[4]==1 && !caps.capabilities[3] && !s.owner.peerChannel(&s.station));
            assert(c.getCARD_CAPABILITIES(peer,&caps)==kIOReturnSuccess && !caps.capabilities[4]);
            assert(s.owner.typedStandby(peer,s.request)==kIOReturnNotReady);
            for (unsigned i=0;i<sizeof(s.request);++i) {
                auto invalid=s.request;
                reinterpret_cast<uint8_t *>(&invalid)[i]^=1;
                auto before=invalid;
                assert(s.owner.typedStandby(&s.station,invalid)!=kIOReturnSuccess);
                assert(!memcmp(&before,&invalid,sizeof(invalid)) && !c.reference.sets && !port->accepted);
                ++malformed;
            }
        }
        if (mode==ok) {
#ifdef ORCHARD_PEER_DEMAND
            // The station is now UP, so the family goes through the
            // ordinary typed CREATE entry rather than the pre-join path.
            now+=88000000000ULL;
            assert(h.offered && !h.requested);
            // The station can already be UP while its first primary
            // is ineligible. Leave this offer for a clean next join.
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnNotReady);
            assert(!c.reference.sets && !h.requested && !s.owner.stopping());
            assert(!s.request.bsd_name[0] && !port->accepted);
            h.joined=true;
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
            assert(!port->accepted && !h.second.probe && c.reference.current==peer);
#ifdef ORCHARD_PEER_INTENT
            assert(!h.requested);
            now+=88000000000ULL;
            apple80211_awdl_sync_enabled activate{0,0,1};
            auto demand=[&] { return peer->setAWDL_SYNC_ENABLED(&activate); };
            for (unsigned fault=0;fault<9;++fault) {
                switch (fault) {
                case 0: c.work.gate=false; break;
                case 1: activate.version=2; break;
                case 2: activate.unk1=1; break;
                case 3: activate.enabled=2; break;
                case 4: h.joined=false; break;
                case 5: peer->setupBlocked=117; break;
                case 6: c.radioState=0; break;
                case 7: ++h.start.epoch[1]; break;
                case 8: c.reference.current=nullptr; break;
                }
                const auto copy=activate;
                assert(demand()!=kIOReturnSuccess && !h.requested && !port->accepted);
                assert(!memcmp(&copy,&activate,sizeof(copy)));
                c.work.gate=h.joined=true;
                c.radioState=1;
                peer->setupBlocked=0;
                c.reference.current=peer;
                if (fault==7) --h.start.epoch[1];
                activate={0,0,1};
            }
            activate.enabled=0;
            assert(demand()==kIOReturnSuccess && !h.requested);
            query(true);
            assert(!h.requested);
#else
            assert(h.requested);
#endif
#else
            c.work.thread=c.work.gate=false;
            c.work.gateContext=&s;
            c.work.beforeEntry=[](void *v) {
                auto &x=*static_cast<Scenario *>(v);
                assert(x.owner.typedStandby(&x.station,x.request)==kIOReturnSuccess);
            };
            fire();
            assert(!c.work.beforeEntry && c.reference.current==peer && !port->accepted);
            c.work.gate=true;
#endif
        }
        c.work.thread=true;
        if (mode==wrongOwner) c.reference.current=&s.station;
        if (mode==blocked) c.reference.reject=true;
        if (mode==alreadyThere) c.reference.current=peer;
        if (mode==foreign) c.cache.bits[3]|=32;
        const bool granted=(mode!=wrongOwner && mode!=blocked && mode!=foreign);
        assert((idle()==kIOReturnSuccess)==granted);
        if (granted) {
            assert(c.reference.current==peer && !strcmp(s.request.bsd_name,"awdl8"));
#ifdef ORCHARD_PEER_SETUP
            if (mode==ok || mode==alreadyThere) {
                inactiveSetup(*peer,6,0);
#ifdef ORCHARD_PEER_INTENT
                assert(h.requested);
#endif
                assert(!c.setupCalls && s.owner.setupHistory()==0x7fff);
                assert(!h.queued && !h.cancelled && !h.accepted && !port->accepted);
            }
#endif
            assert(idle()==kIOReturnSuccess && !port->accepted && !h.accepted);
            assert(!(s.owner.creationHistory()&256));
#ifdef ORCHARD_PEER_IDLE_QUERY
            for (const auto onThread:{true,false}) {
                c.work.thread=onThread;
                query(true);
                c.work.gate=false;
                query(false);
                c.work.gate=true;
                c.reference.current=nullptr;
                query(false);
                c.reference.current=peer;
                ++peerID;
                query(false);
                --peerID;
                ++h.start.epoch[1];
                query(false);
                --h.start.epoch[1];
                c.radioState=0;
                query(false);
                c.radioState=1;
                query(true);
            }
#endif
        } else assert(!s.request.bsd_name[0]);
        c.work.thread=c.work.gate=false;
        if (mode==foreign) {
            assert(!c.reference.sets && !s.owner.stopping());
            fire();
            assert(s.owner.stopping() && c.cache.bits[3]==32);
            // Simulate the family's withdrawal of its independent bits.
            c.cache.bits[3]=0;
        } else if (granted) {
#ifdef ORCHARD_PEER_DEMAND
            fire();
            assert(c.reportCalls==2 && (c.reported&3)==3 && !(c.reported&256));
            fire();
            assert(c.reportCalls==2 && !port->accepted && !h.accepted);
#ifdef ORCHARD_PEER_SETUP
            if (mode==ok || mode==alreadyThere) assert(c.setupCalls==1 && c.setupReport==0x7fff);
#endif
#endif
            now+=88000000000ULL;
            if (mode==ok && home!=6) {
                h.first.local[0][3]=uint8_t(home);
                s.station.stationAddress(h.first.local[0],false);
            }
            if (mode==stale) ++h.first.local[1][2];
            if (mode==lost) c.reference.current=&s.station;
            if (mode==revoked) c.countryPlan.channels[6]=0;
            if (mode==aborted) h.accept=false;
            h.first.sampled_ns=now;
            h.first.requested_ns=now-10;
            assert(p->arm(&c,&h,21));
            if (mode==late) now+=100000000;
            fire();
            if (!s.owner.stopping()) {
                assert(!port->accepted && h.second.probe && !h.accepted);
                h.ready=true;
                h.paired=mode!=unpaired;
                if (mode==expired || mode==unpaired) now+=100000000;
                if (mode==withdrawn) c.reference.current=nullptr;
                if (mode==conflict) c.cache.bits[18]=1;
                fire();
            }
        }
        if (mode==ok || mode==alreadyThere) {
            assert(port->accepted && h.accepted==1 && !s.owner.stopping());
#ifdef ORCHARD_PEER_INTENT
            assert(port->resumed==1);
#endif
            c.work.gate=true;
            assert(c.cache.loads==(home==6 ? 1u : 2u));
            assert(c.cache.bits[3]==(home==6 ? 0 : 32));
            assert(s.owner.peerChannel(&s.station)==home);
            assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
            assert(c.reference.sets==unsigned(mode==ok) && h.accepted==1 && (s.owner.creationHistory()&256));
#ifdef ORCHARD_PEER_IDLE_QUERY
            // The name survives association and the short registration
            // interval. It still does not imply a timing agreement.
            now+=1000000000ULL;
            query(true);
#ifdef ORCHARD_PEER_SETUP
            assert(peer->configured());
            inactiveSetup(*peer,home,1);
            assert(h.accepted==1 && !h.queued && !h.cancelled);
#endif
            h.timingBusy=true;
            query(false);
            h.timingBusy=false;
            h.paired=false;
            query(false);
            h.paired=true;
            c.reference.current=nullptr;
            query(false);
            c.reference.current=peer;
            c.cache.bits[18]^=1;
            query(false);
            c.cache.bits[18]^=1;
            query(true);
#endif
            c.work.gate=false;
            ++accepted;
        } else {
            assert(s.owner.stopping() && !port->accepted && !h.accepted && !(s.owner.creationHistory()&256));
            ++refused;
        }
        if (mode==conflict) c.cache.bits[18]=0;
#ifdef ORCHARD_PEER_IDLE_QUERY
        c.work.gate=true;
        query(mode==ok || mode==alreadyThere);
        c.work.gate=false;
#endif
        bool defer=false;
        assert(p->requestTerminate(&c,33) && p->willTerminate(&c,33));
        assert(p->didTerminate(&c,33,&defer) && defer);
        for (unsigned n=0;n<6 && !c.terminations;++n) fire();
        assert(c.terminations && scheduled->pending && !p->notifications);
        assert(!c.cache.bits[4] && !c.cache.bits[3]);
        if (mode==alreadyThere) {
            assert(!c.reference.clears && c.reference.current==peer);
            c.reference.current=nullptr;
        }
        if (mode==lost || mode==wrongOwner) {
            assert(!c.reference.clears && c.reference.current==&s.station);
            c.reference.current=nullptr;
        }
        port->inactive=true;
        port->base=port->open=port->parent=false;
        fire();
        assert(!scheduled->pending && p->notifications==1 && !blocks && c.refs==1);
        p->detach(&c);
        p->release();
        assert(!pumpLocks && !scheduled);
    }
    assert(!objects && accepted==8 && refused==48 && malformed==3584);
#ifdef ORCHARD_PEER_SETUP
    puts("Inactive setup: 16 local sequences, 3200 invalid schedule bytes, 1536 cluster changes and 768 foreign roots refused.");
#endif
    printf("Standby CREATE: %u promoted, %u interrupted, %u changed requests refused.\n",
           accepted,refused,malformed);
}
