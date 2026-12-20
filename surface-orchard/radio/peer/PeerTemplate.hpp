// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifndef ORCHARD_PEER_CORE
#error "No template handling in the normal station"
#endif
#include "PeerPayload.hpp"

// The setter only consumes a descriptor created inside its own slot.
// Both legacy caller addresses can be rejected without reading either.
template<class Format> class OrchardPeerMessage final {
public:
    using Payload=typename Format::Payload;
    using Request=typename Format::Request;
    class Ticket final {
        friend class OrchardPeerMessage;
        const OrchardPeerMessage *source=nullptr;
        uint64_t serial=0,station=0,port=0,started=0;
    public:
        Ticket()=default;
        Ticket(const Ticket &)=delete;
        Ticket &operator=(const Ticket &)=delete;
    };

    static bool valid(const Payload &p) { return Format::valid(p); }
    OrchardPeerMessage()=default;
    OrchardPeerMessage(const OrchardPeerMessage &)=delete;
    OrchardPeerMessage &operator=(const OrchardPeerMessage &)=delete;
private:
    friend class OrchardPeerOwner;
    friend class OrchardPeerInterface;
    using Envelope=typename Format::Envelope;
    enum class Stage { empty, offered, checking, consumed, ready };
    Stage stage=Stage::empty;
    uint64_t serial=0;
    Payload saved{};
    Envelope header{};

    void clear() {
        stage=Stage::empty;
        header={};
        saved={};
    }
    bool intact() const {
        auto expected=Format::wrap(saved);
        return !__builtin_memcmp(&header,&expected,sizeof(header)) && valid(saved);
    }
    bool owns(const Ticket &t,uint64_t station,uint64_t port) const {
        return stage==Stage::ready && t.source==this && t.serial==serial &&
            t.station==station && t.port==port;
    }
    static bool fresh(const Ticket &t,uint64_t now) {
        return now>=t.started && now-t.started<100000000;
    }
    Request *offer(Ticket &t,const Payload &p,uint64_t station,uint64_t port,uint64_t now) {
        if (t.source) return nullptr;
        clear();
        if (!station || !port || !now || serial==UINT64_MAX || !valid(p)) return nullptr;
        t.source=this;
        t.serial=++serial;
        t.station=station;
        t.port=port;
        t.started=now;
        Format::metadata(saved,p);
        saved.length=p.length;
        __builtin_memcpy(saved.bytes,p.bytes,p.length);
        header=Format::wrap(saved);
        stage=Stage::offered;
        return reinterpret_cast<Request *>(&header);
    }
    template<class Allowed>
    bool consume(const void *candidate,Allowed allowed) {
        if (stage==Stage::offered && candidate==&header && intact()) {
            stage=Stage::checking;
            if (allowed() && stage==Stage::checking && intact()) {
                stage=Stage::consumed;
                return true;
            }
        }
        clear();
        return false;
    }
    bool publish(const Payload &original) {
        if (stage!=Stage::consumed || !intact() || !Format::same(original,saved) ||
            original.length!=saved.length ||
            __builtin_memcmp(original.bytes,saved.bytes,saved.length)) {
            clear();
            return false;
        }
        header={};
        stage=Stage::ready;
        return true;
    }
};

using OrchardPeerTemplate=OrchardPeerMessage<OrchardSyncFormat>;
using OrchardPeerIndication=OrchardPeerMessage<OrchardIndicationFormat>;
