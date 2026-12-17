// SPDX-License-Identifier: GPL-2.0-only
// Invented values. No real service details, device identifiers or radio.
static OrchardPeerIndication::Payload indicationBody(bool scheduled) {
    return {scheduled ? 225u : 149u,scheduled ? 100u : 0u,scheduled ? 1u : 0u,
            {255,255,255,255,255,255},{2,0,0,0,0,2},
            17,{2,1,0,1,2,1,0,2,16,1,0,3,21,2,0,4,5}};
}

static void indicationRecords() {
    using MI=OrchardPeerIndication;
    for (bool scheduled:{false,true}) {
        auto in=indicationBody(scheduled);
        assert(MI::valid(in));
        const auto envelope=OrchardIndicationFormat::wrap(in);
        assert(!envelope.version && envelope.profile==6 && envelope.length==17 &&
               envelope.payload==in.bytes && envelope.offsetUs==in.offsetUs && envelope.bitmap==in.bitmap);
        for (unsigned n=0;n<sizeof(in.bytes)+2;++n) {
            in.length=n;
            assert(MI::valid(in)==(n==4 || n==8 || n==12 || n==17));
        }
        in.length=17;
        for (unsigned i=0;i<48;++i) {
            in.destination[i/8]^=1u<<(i%8);
            assert(!MI::valid(in));
            in.destination[i/8]^=1u<<(i%8);
        }
        for (unsigned n=0;n<65536;++n) {
            in.offsetUs=n;
            assert(MI::valid(in)==(scheduled ? n<16384 : !n));
        }
        in.offsetUs=0;
        in.bitmap^=1;
        assert(!MI::valid(in));
        in=indicationBody(scheduled);
        in.command=151;
        assert(!MI::valid(in));
        in=indicationBody(scheduled);
        in.bytes[8]=21;
        in.bytes[9]=2;
        in.bytes[13]=21;
        in.bytes[14]=2;
        in.length=18;
        assert(!MI::valid(in));
        in=indicationBody(scheduled);
        in.bytes[8]=22;
        assert(MI::valid(in));
        in.bytes[8]=4;
        assert(!MI::valid(in));
        in=indicationBody(scheduled);
        in.length=sizeof(in.bytes);
        for (unsigned n=0;n<65536;++n) {
            in.bytes[1]=uint8_t(n);
            in.bytes[2]=uint8_t(n>>8);
            if (n==sizeof(in.bytes)-3) assert(MI::valid(in));
            else if (n>sizeof(in.bytes)-3 || !n) assert(!MI::valid(in));
        }
    }
    puts("Peer indication: two broadcast routes, 131072 offsets, 96 changed destination bits.");
}

static void indicationOwnership() {
    using MI=OrchardPeerIndication;
    using Ticket=MI::Ticket;
    for (bool scheduled:{false,true}) {
        const auto initial=indicationBody(scheduled);
        for (unsigned n=0;n<72;++n) {
            Scenario s;
            s.verify();
            auto &o=s.owner;
            auto *target=s.client()->peer;
            Ticket t;
            MI::Payload out{};
            out.length=99;
            assert(!o.stageIndication(t,initial));
            assert(o.create(&s.station,&s.request)==kIOReturnSuccess);
            target->indicationFault=n;
            if (n==12) target->indicationBlocked=initial.command;
            if (n==13) target->pretend=true;
            if (n==14) target->replaceOnReturn=&stationID;
            if (n==15) s.host.disconnectAt=s.host.reviews+3;
            auto in=initial;
            memset(in.bytes+in.length,0x5a,sizeof(in.bytes)-in.length);
            assert(o.stageIndication(t,in)==!n);
            if (n!=15) assert(target->lastCommand==initial.command);
            if (n==14) --stationID;
            if (!n) {
                in.bytes[3]=0;
                s.c.work.gate=false;
                assert(!o.takeIndication(t,out) && out.length==99);
                s.c.work.gate=true;
                now+=99999999;
                assert(o.takeIndication(t,out) && !memcmp(&initial,&out,sizeof(out)));
            } else assert(out.length==99);
            assert(!o.takeIndication(t,out) && target->indicationEmpty());
            assert(!s.host.queued && !s.host.cancelled);
            s.close();
        }
        for (unsigned n=0;n<15;++n) {
            Scenario s;
            s.verify();
            auto &o=s.owner;
            auto *target=s.client()->peer;
            assert(o.create(&s.station,&s.request)==kIOReturnSuccess);
            Ticket t,next;
            MI::Payload out{};
            out.length=99;
            OrchardPeerTemplate::Ticket sync;
            OrchardPeerTemplate::Payload psf{5,{21,2,0,1,2}},tmp{};
            assert(o.stageTemplate(sync,psf));
            assert(o.stageIndication(t,initial) && !o.stageIndication(t,initial));
            if (n==0) now+=100000000;
            if (n==1) --now;
            if (n==2) target->indicationBlocked=initial.command;
            if (n==3) ++peerID;
            if (n==4) ++stationID;
            if (n==5) s.c.prohibited=true;
            if (n==6) {
                auto bad=initial;
                bad.context[5]=1; // station address, not the independent identity
                assert(!o.stageIndication(next,bad));
            }
            if (n==7) assert(target->setAWDL_OOB_REQUEST(nullptr)!=kIOReturnSuccess);
            if (n==8) {
                auto *p=reinterpret_cast<apple80211_awdl_oob_request *>(uintptr_t(1));
                assert(target->setAWDL_OOB_AUTO_REQUEST(p)!=kIOReturnSuccess);
            }
            if (n==9) {
                OrchardPeerOwner::Update op;
                orchard_sync_request update{OrchardSyncPresence,8,{1,0,0,0,4}};
                assert(o.submit(op,update) && !o.stageIndication(next,initial) && o.abandon(op));
            }
            if (n==10) {
                s.client()->blocked=true;
                assert(!o.stop() && target->closed);
                s.client()->blocked=false;
            }
            if (n==11) s.host.disconnectAt=s.host.reviews+1;
            if (n==12) {
                auto other=indicationBody(!scheduled);
                const uint8_t cluster[6]={0,0x25,0,0xff,0x94,0x73};
                memcpy(other.context,cluster,6);
                other.length=sizeof(other.bytes);
                other.bytes[1]=173;
                other.bytes[2]=4;
                assert(o.stageIndication(next,other));
                assert(!o.takeIndication(t,out) && o.takeIndication(next,out));
                assert(!memcmp(&other,&out,sizeof(out)) && !o.takeIndication(next,out));
                assert(o.takeTemplate(sync,tmp) && !memcmp(&psf,&tmp,sizeof(psf)));
            }
            if (n==13) {
                auto bad=initial;
                bad.length=1201;
                assert(!o.stageIndication(next,bad));
            }
            if (n==14) {
                target->indicationBlocked=scheduled ? 149 : 225;
                assert(o.takeTemplate(sync,tmp) && o.takeIndication(t,out));
                assert(!memcmp(&initial,&out,sizeof(out)));
            }
            assert(!o.takeIndication(t,out) && target->indicationEmpty());
            if (n!=12 && n!=14) assert(out.length==99);
            if (n==3) --peerID;
            if (n==4) --stationID;
            s.c.prohibited=false;
            s.close();
        }
    }
    puts("Peer indication: 174 owner handoffs, 112 changed descriptor bytes, no transmission.");
}
