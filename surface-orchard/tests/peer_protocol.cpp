// SPDX-License-Identifier: GPL-2.0-only
#ifdef KERNEL
#include "NativeApple.hpp"
#include "IO80211AWDLProtocol.h"
#else
// The runtime fixture does not link IOKit or manufacture an OSObject.
using IOReturn = int;
enum { kIOReturnSuccess=0, kIOReturnBadArgument=1, kIOReturnNotReady=2 };
struct apple80211_awdl_sync_enabled;
struct apple80211_awdl_sync_params;
struct apple80211_awdl_sync_state;
struct apple80211_awdl_presence_mode;
struct apple80211_awdl_master_channel;
struct apple80211_awdl_sync_channel_sequence;
struct IO80211AWDLProtocol {
    virtual IOReturn getAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) = 0;
    virtual IOReturn getAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) = 0;
    virtual IOReturn getAWDL_SYNC_STATE(apple80211_awdl_sync_state *) = 0;
    virtual IOReturn getAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) = 0;
    virtual IOReturn getAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) = 0;
    virtual IOReturn getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) = 0;
    virtual IOReturn setAWDL_SYNC_ENABLED(apple80211_awdl_sync_enabled *) = 0;
    virtual IOReturn setAWDL_SYNC_PARAMS(apple80211_awdl_sync_params *) = 0;
    virtual IOReturn setAWDL_SYNC_STATE(apple80211_awdl_sync_state *) = 0;
    virtual IOReturn setAWDL_PRESENCE_MODE(apple80211_awdl_presence_mode *) = 0;
    virtual IOReturn setAWDL_MASTER_CHANNEL(apple80211_awdl_master_channel *) = 0;
    virtual IOReturn setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(apple80211_awdl_sync_channel_sequence *) = 0;
};
#endif
#include "PeerGetters.hpp"

class PeerCase : public OrchardPeerTiming<IO80211AWDLProtocol, PeerCase> {
public:
    orchard_sync_key key;
    const void *span;
    unsigned length;
    bool reading=false;
    unsigned fault=0;
    OrchardPeerCall call;
    orchard_peer_registration link{{1,3},5,21,100,101,0x102,
        {{2,0,0,0,0,1},{2,0,0,0,0,2}},{2,0,0,0,0,3},6};
    orchard_sync_request record{};
    bool matchesEnvelope(orchard_sync_key field,const void *base,unsigned size,OrchardPeerCall::Receipt &proof) {
        return !reading && call.match(this,link,OrchardPeerCall::Use::confirm,field,base,size,proof);
    }
    bool matchesOutput(orchard_sync_key field,void *base,unsigned size,OrchardPeerCall::Receipt &proof) {
        return reading && call.match(this,link,OrchardPeerCall::Use::reply,field,base,size,proof);
    }
    bool readSync(orchard_sync_key field,uint64_t &serial,orchard_sync_request *response) {
        if (!reading || field!=key || fault==1) return false;
        if (!response) {
            if (fault==6 || serial!=73) return false;
            if (fault==8) call.cancel();
            if (fault==9) ++serial;
            if (fault==10 || fault==11) {
                call.cancel();
                OrchardPeerCall::Scope replace(call,this,link,OrchardPeerCall::Use::reply,
                                               field,fault==10 ? this : span,length-(fault==11));
                if (replace) return false;
            }
            return true;
        }
        if (serial) return false;
        serial=fault==7 ? 0 : 73;
        *response=record;
        if (fault==2) response->key=OrchardSyncComplete;
        if (fault==3) ++response->count;
        if (fault==4) reading=false;
        return true;
    }
    IOReturn commitSync(const orchard_sync_request &copy,const OrchardPeerCall::Receipt &proof) {
        record = copy;
        return copy.count && proof.ticket()==73 && proof.consume() ? 0 : 1;
    }
};
template class OrchardPeerSetters<IO80211AWDLProtocol, PeerCase>;
template class OrchardPeerTiming<IO80211AWDLProtocol, PeerCase>;

#ifdef KERNEL
static_assert(__is_abstract(PeerCase), "No concrete kernel peer in the fixture");
static_assert(sizeof(OrchardPeerTiming<IO80211AWDLProtocol,PeerCase>) == 0x120);
#else
extern "C" int peer_getter(const orchard_sync_request *in,orchard_sync_key which,
                           orchard_sync_key envelope,void *span,unsigned n,void *arg,unsigned fault) {
    PeerCase fixture{};
    fixture.key=envelope;
    fixture.span=span;
    fixture.length=n;
    fixture.reading=fault!=5;
    fixture.record=*in;
    fixture.fault=fault;
    OrchardPeerCall::Scope live(fixture.call,&fixture,fixture.link,OrchardPeerCall::Use::reply,
                                envelope,span,n);
    IO80211AWDLProtocol &api=fixture;
    int result;
    switch (which) {
    case OrchardSyncEnable:
        result=api.getAWDL_SYNC_ENABLED(static_cast<apple80211_awdl_sync_enabled *>(arg)); break;
    case OrchardSyncParams:
        result=api.getAWDL_SYNC_PARAMS(static_cast<apple80211_awdl_sync_params *>(arg)); break;
    case OrchardSyncState:
        result=api.getAWDL_SYNC_STATE(static_cast<apple80211_awdl_sync_state *>(arg)); break;
    case OrchardSyncPresence:
        result=api.getAWDL_PRESENCE_MODE(static_cast<apple80211_awdl_presence_mode *>(arg)); break;
    case OrchardSyncChannel:
        result=api.getAWDL_MASTER_CHANNEL(static_cast<apple80211_awdl_master_channel *>(arg)); break;
    case OrchardSyncSequence:
        result=api.getAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(
            static_cast<apple80211_awdl_sync_channel_sequence *>(arg)); break;
    default: return 0;
    }
    return result==kIOReturnSuccess;
}

extern "C" int peer_setter(orchard_sync_request *out, orchard_sync_key which,
                           orchard_sync_key envelope, const void *span, unsigned n, void *arg) {
    PeerCase fixture{};
    fixture.key = envelope;
    fixture.span = span;
    fixture.length = n;
    OrchardPeerCall::Scope live(fixture.call,&fixture,fixture.link,OrchardPeerCall::Use::confirm,
                                envelope,span,n,73);
    IO80211AWDLProtocol &api = fixture;
    int result;
    switch (which) {
    case OrchardSyncEnable:
        result = api.setAWDL_SYNC_ENABLED(static_cast<apple80211_awdl_sync_enabled *>(arg)); break;
    case OrchardSyncParams:
        result = api.setAWDL_SYNC_PARAMS(static_cast<apple80211_awdl_sync_params *>(arg)); break;
    case OrchardSyncState:
        result = api.setAWDL_SYNC_STATE(static_cast<apple80211_awdl_sync_state *>(arg)); break;
    case OrchardSyncPresence:
        result = api.setAWDL_PRESENCE_MODE(static_cast<apple80211_awdl_presence_mode *>(arg)); break;
    case OrchardSyncChannel:
        result = api.setAWDL_MASTER_CHANNEL(static_cast<apple80211_awdl_master_channel *>(arg)); break;
    case OrchardSyncSequence:
        result = api.setAWDL_SYNCHRONIZATION_CHANNEL_SEQUENCE(
            static_cast<apple80211_awdl_sync_channel_sequence *>(arg)); break;
    default: return 0;
    }
    *out = fixture.record;
    return result == 0;
}
#endif
