// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifndef ORCHARD_PEER_FIXTURE
#error "No template handling in the normal station"
#endif
#include <stdint.h>
struct apple80211_awdl_sync_frame_template;

// Request 151 is indirect, not an orchard_sync_request. The serialized
// owner supplies a bounded value. Never follow either caller-supplied
// address, including one that happens to look like a kernel pointer.
class OrchardPeerTemplate final {
public:
    struct Payload { uint32_t length; uint8_t bytes[512]; };
    class Ticket final {
        friend class OrchardPeerTemplate;
        const OrchardPeerTemplate *source=nullptr;
        uint64_t serial=0,station=0,port=0,started=0;
    public:
        Ticket()=default;
        Ticket(const Ticket &)=delete;
        Ticket &operator=(const Ticket &)=delete;
    };

    // Only structural bounds. No header, channel sequence, synchronization
    // parameters or unknown types. No inference about service availability.
    static bool valid(const Payload &p) {
        if (!p.length || p.length>sizeof(p.bytes)) return false;
        unsigned seen=0;
        for (unsigned i=0;i<p.length;) {
            if (p.length-i<3) return false;
            const unsigned tag=p.bytes[i];
            const unsigned n=p.bytes[i+1] | (unsigned(p.bytes[i+2])<<8);
            i+=3;
            if (n>p.length-i) return false;
            switch (tag) {
            case 6:  if (n<5) return false; break;    // Service parameters
            case 12: if (n<2) return false; break;    // Data path flags
            case 21: if (n!=2) return false; break;   // Version
            case 24: if (n!=40) return false; break;  // Election v2
            default: return false;
            }
            if (seen & (1u<<tag)) return false;
            seen|=1u<<tag;
            i+=n;
        }
        return true;
    }
    OrchardPeerTemplate()=default;
    OrchardPeerTemplate(const OrchardPeerTemplate &)=delete;
    OrchardPeerTemplate &operator=(const OrchardPeerTemplate &)=delete;
private:
    friend class OrchardPeerOwner;
    friend class OrchardPeerInterface;
    struct Envelope {
        uint32_t version,length;
        const uint8_t *payload;
    };
    static_assert(sizeof(Envelope)==16 && __builtin_offsetof(Envelope,length)==4 &&
                  __builtin_offsetof(Envelope,payload)==8);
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
        return !header.version && header.payload==saved.bytes && header.length==saved.length &&
            valid(saved);
    }
    bool owns(const Ticket &t,uint64_t station,uint64_t port) const {
        return stage==Stage::ready && t.source==this && t.serial==serial &&
            t.station==station && t.port==port;
    }
    static bool fresh(const Ticket &t,uint64_t now) {
        return now>=t.started && now-t.started<100000000;
    }
    apple80211_awdl_sync_frame_template *offer(Ticket &t,const Payload &p,
                                              uint64_t station,uint64_t port,uint64_t now) {
        if (t.source) return nullptr;
        clear();
        if (!station || !port || !now || serial==UINT64_MAX || !valid(p)) return nullptr;
        t.source=this;
        t.serial=++serial;
        t.station=station;
        t.port=port;
        t.started=now;
        saved.length=p.length;
        __builtin_memcpy(saved.bytes,p.bytes,p.length);
        header={0,saved.length,saved.bytes};
        stage=Stage::offered;
        return reinterpret_cast<apple80211_awdl_sync_frame_template *>(&header);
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
        if (stage!=Stage::consumed || !intact() || original.length!=saved.length ||
            __builtin_memcmp(original.bytes,saved.bytes,saved.length)) {
            clear();
            return false;
        }
        header={};
        stage=Stage::ready;
        return true;
    }
};
