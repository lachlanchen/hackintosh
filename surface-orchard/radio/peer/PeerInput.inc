// SPDX-License-Identifier: GPL-2.0-only
#include "PeerSizes.h"
// Called synchronously on the main MLAN worker. Neither guard waits for
// the Wi-Fi gate. A concurrent stop latches closing and must retry its drain.
bool OrchardPeerOwner::input(MarvellW8897MlanHost::Context *ctx,const orchard_peer_registration &r,
                             const uint8_t *data,unsigned count,int (*check)(void *),void *arg) {
    Guard owner(busy);
    if (!owner || stopping() || stage!=Stage::checking || !claimed || !network || !host || host!=ctx ||
        !card || !port || !peer || !data || !check || !arg || count<OrchardOutMin || count>OrchardInMax ||
        data[12]!=0x86 || data[13]!=0xdd || !orchard_registration_same(&initial,&r) ||
        initial.sampled_ns!=r.sampled_ns) return false;
#ifdef ORCHARD_PEER_REPLY
    OrchardPeerPort::Delivery delivery(*port);
    if (!delivery) return false;
#endif
    OrchardPeerPort::Turn borrow(*port);
    if (!borrow || !__atomic_load_n(&port->accepted,__ATOMIC_ACQUIRE) || !port->published())
        return false;
    const auto fn=port->getIfnet();
    auto subscribed=[&]() { return !(data[0]&1) || port->groupsCurrent(); };
    auto ready=[&]() {
        return !stopping() && port->peer==peer && port->online(fn) && subscribed() &&
            check(arg) && port->online(fn) && subscribed() && !stopping();
    };
    if (!ready()) return false;
    mbuf_t packet=card->allocatePacket(count);
    if (!packet) return false;
    if (mbuf_copyback(packet,0,count,data,MBUF_DONTWAIT) || !ready()) {
        card->freePacket(packet);
        return false;
    }
#ifdef ORCHARD_PEER_REPLY
    // A response can arrive before inputPacket returns. Delivery pins
    // the port across that call, but does not block a fresh output turn.
    if (!borrow.handoffInput(delivery)) {
        card->freePacket(packet);
        return false;
    }
#endif
    // With options=0 this submits immediately. The interface consumes the
    // mbuf even if it reports zero packets; there is no retry or fallback.
    return port->inputPacket(packet,count,0)==1;
}
