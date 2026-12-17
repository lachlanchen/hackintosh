// SPDX-License-Identifier: GPL-2.0-only
// The MLAN ring has already poisoned the original RX allocation. Only the
// native pool and consumer are doubles, not the frame or the controller.
extern "C" void peer_action_disconnect(void);
namespace {
enum ManagementFault {
    ActionGood, NoPool, EmptyPool, NoStorage, ShortStorage, ShortLength, PortChanged,
    ExpiredFrame, BackwardsClock, WrongSource, NoSignal, LinkChanged, RetireBefore, RetireAfter, ActionCount
};
void endLink() {
    auto &phase=path->host.peerRenew.prediction.target.phase;
    assert(phase==OrchardPredictDelivering);
    peer_action_disconnect();
    assert(phase==OrchardPredictRetired);
}
struct ManagementPool {
    unsigned test=0,requested=0,given=0,returned=0,submitted=0;
    bool held=false;
    uint8_t data[118]{};
    size_t length=0;

    ManagementPool *getBuffer() {
        assert(!held && ++requested==1);
        if (test==EmptyPool) return nullptr;
        ++given;
        held=true;
        return this;
    }
    void *getBytesNoCopy() { assert(held); return test==NoStorage ? nullptr : data; }
    size_t getCapacity() const { assert(held); return test==ShortStorage ? 116 : 117; }
    size_t getLength() const { assert(held); return length; }
    void setLength(size_t n) {
        assert(held && n==117 && n<=getCapacity() && !length && data[n]==0);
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
void orchardManagementInput(OrchardPeerInterface *peer,ManagementPool *p,
                            unsigned kind,void *info,unsigned long bytes) {
    assert(peer==path->port().peer && path->card.work.gate && p==&actionPool && p->held);
    assert(kind==12 && info && bytes==72 && p->length==117 && !p->returned);
    assert(p->test==ActionGood || p->test==RetireAfter);
    assert(!Host::armPeerClock(&path->host,path->host.peerProbe.result));
    const uint8_t hdr[]={0xd0,0,0,0,255,255,255,255,255,255,2,8,0,0,0,2,
                         0,0x25,0,255,0x94,0x73,0xc0,0xab,0x7f,0,23,242,8,16,3,0};
    assert(!memcmp(p->data,hdr,sizeof(hdr)));
    for (unsigned i=32;i<40;++i) assert(p->data[i]==255);
    uint8_t expected[72]{2,8,0,0,0,2};
    expected[12]=1;
    expected[16]=44;
    expected[20]=16;
    expected[44]=205;
    expected[45]=expected[46]=expected[47]=255;
    assert(!memcmp(info,expected,sizeof(expected)));
    assert(++p->submitted==1);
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
    assert(s.management.length==117 && !memcmp(s.management.bytes+40,fields,77));
    assert(s.management.dbm==-51);
    const auto id=peerID;
    const auto generation=path->host.linkGeneration;
    actionPool=ManagementPool{};
    actionPool.test=mode;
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
