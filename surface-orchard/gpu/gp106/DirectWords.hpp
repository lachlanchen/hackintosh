// SPDX-License-Identifier: MIT
#pragma once
#if !defined(ORCHARD_GP106_NESTED) && (defined(KERNEL) || (!defined(ORCHARD_HOST_PREOS) && !defined(ORCHARD_NVDRIVER_REFERENCE)))
#error "Host-only GP106 direct-word comparison"
#endif
#include "DevinitLayout.hpp"

namespace orchard::vbios::devinit {
// For an already parsed, checksummed primary. The caller must separately
// check ownership of the trailing bytes. Account for both spans before
// the first callback; the last *source* word need not be naturally aligned.
template<class Consume>
bool directWords(firmware::Bytes input,const Layout &layout,uint32_t capacity,Consume consume) {
    const auto &img=layout.primary;
    if (img.offset || !img.bytes || (img.bytes&511) || img.bytes>maxBytes ||
        !input.has(0,img.bytes) || !capacity || capacity>placement::addressLimit ||
        (capacity&(placement::block-1))) return false;
    struct Span { Extent source; uint32_t base; };
    const Span spans[]={{layout.tables,layout.tableBase},{layout.scripts,layout.scriptBase}};
    uint32_t ends[2]{};
    for (unsigned i=0;i<2;++i) {
        const auto &s=spans[i];
        if (!s.source.offset || s.source.offset>=img.bytes ||
            !s.source.bytes || s.source.bytes>img.bytes-s.source.offset ||
            (s.base&3u) || s.base>=capacity || s.source.bytes>capacity-s.base)
            return false;
        ends[i]=(s.source.bytes+3u)&~3u;
        if (ends[i]>img.bytes-s.source.offset || ends[i]>capacity-s.base) return false;
    }
    const auto &a=layout.devinit;
    if (a.dmem || !a.data.bytes || a.data.bytes>spans[0].base ||
        spans[0].base+ends[0]>spans[1].base ||
        (spans[0].source.offset<spans[1].source.offset+ends[1] &&
         spans[1].source.offset<spans[0].source.offset+ends[0])) return false;
    for (unsigned i=0;i<2;++i) {
        const auto &s=spans[i];
        for (uint32_t j=0;j<ends[i];j+=4) {
            const auto *p=input.p+s.source.offset+j;
            const uint32_t word=uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;
            if (!consume(s.base+j,word)) return false;
        }
    }
    return true;
}
}
