#pragma once
#include "StepLaunch.hpp"

namespace orchard::pascal::vm {
// Private GPU VAs of a fresh Pascal v2 address space, not PCI/bus addresses.
constexpr Arena arena{0x6300000000ull, 0x633dc03000ull, bytes};
constexpr unsigned dataPages = bytes/page, root = dataPages, pd2 = root+1,
                   pd1 = pd2+1, pd0 = pd1+1, small = pd0+1, pages = small+1;
constexpr unsigned extent = pages*page, dmaBits = 47;
static_assert(dataPages == 8 && (arena.gpuBase>>21) == ((arena.gpuBase+bytes-1)>>21),
              "single 4 KiB leaf table");
using DmaPages = uint64_t[pages];

// Check the known inputs and outstanding releases after the first inbound sync.
inline bool initialSamples(const uint8_t *image, size_t size) {
    if (!image || size!=extent) return false;
    for (unsigned i=0;i<sizeof(step::code);++i) if (image[code+i]!=step::code[i]) return false;
    for (unsigned i=0;i<sizeof(step::targets);++i) if (image[labels+i]!=step::targets[i]) return false;
    for (unsigned i=0;i<32*4;++i) if (image[weights+i]) return false;
    for (unsigned i=0;i<steps;++i)
        for (unsigned j=0;j<4;++j) if (image[completion+i*rowStride+j]) return false;
    return true;
}

inline bool build(const DmaPages &dma, uint32_t tag, uint8_t *dst, size_t capacity) {
    if (!dst || capacity < extent) return false;
    for (unsigned i=0;i<pages;++i) {
        if (!dma[i] || (dma[i] & (page-1)) || dma[i] >= (1ull<<dmaBits)) return false;
        for (unsigned j=0;j<i;++j) if (dma[i]==dma[j]) return false;
    }
    if (!initialize(arena,tag,dst,bytes)) return false;
    for (unsigned i=bytes;i<extent;++i) dst[i]=0;

    // Pascal v2 coherent system memory, volatile, linear/uncompressed.
    constexpr uint64_t coherent = (2u<<1) | (1u<<3);
    const auto directory = [&](unsigned parent,unsigned shift,unsigned mask,
                               unsigned stride,unsigned offset,unsigned child) {
        const unsigned index = (arena.gpuBase>>shift)&mask;
        put64(dst+parent*page+index*stride+offset,(dma[child]>>4)|coherent);
    };
    directory(root,47,3,8,0,pd2);
    directory(pd2,38,511,8,0,pd1);
    directory(pd1,29,511,8,0,pd0);
    directory(pd0,21,255,16,8,small); // large-page half stays invalid
    const unsigned first = (arena.gpuBase>>12)&511;
    for (unsigned i=0;i<dataPages;++i) {
        const unsigned off=i*page;
        const bool writable=(off>=qmd && off<weights) || off==weights || off==completion;
        const uint64_t flags=coherent | 1 | (writable ? 0 : (1u<<6));
        put64(dst+small*page+8*(first+i),(dma[i]>>4)|flags);
    }
    return true;
}
}
