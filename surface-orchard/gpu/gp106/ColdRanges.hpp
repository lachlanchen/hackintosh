// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_COLD_JOB) || !defined(ORCHARD_COLD_COPY)
#error "Private to the combined cold-job build"
#endif
#include <stdint.h>
#include <stddef.h>

namespace orchard::pascal {
// CPU virtual ranges held through both workers. The mapper and direct
// physical-page checks remain mandatory; this tests a different alias.
class ColdRanges final {
    struct Span { uintptr_t start,end; };
    static constexpr unsigned count=13;
    Span range[count]{};
    unsigned used=0;
    bool disjoint(uintptr_t p,size_t n) const {
        if (!p || !n || p>UINTPTR_MAX-n || used>count) return false;
        for (unsigned i=0;i<used;++i)
            if (p<range[i].end && range[i].start<p+n) return false;
        return true;
    }
public:
    bool add(const volatile void *data,size_t n) {
        const auto p=reinterpret_cast<uintptr_t>(data);
        if (used>=count || !disjoint(p,n)) return false;
        range[used++]={p,p+n};
        return true;
    }
    template<class T> bool add(const T &value) { return add(&value,sizeof(value)); }
    bool full() const { return used==count; }
    bool separate(const volatile void *data,size_t n) const {
        return full() && disjoint(reinterpret_cast<uintptr_t>(data),n);
    }
};
}
