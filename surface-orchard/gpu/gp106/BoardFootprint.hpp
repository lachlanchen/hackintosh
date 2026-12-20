// SPDX-License-Identifier: MIT
#pragma once
#include "DevinitLayout.hpp"
#include "BootLimits.h"

namespace orchard::vbios::survey {
// Describe a twice-observed but untrusted image. Never modify the parsed
// layout or read a byte beyond a record to fill a partial word.
constexpr uint32_t version=1u<<28, hasPreos=1u<<25;
constexpr uint32_t alignment=1u<<12, split=1u<<14, entry=1u<<16;
constexpr uint32_t instructions=1u<<18, data=1u<<20;
constexpr uint32_t tables=1u<<22, destination=1u<<23, overlap=1u<<24;

inline bool paddedEnd(uint32_t start,uint32_t bytes,uint32_t &end) {
    constexpr auto limit=devinit::placement::addressLimit;
    if (!bytes || start>=limit || bytes>limit-start) return false;
    end=(start+bytes+3u)&~3u;
    return true;
}

inline uint32_t describe(const Application &a,bool pre,uint32_t &flags) {
    const unsigned i=pre ? 1 : 0;
    flags|=((a.data.bytes&3u)<<(4+2*i))|((a.code.bytes&3u)<<(8+2*i));
    if (a.imem&255u) flags|=alignment<<i;
    if (a.boot.bytes&255u) flags|=split<<i;
    if (a.entry<a.imem || a.entry-a.imem>=a.boot.bytes) flags|=entry<<i;
    if (a.dmem&3u) flags|=destination;
    uint32_t boot=0,code=0,bytes=0;
    if (!paddedEnd(a.imem,a.boot.bytes,boot) || !paddedEnd(boot,a.code.bytes,code))
        flags|=instructions<<i;
    if (!paddedEnd(a.dmem,a.data.bytes,bytes)) flags|=data<<i;
    return bytes;
}

inline TrailerSizing measure(const Layout &layout,uint16_t product) {
    TrailerSizing result{};
    result.product=product;
    const bool pre=layout.preos.code.bytes!=0;
    auto &flags=result.shape;
    flags=version|(pre ? hasPreos : 0u)|(layout.tables.bytes&3u)|((layout.scripts.bytes&3u)<<2);
    const uint32_t initEnd=describe(layout.devinit,false,flags);
    if (pre) describe(layout.preos,true,flags);
    if ((layout.tableBase|layout.scriptBase)&3u) flags|=destination;
    uint32_t t=0,s=0;
    if (!paddedEnd(layout.tableBase,layout.tables.bytes,t) ||
        !paddedEnd(layout.scriptBase,layout.scripts.bytes,s)) flags|=tables;
    else if (initEnd>layout.tableBase || initEnd>layout.scriptBase ||
             (layout.tableBase<s && layout.scriptBase<t)) flags|=overlap;
    // Only data tails may be rounded. The executable path retains the
    // original strict word-alignment policy, including for instructions.
    if (flags&~(version|hasPreos|255u)) return result;
    auto bounds=layout;
    auto word=[](Extent &e) { e.bytes=(e.bytes+3u)&~3u; };
    word(bounds.tables);
    word(bounds.scripts);
    word(bounds.devinit.data);
    if (pre) word(bounds.preos.data);
    auto blocks=[&](bool both) {
        const auto b=devinit::placement::minimum(bounds,both);
        return (b.imem<<16)|b.dmem;
    };
    const uint32_t init=blocks(false),combined=pre ? blocks(true) : 0u;
    if (orchard_boot_blocks(init,combined,pre)) {
        result.init=init;
        result.combined=combined;
    }
    return result;
}
}
