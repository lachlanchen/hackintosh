// SPDX-License-Identifier: GPL-2.0-only
// The MLAN ring has already poisoned the original RX allocation. Only the
// native pool and consumer are doubles, not the frame or the controller.
extern "C" void peer_action_disconnect(void);
namespace {
enum ManagementFault {
    ActionGood, NoPool, EmptyPool, NoStorage, ShortStorage, ShortLength, PortChanged,
    ExpiredFrame, BackwardsClock, WrongSource, NoSignal, LinkChanged, RetireBefore, RetireAfter, ActionCount
};
void checkStationTime() {
    const orchard_management_stamp known{0x11223343,0x11223344,0x11223345,0x11223346,5};
    uint8_t field[4]{};
    orchard_management_time_be(field,&known);
    const uint8_t expected[]={0x11,0x22,0x33,0x44};
    assert(!memcmp(field,expected,sizeof(field)));
    unsigned reversed=0;
    const uint64_t bases[]={3,(uint64_t(1)<<32)-500,(uint64_t(1)<<63)-500,
                            UINT64_MAX-262144-1000};
    for (const auto start:bases) {
        for (uint64_t width=0;width<=1000;++width) {
            const orchard_management_stamp s{start-1,start,start+width,start+width,12};
            orchard_management_stamp accepted{};
            assert(orchard_management_bound(&accepted,&s));
            assert(orchard_management_bound(&accepted,&s));
            const __uint128_t average=(__uint128_t(s.early)+s.late)/2;
            assert(orchard_management_tsf(&accepted)==uint32_t(average));
            orchard_management_time_be(field,&accepted);
            uint32_t stored;
            memcpy(&stored,field,sizeof(stored));
            assert(__builtin_bswap32(stored)==uint32_t(average));
            reversed+=stored!=uint32_t(average);
            auto wrong=s;
            --wrong.prior;
            assert(!orchard_management_bound(&accepted,&wrong));
            wrong=s;
            ++wrong.early;
            assert(!orchard_management_bound(&accepted,&wrong));
            wrong=s;
            --wrong.late;
            assert(!orchard_management_bound(&accepted,&wrong));
            wrong=s;
            ++wrong.confirmed;
            assert(!orchard_management_bound(&accepted,&wrong));
            wrong=s;
            --wrong.rate;
            assert(!orchard_management_bound(&accepted,&wrong));
            assert(orchard_management_bound(&accepted,&s));
        }
    }
    const orchard_management_stamp bad[]={
        {0,2,3,4,5},{2,2,3,4,5},{1,3,2,4,5},{1,2,1003,1004,5},
        {1,2,3,2,5},{1,2,3,UINT64_MAX-262143,5}
    };
    orchard_management_stamp empty{};
    for (const auto &s:bad) assert(!orchard_management_bound(&empty,&s) && !empty.early);
    assert(reversed==3998);
    printf("Peer timestamp: 4004 round trips, %u changed by byte order.\n",reversed);
    puts("Management TSF: 4004 bounded midpoints, 20020 changed samples, six invalid bounds.");
}

void challengeReceipt() {
    auto &h=path->host;
    auto &s=h.peerRenew.prediction;
    orchard_management_stamp clock{};
    const auto current=[&] { return Host::checkManagement(&h,h.peerProbe.result,clock); };
    assert(current());
    ++s.samples[1].late;
    assert(!current());
    --s.samples[1].late;
    ++s.samples[0].binding.association;
    assert(!current());
    --s.samples[0].binding.association;
    ++s.samples[1].binding.epoch[0];
    assert(!current());
    --s.samples[1].binding.epoch[0];
    assert(current());
}

void endLink() {
    auto &phase=path->host.peerRenew.prediction.target.phase;
    assert(phase==OrchardPredictDelivering);
    peer_action_disconnect();
    assert(phase==OrchardPredictRetired);
}
struct ManagementPool {
    unsigned test=0,requested=0,given=0,returned=0,submitted=0;
    bool held=false;
    uint8_t data[161]{};
    size_t expected=117;
    size_t length=0;

