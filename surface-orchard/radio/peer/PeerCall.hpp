// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"
#include "PeerRequest.h"

// One per controller. Only the dispatcher can open a span, on the
// serialized Wi-Fi gate and *after* verifying an owned kernel buffer.
// A typed method cannot infer this authority from its argument.
class OrchardPeerCall final {
public:
    enum class Use { reply, offer, confirm };
    OrchardPeerCall()=default;
    OrchardPeerCall(const OrchardPeerCall &)=delete;
    OrchardPeerCall &operator=(const OrchardPeerCall &)=delete;

    class Scope final {
        OrchardPeerCall *owner=nullptr;
    public:
        Scope(OrchardPeerCall &call,const void *controller,const orchard_peer_registration &link,
              Use use,orchard_sync_key key,const void *data,unsigned n,uint64_t ticket=0) {
            const auto p=reinterpret_cast<uintptr_t>(data);
            const auto base=reinterpret_cast<uintptr_t>(&call);
            if (call.open || call.serial==UINT64_MAX || !controller || !orchard_registration_valid(&link) ||
                !p || !n || n!=orchard_sync_size(key) || p>UINTPTR_MAX-n ||
                (p<base+sizeof(call) && base<p+n) || (use==Use::confirm)!=bool(ticket) ||
                (use!=Use::reply && use!=Use::offer && use!=Use::confirm)) return;
            call.open=true;
            call.issued=false;
            call.spent=false;
            call.grant={controller,link,use,key,data,n,ticket};
            ++call.serial;
            call.live=true;
            owner=&call;
        }
        Scope(const Scope &)=delete;
        Scope &operator=(const Scope &)=delete;
        explicit operator bool() const { return owner!=nullptr; }
        bool consumed() const { return owner && owner->spent; }
        ~Scope() {
            if (!owner) return;
            owner->cancel();
            owner->open=false;
        }
    };

    class Receipt final {
        friend class OrchardPeerCall;
        OrchardPeerCall *owner=nullptr;
        uint64_t serial=0;
    public:
        Receipt()=default;
        Receipt(const Receipt &)=delete;
        Receipt &operator=(const Receipt &)=delete;
        bool current() const { return owner && owner->live && owner->serial==serial; }
        uint64_t ticket() const { return current() ? owner->grant.ticket : 0; }
        // This is the last operation before returning a result. No callbacks.
        bool consume() const {
            if (!current()) return false;
            owner->cancel();
            owner->spent=true;
            return true;
        }
    };

    bool match(const void *controller,const orchard_peer_registration &link,Use use,
               orchard_sync_key key,const void *data,unsigned n,Receipt &r) {
        if (!live || (issued ? (r.owner!=this || !r.current()) : r.owner!=nullptr) ||
            grant.controller!=controller || grant.use!=use || grant.key!=key ||
            grant.data!=data || grant.size!=n || grant.link.sampled_ns!=link.sampled_ns ||
            !orchard_registration_same(&grant.link,&link)) return false;
        issued=true;
        r.owner=this;
        r.serial=serial;
        return true;
    }
    void cancel() { live=false; spent=false; grant={}; }
#ifdef ORCHARD_PEER_FOLLOW
    bool reserved() const { return open; }
#endif
private:
    struct {
        const void *controller;
        orchard_peer_registration link;
        Use use;
        orchard_sync_key key;
        const void *data;
        unsigned size;
        uint64_t ticket;
    } grant{};
    uint64_t serial=0;
    bool open=false,live=false,issued=false,spent=false;
};
