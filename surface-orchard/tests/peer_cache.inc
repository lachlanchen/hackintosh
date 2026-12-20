// SPDX-License-Identifier: GPL-2.0-only
static void capabilityCache() {
    using Card=MarvellW8897Controller::Card;
    enum { late=Card::discardWrite+1, unclaimed, revoked, changed, wrongQueue, firstBit, afterBit=firstBit+152 };
    unsigned foreignChanges=0;
#ifdef ORCHARD_HOME_36
    constexpr unsigned homes[]={6,36,44,149};
#else
    constexpr unsigned homes[]={6,44,149};
#endif
    constexpr unsigned total=sizeof(homes)/sizeof(homes[0]);
    for (unsigned home:homes) {
        for (unsigned i=0;i<afterBit+152;++i) {
            const bool foreign=i>=afterBit;
            const unsigned bit=foreign ? i-afterBit : 0;
            if (foreign && (bit==32 || (bit==29 && home!=6))) continue;
            Scenario s;
            auto &c=s.c;
            auto &r=c.cache;
            s.host.first.channel=home;
            c.countryPlan.channels[home]=1;
            if (i<=Card::discardWrite) r.error=static_cast<Card::Fault>(i);
            if (i>=firstBit && !foreign) r.bits[(i-firstBit)/8]^=1u<<((i-firstBit)%8);
            c.work.gate=false;
            auto *p=OrchardPeerPump::install(&c);
            assert(p && p->arm(&c,&s.host,21));
            fire();
            auto *port=s.client();
            port->open=port->base=port->peer->bsd=true;
            fire();
            const auto start=now;
            for (unsigned wait:{4u,8u,16u,16u}) {
                assert(!r.loads && scheduled->due==now+wait*1000000);
                fire();
            }
            assert(!r.loads && now==start+44000000);
            s.host.ready=s.host.paired=true;
            c.work.gate=true;
            assert(!s.owner.advertisedChannel(&s.station));
            auto checkGetter=[&](IO80211SkywalkInterface *sender,bool eligible) {
                apple80211_capability_data data{};
                uint8_t expected[19]{};
                orchard::wifi::stationCapabilities(expected);
                if (eligible) orchard::wifi::addPeerCapability(home,c.countryPlan.country,c.countryPlan.channels,expected);
                const auto before=r.loads;
                const auto history=s.owner.creationHistory();
                assert(c.getCARD_CAPABILITIES(sender,&data)==kIOReturnSuccess);
                assert(data.version==APPLE80211_VERSION && !memcmp(expected,data.capabilities,sizeof(expected)));
                assert(r.loads==before && s.owner.creationHistory()==history);
            };
            c.work.thread=true;
            checkGetter(&s.station,false);
            c.work.thread=false;
            c.work.gate=false;
            if (i==wrongQueue) c.work.interrupt=3;
            if (i==late) now=start+100000000;
            fire();
            c.work.interrupt=0;
            const bool live=foreign || i==Card::none || i==Card::retainBits ||
                            i==unclaimed || i==revoked || i==changed;
            if (live) {
                assert(r.loads==1 && r.bits[4]==1 && r.bits[3]==(home==6 ? 0 : 32));
                assert(r.reads>=304);
                c.work.gate=true;
                assert(s.owner.advertisedChannel(&s.station)==home);
                assert(!s.owner.advertisedChannel(port->peer));
                assert(s.owner.creationHistory()==1 && !c.reportCalls);
                if (i==Card::none) {
                    assert(c.getCARD_CAPABILITIES(&s.station,nullptr)==kIOReturnBadArgument);
                    checkGetter(&s.station,true);
                    c.work.thread=true;
#ifdef ORCHARD_CONTROLLER_PEER
                    checkGetter(&s.station,true);
#else
                    checkGetter(&s.station,false);
#endif
                    checkGetter(nullptr,false);
                    checkGetter(port->peer,false);
                    c.work.gate=false;
                    checkGetter(&s.station,false);
                    c.work.gate=true;
                    c.radioState=0;
                    checkGetter(&s.station,false);
                    c.radioState=1;
                    c.prohibited=true;
                    checkGetter(&s.station,false);
                    c.prohibited=false;
                    s.host.paired=false;
                    checkGetter(&s.station,false);
                    s.host.paired=true;
                    c.work.thread=false;
                    auto wrong=s.request;
                    wrong.mac[4]^=0x80;
                    const auto original=wrong;
                    assert(s.station.setVIRTUAL_IF_CREATE(&wrong)==kIOReturnNotReady);
                    assert(!memcmp(&original,&wrong,sizeof(wrong)) && !port->accepted);
                    assert(s.owner.creationHistory()==(1|2|64|128) && !c.reportCalls);
                }
                if (i!=unclaimed)
                    assert(s.station.setVIRTUAL_IF_CREATE(&s.request)==kIOReturnSuccess);
                if (i==unclaimed) now=start+100000000;
#ifdef ORCHARD_CONTROLLER_PEER
                if (i==Card::none || i==unclaimed) {
                    c.work.thread=true;
                    checkGetter(&s.station,i!=unclaimed);
                    auto *saved=c.reference.current;
                    c.reference.current=nullptr;
                    checkGetter(&s.station,false);
                    c.reference.current=saved;
                    c.work.thread=false;
                }
#endif
                c.work.gate=false;
                if (i!=unclaimed) {
                    fire();
                    assert(r.loads==1 && scheduled->due==now+250000000);
                    assert(c.reportCalls==1 && c.reported==(i==Card::none ? (1|2|64|128|256) : (1|2|256)));
                    if (i==revoked) s.host.paired=false;
                    if (i==changed) r.bits[4]=0;
                    if (foreign) {
                        ++foreignChanges;
                        r.bits[bit/8]^=1u<<(bit%8);
                    }
                }
            } else if (i>=firstBit || i==wrongQueue || i==late) assert(!r.loads);
            else assert(r.loads==1 || r.loads==2);

            if (foreign || i==revoked || i==unclaimed || i==changed) {
                fire();
                assert(!p->notifications && scheduled->pending);
                assert(!s.owner.advertisedChannel(&s.station));
            }
            bool defer=false;
            assert(p->requestTerminate(&c,27) && p->willTerminate(&c,27));
            assert(p->didTerminate(&c,27,&defer) && defer);
            if (foreign || i==Card::lostFlag || i==Card::unexpected || i==Card::retainBits) {
                const auto before=r;
                for (unsigned j=0;j<4;++j) {
                    fire();
                    assert(!c.terminations && r.loads==(i==Card::retainBits ? 2u : 1u));
                    assert(!memcmp(r.bits,before.bits,sizeof(r.bits)) && !p->notifications);
                }
                // The family has independently retired its stale record.
                orchard::wifi::stationCapabilities(r.bits);
            }
            for (unsigned j=0;j<4 && !c.terminations;++j) fire();
            assert(c.terminations==1 && !p->notifications && scheduled->pending);
            assert(!s.owner.advertisedChannel(&s.station));
            if (foreign) assert(r.loads==1);
            else if (i>=firstBit) assert(!r.loads);
            else {
                uint8_t base[19]{};
                orchard::wifi::stationCapabilities(base);
                assert(!memcmp(r.bits,base,sizeof(base)));
                if (live && !(i==changed && home==6)) assert(r.loads==2);
            }
            port->inactive=true;
            port->base=port->open=port->parent=false;
            fire();
            assert(!scheduled->pending && p->notifications==1 && p->refs==1 && c.refs==1);
            p->detach(&c);
            p->release();
        }
    }
    assert(foreignChanges==150*total+1 && !scheduled && !pumpLocks && !objects && !blocks);
    printf("Card cache: %u channels, %u changed baselines, %u foreign changes, gated reads and withdrawal.\n",
           total,152*total,foreignChanges);
}