    ManagementPool *getBuffer() {
        assert(!held && ++requested==1);
        if (test==EmptyPool) return nullptr;
        ++given;
        held=true;
        return this;
    }
    void *getBytesNoCopy() { assert(held); return test==NoStorage ? nullptr : data; }
    size_t getCapacity() const { assert(held); return expected-(test==ShortStorage); }
    size_t getLength() const { assert(held); return length; }
    void setLength(size_t n) {
        assert(held && n==expected && n<=getCapacity() && !length && data[n]==0);
        if (test==ActionGood) challengeReceipt();
        length=n-(test==ShortLength);
        if (test==PortChanged) ++peerID;
        if (test==ExpiredFrame) Host::clockNs+=16384000;
        if (test==BackwardsClock) --Host::clockNs;
        if (test==LinkChanged) ++path->host.linkGeneration;
        if (test==RetireBefore) endLink();
        assert(!path->card.owner.management());
    }
    void returnBuffer() { assert(held && !submitted && ++returned==1); held=false; }
};
ManagementPool actionPool;
ManagementPool *orchardManagementPool(IO80211Controller *controller) {
    assert(controller==&path->card && controller->work.gate && !actionPool.held);
    return actionPool.test==NoPool ? nullptr : &actionPool;
}
#ifdef ORCHARD_PEER_FOLLOW
#include "peer_setup.inc"
static void selectDirect(OrchardPeerInterface &iface,bool reentry) {
    auto &renew=path->host.peerRenew;
    auto &s=renew.prediction;
    auto &f=s.follow;
    assert(path->card.work.gate && f.state==OrchardFollowOffered);
    inactiveSetup(iface,44,reentry ? 0 : 1);
    assert(f.state==OrchardFollowOffered); // Own-root request.
    apple80211_awdl_sync_enabled enable{};
    assert(iface.setAWDL_SYNC_ENABLED(&enable)==kIOReturnSuccess);
    apple80211_awdl_sync_state next{1,1,{},{},1,0};
    memcpy(next.master,s.peer.remote,6);
    for (unsigned bit=0;bit<48;++bit) {
        auto other=next;
        other.master[bit/8]^=uint8_t(1u<<(bit%8));
        assert(iface.setAWDL_SYNC_STATE(&other)!=kIOReturnSuccess);
    }
    for (unsigned k=0;k<5;++k) {
        auto bad=next;
        if (!k) bad.mode=0;
        if (k==1) bad.mode=256;
        if (k==2) bad.state=0;
        if (k==3) bad.reserved=1;
        if (k==4) bad.padding[1]=1;
        assert(iface.setAWDL_SYNC_STATE(&bad)!=kIOReturnSuccess);
    }
    assert(iface.setAWDL_SYNC_STATE(&next)==kIOReturnSuccess);
    enable.enabled=1;
    assert(iface.setAWDL_SYNC_ENABLED(&enable)==kIOReturnNotReady);
    assert(f.state==OrchardFollowReady && f.plan.channel==44 && f.plan.period==110 &&
           f.plan.mode==1 && f.plan.source.probe==renew.token && f.plan.source.confirmed_ns==s.confirmed_ns &&
           !memcmp(f.plan.source.master,s.peer.remote,6));
    const auto saved=f.plan;
#ifdef ORCHARD_PEER_REPEAT
    auto &h=path->host;
    const auto history=f.history;
    const auto check=[&](const orchard_follow_plan &plan) {
        return Host::repeatPeer(&h,h.peerProbe.result,&plan);
    };
    assert(check(saved));
#ifdef ORCHARD_PEER_CONTROL_REPEAT
    apple80211_awdl_master_channel channel{1,44};
    apple80211_awdl_presence_mode presence{1,4};
    apple80211_awdl_sync_params params{0,16,16,16,110,0};
    auto keep=params;
    keep.availability_window_length=keep.availability_window_period=
        keep.extension_length=keep.synchronization_frame_period=UINT32_MAX;
    apple80211_awdl_sync_channel_sequence slots{};
    memcpy(&slots,saved.slots,sizeof(saved.slots));
    slots.version=0;
    memset(reinterpret_cast<uint8_t *>(&slots)+sizeof(saved.slots),0xa5,sizeof(slots)-sizeof(saved.slots));
    const auto beforeSlots=slots;
    const auto beforeParams=params;
    const auto beforeKeep=keep;
    const auto again=[&](IOReturn want) {
        assert(iface.setAWDL_MASTER_CHANNEL(&channel)==want);
        assert(iface.setAWDL_PRESENCE_MODE(&presence)==want);
        assert(iface.setAWDL_SYNC_PARAMS(&params)==want);
        assert(iface.setAWDL_SYNC_PARAMS(&keep)==want);
        assert(iface.setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(&slots)==want);
        assert(!memcmp(&beforeSlots,&slots,sizeof(slots)) &&
               !memcmp(&beforeParams,&params,sizeof(params)) && !memcmp(&beforeKeep,&keep,sizeof(keep)));
        assert(!memcmp(&saved,&f.plan,sizeof(saved)) && f.history==history &&
               !f.resumes && !renew.change.phase && !renew.publication.state);
    };
    again(kIOReturnSuccess);
    presence.mode=3;
    assert(iface.setAWDL_PRESENCE_MODE(&presence)==kIOReturnBadArgument);
    presence.mode=4;
    assert(f.state==OrchardFollowReady);
#endif
    for (unsigned i=0;i<12;++i) {
        auto other=saved;
        if (!i) ++other.source.probe;
        else if (i==1) ++other.source.confirmed_ns;
        else if (i==2) ++other.mode;
        else if (i==3) ++other.period;
        else if (i==4) ++other.channel;
        else if (i==5) other.slots[15]^=1;
        else other.source.master[i-6]^=1;
        assert(!check(other));
    }
    const auto stamp=Host::clockNs;
    Host::clockNs=saved.source.confirmed_ns+16384000;
    assert(!check(saved));
    assert(iface.setAWDL_SYNC_STATE(&next)==kIOReturnNotReady && f.state==OrchardFollowReady);
#ifdef ORCHARD_PEER_CONTROL_REPEAT
    again(kIOReturnNotReady);
#endif
    Host::clockNs=saved.source.confirmed_ns-1;
    assert(!check(saved));
    Host::clockNs=stamp;
    assert(orchard_follow_advance(&f,OrchardFollowReady,OrchardFollowTaken));
    assert(iface.setAWDL_SYNC_STATE(&next)==kIOReturnNotReady && f.state==OrchardFollowTaken &&
           !f.resumes && !renew.change.phase && !renew.publication.state);
#ifdef ORCHARD_PEER_CONTROL_REPEAT
    again(kIOReturnNotReady);
    assert(f.state==OrchardFollowTaken);
#endif
    // Undo only the fixture's injected acquisition. The real worker owns
    // the next transition and must still exercise the entire data path.
    assert(orchard_follow_advance(&f,OrchardFollowTaken,OrchardFollowReady));
    ++h.linkGeneration;
    assert(!check(saved));
    --h.linkGeneration;
    for (unsigned i=0;i<3;++i) {
        assert(iface.setAWDL_SYNC_STATE(&next)==kIOReturnSuccess);
#ifdef ORCHARD_PEER_CONTROL_REPEAT
        again(kIOReturnSuccess);
#endif
        assert(f.state==OrchardFollowReady && !memcmp(&saved,&f.plan,sizeof(saved)) &&
               f.history==history && !f.resumes && !renew.change.phase && !renew.publication.state);
    }
#endif
    assert(iface.setAWDL_SYNC_ENABLED(&enable)==kIOReturnNotReady &&
           !memcmp(&saved,&f.plan,sizeof(saved)));
    assert(iface.getAWDL_SYNC_ENABLED(&enable)==kIOReturnSuccess && !enable.enabled);
    assert(!renew.change.phase && !renew.publication.state);
    printf("Direct master selection %s: 53 refused states, copied request and disabled until timing.\n",
           reentry ? "inside input" : "after input");
#ifdef ORCHARD_PEER_CONTROL_REPEAT
    puts("Timing duplicates: five canonical writes in each of six checks. No new grant.");
#endif
}
#endif
void orchardManagementInput(OrchardPeerInterface *peer,ManagementPool *p,
                            unsigned kind,void *info,unsigned long bytes) {
    assert(peer==path->port().peer && path->card.work.gate && p==&actionPool && p->held);
    assert(kind==12 && info && bytes==72 && p->length==p->expected &&
           (p->length==117 || p->length==160 || p->length==157 ||
            p->length==159 || p->length==141) && !p->returned);
    assert(p->test==ActionGood || p->test==RetireAfter);
    assert(!Host::armPeerClock(&path->host,path->host.peerProbe.result));
    const uint8_t hdr[]={0xd0,0,0,0,255,255,255,255,255,255,2,8,0,0,0,2,
                         0,0x25,0,255,0x94,0x73,0xc0,0xab,0x7f,0,23,242,8,16,3,0};
    assert(!memcmp(p->data,hdr,sizeof(hdr)));
    if (p->length==141) {
        const auto counter=path->host.peerRenew.prediction.samples[1].timing.counter;
        uint32_t ticks=uint32_t(counter)*16384+8192;
        for (unsigned i=0;i<8;++i) assert(p->data[32+i]==uint8_t(ticks>>(8*(i%4))));
    } else for (unsigned i=32;i<40;++i) assert(p->data[i]==255);
    uint8_t expected[72]{2,8,0,0,0,2};
    expected[12]=1;
    expected[16]=44;
    expected[20]=p->test==ActionGood ? 18 : 16;
    expected[44]=205;
    expected[45]=expected[46]=expected[47]=255;
    const auto &b=path->host.peerRenew.prediction.samples[1];
    const auto tsf=uint32_t((__uint128_t(b.early)+b.late)/2);
    assert(tsf && tsf!=UINT32_MAX);
    for (unsigned i=0;i<4;++i) expected[48+i]=uint8_t(tsf>>(24-8*i));
    assert(!memcmp(info,expected,sizeof(expected)));
    assert(++p->submitted==1);
#ifdef ORCHARD_PEER_FOLLOW
    if (path->host.peerRenew.prediction.measure && b.timing.counter==1)
        selectDirect(*peer,true);
#endif
    p->held=false;
    memset(p->data,0xdd,sizeof(p->data));
    if (p->test==RetireAfter) endLink();
}
}
#include "PeerManagement.inc"

