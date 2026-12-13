// SPDX-License-Identifier: MIT
#include "GrProgram.hpp"
#include "GrTable.hpp"

namespace orchard::pascal::gr::program {
namespace {
using ::orchard::gr::Kind;
using ::orchard::gr::Entry;

bool separate(Bytes b, size_t n, const Plan &plan) {
    const auto x = reinterpret_cast<uintptr_t>(b.p), y = reinterpret_cast<uintptr_t>(&plan);
    if (!x || b.size!=n || n>UINTPTR_MAX-x) return false;
    return x<y ? n<=y-x : sizeof(plan)<=x-y;
}

bool inputs(const Tables &t, const Plan &plan) {
    return separate({reinterpret_cast<const uint8_t *>(&t),sizeof(t)},sizeof(t),plan) &&
           separate(t.noncontext,312*8,plan) && separate(t.context,518*12,plan) &&
           separate(t.bundle,960*8,plan) && separate(t.methods,1536*8,plan);
}

// Each sink consumes a bounded sequence, never a live register operation.
template<class Sink>
bool sequence(const Tables &t, Sink sink) {
    size_t n=0;
    auto emit=[&](Phase phase, Action op, uint32_t offset, uint32_t value) {
        return n<steps && sink(n++,Step{phase,op,offset,value});
    };
    auto direct=[&](Phase phase, Kind kind, Bytes table, size_t rows) {
        for (size_t i=0; i<rows; ++i) {
            Entry e{};
            if (!decode(kind,table.p,table.size,i,e) || e.index ||
                e.address<0x400000 || e.address>=0x420000 ||
                !emit(phase,Action::store,e.address,e.value)) return false;
        }
        return true;
    };
    if (!direct(Phase::engine,Kind::noncontext,t.noncontext,312) ||
        !direct(Phase::bound,Kind::context,t.context,518)) return false;

    constexpr auto bundle=Phase::bundle;
    if (!emit(bundle,Action::store,0x400208,0x80000000)) return false;
    unsigned idle=0;
    uint32_t latch=0;
    for (size_t i=0; i<960; ++i) {
        Entry e{};
        if (!decode(Kind::bundle,t.bundle.p,t.bundle.size,i,e) || e.address>0x1ffff) return false;
        if ((!i || e.value!=latch) && !emit(bundle,Action::store,0x400204,e.value)) return false;
        latch=e.value;
        if (!emit(bundle,Action::store,0x400200,e.address)) return false;
        if ((e.address&0xffff)==0xe100) {
            ++idle;
            if (!emit(bundle,Action::idle,0,0)) return false;
        }
        if (!emit(bundle,Action::waitClear,0x400700,4)) return false;
    }
    if (idle!=4 || !emit(bundle,Action::store,0x400208,0) || n!=veidBegin) return false;
    // GP104's second pack is empty. The enclosing pair still executes.
    if (!emit(Phase::emptyVeid,Action::store,0x400208,0x80000000) ||
        !emit(Phase::emptyVeid,Action::store,0x400208,0)) return false;

    for (size_t i=0; i<1536; ++i) {
        const unsigned cls=i<1511 ? 0xc197 : i<1528 ? 0x902d : 0xc1c0;
        Entry e{};
        if (!decode(Kind::method,t.methods.p,t.methods.size,i,e) ||
            e.objectClass!=cls || e.address>=0x20000) return false;
        // The method data latch is shared across class boundaries.
        if ((!i || e.value!=latch) && !emit(Phase::methods,Action::store,0x40448c,e.value)) return false;
        latch=e.value;
        const uint32_t ctrl=0x80000000u | (e.address<<14) | cls;
        if (!emit(Phase::methods,Action::store,0x404488,ctrl)) return false;
    }
    return n==steps;
}
}

bool encode(const Tables &t, Plan &out) {
    // Invalid input never leaves a partial plan in the caller's buffer.
    if (!inputs(t,out) || !sequence(t,[](size_t,Step){ return true; })) return false;
    return sequence(t,[&](size_t i,Step s){ out.events[i]=s; return true; });
}

bool matches(const Tables &t, const Plan &observed) {
    return inputs(t,observed) && sequence(t,[&](size_t i,Step expected) {
        const auto &s=observed.events[i];
        return s.phase==expected.phase && s.action==expected.action &&
               s.offset==expected.offset && s.value==expected.value;
    });
}
}
