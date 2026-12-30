// SPDX-License-Identifier: GPL-2.0-only
#include "PeerHome.h"
// Included in the isolated controller only. Sequoia 24G720 uses an
// IO80211Buffer here, not the mbuf overload or the station data path.
#ifdef KERNEL
class IO80211Buffer : public OSObject {
public:
    void *getBytesNoCopy();
    size_t getCapacity() const;
    size_t getLength() const;
    void setLength(size_t);
    void returnBuffer();
};
class IO80211BufferPool : public OSObject {
public:
    virtual IO80211Buffer *getBuffer();
};
extern "C" IO80211BufferPool *orchardManagementPool(IO80211Controller *)
    __asm__("__ZN17IO80211Controller16getMgmtFramePoolEv");
extern "C" void orchardManagementInput(IO80211VirtualInterface *,IO80211Buffer *,
    unsigned,void *,unsigned long)
    __asm__("__ZN23IO80211VirtualInterface11bpfTapInputEP13IO80211BufferjPvm");
static_assert(APPLE80211_C_FLAG_20MHZ==2 && APPLE80211_C_FLAG_2GHZ==8 && APPLE80211_C_FLAG_5GHZ==16);
#endif

namespace {
struct OrchardActionInfo {
    uint8_t sender[6],pad[6];
    uint32_t version,channel,flags;
    uint8_t reserved[16];
    uint32_t rate;
    int32_t signal;
    uint8_t stationUsBE[4];
    uint8_t tail[20];
};
static_assert(sizeof(OrchardActionInfo)==72 && __builtin_offsetof(OrchardActionInfo,version)==12 &&
              __builtin_offsetof(OrchardActionInfo,flags)==20 &&
              __builtin_offsetof(OrchardActionInfo,rate)==40 &&
              __builtin_offsetof(OrchardActionInfo,signal)==44 &&
              __builtin_offsetof(OrchardActionInfo,stationUsBE)==48);
}

// These are internal gate operations, not Apple virtual-interface setters.
// The caller pins the owner and the source of the two cross-timestamps.
bool OrchardPeerOwner::observe(const orchard_observation &request,bool bracketed,
                               const orchard_local_schedule *clock) {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    return guard && !pending && canDispatch() && matches(ports) &&
        request.station==ports.station && request.peer==ports.peer &&
        MarvellW8897MlanHost::queueObservation(host,initial,request,bracketed,clock);
}

bool OrchardPeerOwner::windowEnd(const orchard_local_schedule &clock) {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    return guard && !pending && canDispatch() && matches(ports) &&
        clock.station==ports.station && clock.peer==ports.peer &&
        MarvellW8897MlanHost::queueWindowEnd(host,initial,clock);
}

bool OrchardPeerOwner::confirm(const orchard_confirmation &proof) {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    return guard && !pending && canDispatch() && matches(ports) &&
        proof.station==ports.station && proof.peer==ports.peer &&
        MarvellW8897MlanHost::queueConfirmation(host,initial,proof);
}

bool OrchardPeerOwner::receipts(const orchard_station_receipts &proof) {
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    return guard && !pending && canDispatch() && matches(ports) &&
        proof.station==ports.station && proof.peer==ports.peer &&
        MarvellW8897MlanHost::queueReceipts(host,initial,proof);
}

bool OrchardPeerOwner::management() {
    namespace Host=MarvellW8897MlanHost;
    Guard guard(busy);
    orchard::wifi::PeerPortReport ports{};
    if (!guard || pending || !canDispatch() || !matches(ports)) return false;
    const auto *frame=Host::beginManagement(host,initial);
    if (!frame) return false;
    struct Finish {
        Host::Context *ctx;
        void release() { Host::endManagement(ctx); ctx=nullptr; }
        ~Finish() { if (ctx) release(); }
    } finish{host};
    orchard_management_stamp stamp{};
    auto current=[&] {
        return canDispatch() && matches(ports) && Host::checkManagement(host,initial,stamp) && !stopping();
    };
    if (!current() || frame->dbm>=0 || frame->dbm<-127 ||
        !orchard_home_primary(initial.channel)) return false;
    OrchardActionInfo info{};
    __builtin_memcpy(info.sender,frame->bytes+10,sizeof(info.sender));
    info.version=1;
    info.channel=initial.channel;
    info.flags=info.channel==6 ? 8 : 16;
    // Rate indices 5..12 with zero rate_info identify legacy OFDM on
    // the 5 GHz primary, not the width of the associated access point.
    // The Marvell index is not Apple's RX rate. Leave that field zero.
    if (info.channel!=6 && stamp.rate>=5 && stamp.rate<=12) info.flags|=2;
    info.signal=frame->dbm;
    orchard_management_time_be(info.stationUsBE,&stamp);
    auto *pool=orchardManagementPool(card);
    if (!pool || !current()) return false;
    auto *buffer=pool->getBuffer();
    if (!buffer) return false;
    const size_t n=frame->length;
    void *bytes=buffer->getBytesNoCopy();
    if (!bytes || buffer->getCapacity()<n || !current()) {
        buffer->returnBuffer();
        return false;
    }
    __builtin_memcpy(bytes,frame->bytes,n);
    buffer->setLength(n);
    if (buffer->getLength()!=n || !current()) {
        buffer->returnBuffer();
        return false;
    }
    // Entry transfers the lease even if the peer manager then drops it.
    // No retry, post-submit access, success inference or fallback to en*.
#ifdef ORCHARD_PEER_FOLLOW
    if (Host::invitePeer(host,initial,ports.station,ports.peer,peer->invited)) delivering=current_thread();
#endif
    orchardManagementInput(peer,buffer,12,&info,sizeof(info));
#ifdef ORCHARD_PEER_FOLLOW
    delivering=nullptr;
#endif
    if (!current()) return false;
    finish.release();
    return Host::armPeerClock(host,initial);
}
