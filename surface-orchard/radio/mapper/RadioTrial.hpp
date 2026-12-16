// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::radio {
// The 8897 bootstrap uses at most ten padded 256-byte blocks. Bound the
// entire mapping, including the unused tail of a short firmware fragment.
constexpr uint32_t blockBytes=256, stagingBytes=10*blockBytes, pageBytes=4096;

struct Binding {
    uint64_t endpoint,mapper,generation;
    uintptr_t system,selected;
    uint16_t command;
#ifdef ORCHARD_DOMAIN_LEASE
    const void *retained=nullptr;
#endif
    bool valid() const {
        return endpoint &&
#ifdef ORCHARD_DOMAIN_LEASE
               retained && reinterpret_cast<uintptr_t>(retained)==selected &&
#else
               mapper &&
#endif
               endpoint!=mapper && generation &&
               selected && system && selected!=system && !((selected|system)&7u) && !(command&~0x402u);
    }
    bool same(Binding b) const {
        return valid() && endpoint==b.endpoint && mapper==b.mapper && generation==b.generation &&
               system==b.system && selected==b.selected && command==b.command;
    }
};

struct Segment {
    uint64_t address,bytes,next;
    uint32_t count;
    bool valid(uint32_t length) const {
        return length && count==1 && next==length && bytes==length && address &&
               !(address%blockBytes) && address<=UINT32_MAX &&
               bytes-1<=UINT32_MAX-address;
    }
};

enum class Result { refused, allocation, preparation, address, synchronization,
                    changed, release, passed, busy, open, close, mapper };

class OneShot {
    uint32_t taken=0;
public:
    bool take() {
        uint32_t available=0;
        return __atomic_compare_exchange_n(&taken,&available,1,false,
                                           __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
};

// No card-facing address is published. Check every padded size using
// non-firmware data and a zero tail, and drain the mapping on every exit.
// This proves a host-side prerequisite only, not a radio DMA completion.
template<class Owner> Result exercise(Owner &io) {
    const Binding origin=io.binding();
    if (!origin.valid()) return Result::refused;
    auto test=[&]() -> Result {
        auto *data=io.allocate();
        if (!data) return Result::allocation;
        __builtin_memset(data,0,stagingBytes);
        if (!origin.same(io.binding())) return Result::changed;
        if (!io.prepare()) return Result::preparation;
        const Segment first=io.range();
        if (!first.valid(stagingBytes)) return Result::address;
        for (uint32_t bytes=stagingBytes;bytes;bytes-=blockBytes) {
            if (!origin.same(io.binding())) return Result::changed;
            for (uint32_t i=0;i<stagingBytes;++i)
                data[i]=i<bytes ? uint8_t((i*17u)^(bytes/blockBytes)) : 0;
            if (!io.outbound()) return Result::synchronization;
            const Segment next=io.range();
            if (!next.valid(stagingBytes) || first.address!=next.address ||
                !origin.same(io.binding())) return Result::changed;
            for (uint32_t i=0;i<stagingBytes;++i)
                if (data[i]!=(i<bytes ? uint8_t((i*17u)^(bytes/blockBytes)) : 0))
                    return Result::changed;
        }
        return Result::passed;
    };
    const Result result=test();
    if (!io.release()) return Result::release;
    if (!origin.same(io.binding())) return Result::changed;
    return result;
}
}
