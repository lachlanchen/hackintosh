// SPDX-License-Identifier: GPL-2.0-only
// Artificial service fields only. No Apple memory or wireless interface.
static void templateRecords() {
    using Template=OrchardPeerTemplate;
    Template::Payload record{43,{24,40,0}};
    for (unsigned tag=0;tag<256;++tag) {
        record.bytes[0]=uint8_t(tag);
        assert(Template::valid(record)==(tag==6 || tag==12 || tag==24));
    }
    record.bytes[0]=24;
    for (unsigned n=0;n<65536;++n) {
        record.bytes[1]=uint8_t(n);
        record.bytes[2]=uint8_t(n>>8);
        assert(Template::valid(record)==(n==40));
    }
    record={66,{6,5,0,0,0,0,0,0,12,7,0,0,0,0,0,0,0,0,21,2,0,0,0,24,40,0}};
    for (unsigned n=0;n<=sizeof(record.bytes)+1;++n) {
        record.length=n;
        assert(Template::valid(record)==(n==8 || n==18 || n==23 || n==66));
    }
    record.length=UINT32_MAX;
    assert(!Template::valid(record));
    for (unsigned offset:{0,8,18,23}) {
        auto n=3+record.bytes[offset+1];
        memcpy(record.bytes+66,record.bytes+offset,n);
        record.length=66+n;
        assert(!Template::valid(record));
    }
    puts("Peer template: 256 types, 65536 field lengths, exact record boundaries and four duplicates.");
}

static void templateOwnership() {
    using Template=OrchardPeerTemplate;
    using Ticket=Template::Ticket;
    const Template::Payload initial{5,{21,2,0,1,2}};
    for (unsigned n=0;n<=15;++n) {
        Scenario s;
        s.verify();
        auto *target=s.client()->peer;
        Ticket t;
        Template::Payload out{1,{99}};
        assert(!s.owner.stageTemplate(t,initial));
        assert(s.owner.create(&s.station,&s.request)==kIOReturnSuccess);
        target->templateFault=n;
        target->templateBlocked=n==13;
        target->pretend=n==14;
        if (n==15) s.host.disconnectAt=s.host.reviews+3;
        auto input=initial;
        memset(input.bytes+5,0xff,sizeof(input.bytes)-5);
        assert(s.owner.stageTemplate(t,input)==!n);
        input.bytes[4]=0;
        if (!n) {
            s.c.work.gate=false;
            assert(!s.owner.takeTemplate(t,out) && out.length==1);
            s.c.work.gate=true;
            now+=99999999;
            assert(s.owner.takeTemplate(t,out) && !memcmp(&out,&initial,sizeof(out)));
        } else {
            assert(out.length==1 && out.bytes[0]==99);
        }
        assert(!s.owner.takeTemplate(t,out) && target->templateEmpty());
        assert(!s.host.queued && !s.host.cancelled);
        s.close();
    }

    for (unsigned n=0;n<=14;++n) {
        Scenario s;
        s.verify();
        auto &o=s.owner;
        auto *target=s.client()->peer;
        auto &id=n&1 ? stationID : peerID;
        assert(o.create(&s.station,&s.request)==kIOReturnSuccess);
        Ticket first,next;
        Template::Payload out{1,{99}},big{512,{6,253,1}},bad{3,{4,0,0}};
        big.bytes[511]=0x77;
        if (n<=1) target->replaceOnReturn=&id;
        assert(o.stageTemplate(first,initial)==(n>=2));
        assert(!o.stageTemplate(first,big));
        if (n<=1) --id;
        if (n==2) now+=100000000;
        if (n==3) --now;
        if (n==4) target->templateBlocked=true;
        if (n==5) ++stationID;
        if (n==6) ++peerID;
        if (n==7) s.c.prohibited=true;
        if (n==8) assert(!o.stageTemplate(next,bad));
        if (n==9) assert(o.stageTemplate(next,big));
        if (n==10) assert(target->setAWDL_SYNC_FRAME_TEMPLATE(nullptr)!=kIOReturnSuccess);
        if (n==11) {
            auto *unknown=reinterpret_cast<apple80211_awdl_sync_frame_template *>(uintptr_t(1));
            assert(target->setAWDL_SYNC_FRAME_TEMPLATE(unknown)!=kIOReturnSuccess);
        }
        if (n==12) {
            OrchardPeerOwner::Update op;
            orchard_sync_request update{OrchardSyncPresence,8,{1,0,0,0,4}};
            assert(o.submit(op,update) && !o.stageTemplate(next,initial) && o.abandon(op));
        }
        if (n==13) {
            s.client()->blocked=true;
            assert(!o.stop() && target->closed);
            s.client()->blocked=false;
        }
        if (n==14) s.host.disconnectAt=s.host.reviews+1;
        assert(!o.takeTemplate(first,out) && out.length==1 && out.bytes[0]==99);
        if (n==9) {
            assert(o.takeTemplate(next,out) && !memcmp(&big,&out,sizeof(big)));
            assert(!o.takeTemplate(next,out));
        }
        assert(target->templateEmpty());
        if (n==5) --stationID;
        if (n==6) --peerID;
        s.c.prohibited=false;
        s.close();
    }
    puts("Peer template: 31 handoffs, bounded local copies, gate, expiry, replacement and withdrawal.");
}
