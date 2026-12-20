// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifndef ORCHARD_PEER_CORE
#error "No peer message handling in the normal station"
#endif
#include <stdint.h>
struct apple80211_awdl_sync_frame_template;
struct apple80211_awdl_oob_request;

// These fields are local opaque values, not trusted descriptions of a
// service or of a remote device. Timing is supplied separately.
template<class Payload> static bool orchardTemplateFields(const Payload &p,bool indication) {
    if (!p.length || p.length>sizeof(p.bytes)) return false;
    unsigned seen=0;
    for (unsigned i=0;i<p.length;) {
        if (p.length-i<3) return false;
        const unsigned tag=p.bytes[i];
        const unsigned n=p.bytes[i+1] | (unsigned(p.bytes[i+2])<<8);
        i+=3;
        if (n>p.length-i) return false;
        switch (tag) {
        case 2: case 16: case 22: // Service response, ARPA or bloom filter
            if (!indication || !n) return false;
            break;
        case 6:  if (n<5) return false; break;    // Service parameters
        case 12: if (n<2) return false; break;    // Data path flags
        case 21: if (n!=2) return false; break;   // Version
        case 24: if (n!=40) return false; break;  // Election v2
        default: return false;
        }
        if (tag!=2 && (seen & (1u<<tag))) return false;
        seen|=1u<<tag;
        i+=n;
    }
    return true;
}

struct OrchardSyncFormat {
    using Request=apple80211_awdl_sync_frame_template;
    struct Payload { uint32_t length; uint8_t bytes[512]; };
    struct Envelope {
        uint32_t version,length;
        const uint8_t *payload;
    };
    static_assert(sizeof(Envelope)==16 && __builtin_offsetof(Envelope,length)==4 &&
                  __builtin_offsetof(Envelope,payload)==8);
    static bool valid(const Payload &p) { return orchardTemplateFields(p,false); }
    static Envelope wrap(const Payload &p) { return {0,p.length,p.bytes}; }
    static bool same(const Payload &,const Payload &) { return true; }
    static void metadata(Payload &,const Payload &) {}
};

struct OrchardIndicationFormat {
    using Request=apple80211_awdl_oob_request;
    enum : uint32_t { immediate=149, scheduled=225 };
    // A normalized broadcast MI only. The six context bytes at +22
    // are not proof of origin, a channel or permission to transmit.
    struct Payload {
        uint32_t command,offsetUs,bitmap;
        uint8_t destination[6],context[6];
        uint32_t length;
        uint8_t bytes[1200];
    };
    struct Envelope {
        uint32_t version;
        uint8_t destination[6],zero[2];
        uint32_t offsetUs,bitmap;
        uint16_t profile;
        uint8_t context[6],reserved[12];
        uint16_t length;
        uint8_t padding[6];
        const uint8_t *payload;
    };
    static_assert(sizeof(Envelope)==56 && __builtin_offsetof(Envelope,destination)==4 &&
                  __builtin_offsetof(Envelope,offsetUs)==12 && __builtin_offsetof(Envelope,bitmap)==16 &&
                  __builtin_offsetof(Envelope,profile)==20 && __builtin_offsetof(Envelope,context)==22 &&
                  __builtin_offsetof(Envelope,length)==40 && __builtin_offsetof(Envelope,payload)==48);
    static bool valid(const Payload &p) {
        const uint8_t broadcast[6]={255,255,255,255,255,255},empty[6]={};
        if (__builtin_memcmp(p.destination,broadcast,6) || (p.context[0]&1) ||
            !__builtin_memcmp(p.context,empty,6)) return false;
        if (p.command==immediate) {
            if (p.offsetUs || p.bitmap) return false;
        } else if (p.command!=scheduled || p.offsetUs>=16*1024 || !p.bitmap) return false;
        return orchardTemplateFields(p,true);
    }
    static bool belongs(const Payload &p,const uint8_t local[6]) {
        const uint8_t cluster[6]={0,0x25,0,0xff,0x94,0x73};
        return !__builtin_memcmp(p.context,local,6) || !__builtin_memcmp(p.context,cluster,6);
    }
    static Envelope wrap(const Payload &p) {
        Envelope e{};
        __builtin_memcpy(e.destination,p.destination,6);
        e.offsetUs=p.offsetUs;
        e.bitmap=p.bitmap;
        e.profile=6;
        __builtin_memcpy(e.context,p.context,6);
        e.length=uint16_t(p.length);
        e.payload=p.bytes;
        return e;
    }
    static bool same(const Payload &a,const Payload &b) {
        return !__builtin_memcmp(&a,&b,__builtin_offsetof(Payload,length));
    }
    static void metadata(Payload &out,const Payload &p) {
        __builtin_memcpy(&out,&p,__builtin_offsetof(Payload,length));
    }
};
