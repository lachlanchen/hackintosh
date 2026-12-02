#pragma once
#include <stdint.h>
#include <stddef.h>

namespace orchard_battery {
constexpr uint8_t battery=2, primary=1, sta=1, bix=2, bst=3;
constexpr uint32_t unknown=0xffffffffu;
// The hub allocates IDs before entering its workloop; concurrent clients share these counters.
inline uint16_t nextID(uint16_t &last,uint16_t min,uint16_t max) {
    uint16_t old=__atomic_load_n(&last,__ATOMIC_RELAXED);
    for (;;) {
        uint16_t next=uint16_t(old+1), stored=next==max ? uint16_t(min-1) : next;
        if (__atomic_compare_exchange_n(&last,&old,stored,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED)) return next;
    }
}
struct Query { uint8_t pack, cmd; };
constexpr Query sequence[]={{1,sta},{1,bix},{1,bst},{2,sta},{2,bix},{2,bst},{1,sta},{2,sta}};
struct Pack {
    bool present;
    uint32_t unit, design, full, designMV, cycles, flags, rate, now, presentMV;
};
enum class Result { ignored, next, done, invalid };
inline uint32_t le32(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
}
struct Capture {
    Pack packs[2]{};
    unsigned pos=0;
    uint16_t pending=0;
    bool active=false;
    void begin() { *this=Capture{}; active=true; }
    void cancel() { active=false; pending=0; }
    Query query() const { return sequence[pos]; } // only while active
    Result reject() { cancel(); return Result::invalid; }
    Result receive(uint16_t id,uint8_t type,uint8_t category,uint8_t dst,uint8_t src,
                   uint8_t iid,uint8_t cmd,const uint8_t *data,size_t len) {
        if (!active || !pending || id!=pending) return Result::ignored;
        const Query q=query();
        if (type!=0x80 || category!=battery || dst!=0 || src!=primary || iid!=q.pack || cmd!=q.cmd ||
            !data || len!=(cmd==sta ? 4u : cmd==bix ? 119u : 16u)) return reject();
        Pack &p=packs[iid-1];
        if (cmd==sta) {
            uint32_t value=le32(data);
            if (value!=0 && value!=0x0f && value!=0x1f) return reject();
            bool present=value==0x1f;
            if (pos>=6 && present!=p.present) return reject();
            p.present=present;
            if (!present && pos<6) pos+=2;
        } else if (cmd==bix) {
            p.unit=le32(data+1); p.design=le32(data+5); p.full=le32(data+9);
            p.designMV=le32(data+17); p.cycles=le32(data+29);
            if (data[0]!=0 || p.unit>1 || !p.full || !p.design ||
                p.full>250000 || p.design>250000 ||
                (p.unit==1 && (p.designMV<1000 || p.designMV>30000))) return reject();
        } else {
            p.flags=le32(data); p.rate=le32(data+4);
            p.now=le32(data+8); p.presentMV=le32(data+12);
            if ((p.flags & ~7u) || (p.flags & 3)==3 || p.now>p.full) return reject();
        }
        pending=0;
        if (++pos==sizeof(sequence)/sizeof(*sequence)) { cancel(); return Result::done; }
        return Result::next;
    }
};
}