extern "C" void peer_handoff_management(t_u64 stamp,int mode,const t_u8 *fields) {
    path->enter(stamp);
    auto &s=path->host.peerRenew.prediction;
    auto &owner=path->card.owner;
    if (mode<0) {
        assert(!owner.management() && s.target.phase!=OrchardPredictMeasured);
        path->leave(0);
        return;
    }
    assert(mode<ActionCount && s.target.phase==OrchardPredictMeasured);
    if (mode==ActionGood) checkStationTime();
    size_t length=s.samples[1].timing.root_claim ? 160 : 117;
    uint8_t expectedFields[77];
    memcpy(expectedFields,fields,77);
    size_t fieldBytes=77;
#ifdef ORCHARD_PEER_EMBEDDED
    const auto &timing=s.samples[1].timing;
    if (timing.form) {
        assert(timing.home==0xffff && timing.root_claim && s.samples[0].timing.form==timing.form);
        const auto compact=timing.form==OrchardAwSimple;
        const unsigned n=compact ? 55 : timing.counter==3 ? 71 : 73;
        fieldBytes=3+n;
        length=40+fieldBytes+43;
        expectedFields[1]=uint8_t(n);
        memcpy(expectedFields+36,fields+39,38);
        if (n==73) expectedFields[74]=expectedFields[75]=0;
        if (compact) {
            assert(timing.counter==65535 || timing.counter==0 || timing.counter==7 || timing.counter==3);
            expectedFields[37]=0;
            expectedFields[4]=expectedFields[18]=8;
            expectedFields[12]=0; expectedFields[13]=0x18;
            expectedFields[32]=uint8_t(timing.counter+1);
            expectedFields[33]=uint8_t((timing.counter+1u)>>8);
            memset(expectedFields+42,44,16);
        }
    }
#endif
    assert(s.management.length==length && !memcmp(s.management.bytes+40,expectedFields,fieldBytes));
    const size_t election=40+fieldBytes;
    if (length==election+43)
        assert((mode==ActionGood || mode==ShortLength) && s.samples[0].timing.root_claim &&
               s.management.bytes[election]==24 && s.management.bytes[election+1]==40 &&
               !memcmp(s.management.bytes+election+3,fields+24,6));
    assert(s.management.dbm==-51);
    const auto id=peerID;
    const auto generation=path->host.linkGeneration;
    actionPool=ManagementPool{};
    actionPool.test=mode;
    actionPool.expected=length;
    path->card.work.gate=false;
    assert(!owner.management() && s.management.length);
    assert(!owner.dispatchManagement(&path->card,&path->host,path->token+1));
    assert(!owner.dispatchManagement(&path->card,nullptr,path->token));
    assert(!owner.dispatchManagement(nullptr,&path->host,path->token));
    path->card.work.gate=true;
    assert(!owner.dispatchManagement(&path->card,&path->host,path->token));
    if (mode==WrongSource) ++s.management.bytes[10];
    if (mode==NoSignal) s.management.dbm=0;
    path->card.work.gate=false;
    assert(owner.dispatchManagement(&path->card,&path->host,path->token)==(mode==ActionGood));
    path->card.work.gate=true;
#ifdef ORCHARD_PEER_FOLLOW
    if (s.measure && s.samples[1].timing.counter!=1) {
        auto &iface=*path->port().peer;
        selectDirect(iface,false);
        if (s.samples[1].timing.counter==3 && s.samples[1].timing.home==1) {
#ifdef ORCHARD_PEER_REPEAT
#ifdef ORCHARD_PEER_CONTROL_REPEAT
            apple80211_awdl_sync_params changed{1,16,16,16,111,0};
            assert(iface.setAWDL_SYNC_PARAMS(&changed)==kIOReturnSuccess);
#else
            apple80211_awdl_sync_state changed{1,1,{},{},2,0};
            memcpy(changed.master,s.peer.remote,6);
            assert(iface.setAWDL_SYNC_STATE(&changed)==kIOReturnSuccess);
#endif
            assert(s.follow.state==OrchardFollowClosed && !s.follow.resumes);
#endif
            apple80211_awdl_sync_enabled disable{};
            assert(iface.setAWDL_SYNC_ENABLED(&disable)==kIOReturnSuccess);
            assert(s.follow.state==OrchardFollowClosed);
        }
    }
#endif
    peerID=id;
    path->host.linkGeneration=generation;
    assert(!actionPool.held && actionPool.given==actionPool.returned+actionPool.submitted);
    assert(actionPool.submitted==(mode==ActionGood || mode==RetireAfter));
    assert(actionPool.requested==(mode!=NoPool && mode!=WrongSource && mode!=NoSignal));
    const unsigned expected=mode>=RetireBefore ? OrchardPredictRetired :
        mode==ActionGood ? OrchardPredictReading : OrchardPredictMeasured;
    assert(!owner.management() && s.target.phase==expected);
    assert(!s.management.length && !s.management.dbm);
    for (uint8_t value:s.management.bytes) assert(!value);
    path->leave(mode==ActionGood);
}
