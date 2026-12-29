// SPDX-License-Identifier: MIT
#pragma once
// Host-only comparison. Neither the private file nor a match is a bank pin.
#if !defined(ORCHARD_EFI_CACHE) || !defined(ORCHARD_EFI_CHAIN) || defined(KERNEL)
#error "Requires the isolated host reader"
#endif
#include "../gpu/gp106/Vbios.hpp"
#include <cstdio>
#include <cstring>

namespace orchard::vbios::saved {
// The strict reader must reject the product mismatch first. Only the
// separate survey translation can compare it, without returning a layout.
inline bool record(firmware::Bytes b,CacheGeometry &geometry,bool window=false) {
    geometry={};
    size_t span=b.size;
    if (!b.p) return false;
    if (window) {
        constexpr size_t bank=0x80000,tail=0x10000;
        if (span!=bank+tail) return false;
        const auto *base=b.p,*end=base+bank;
        // Compare the complete alias, not just a second signature. Reject
        // a torn header or smaller repeated banks rather than trimming them.
        if ((end[0]==0x55 && end[1]==0xaa) || !std::memcmp(base+2,end+2,tail-2)) {
            if (std::memcmp(base,end,tail) || !std::memcmp(base,base+bank/2,bank/2)) return false;
            span=bank;
        }
    }
    Layout strict{};
    return inspect({b.p,span},strict)==Result::wrongDevice && !strict.images &&
           surfaceCacheRecord({b.p,span},&geometry);
}

inline int report(firmware::Bytes b,bool window,bool review,CacheGeometry *summary=nullptr) {
    CacheGeometry g{};
    if (summary) *summary={};
    if (!record(b,g,window)) {
        std::puts("No full matching Surface record chain. No firmware approval.");
        return 77;
    }
    if (window) std::puts(!std::memcmp(b.p,b.p+0x80000,0x10000) ?
        "Window: 512 KiB followed by its exact first 64 KiB." : "Window: no 512 KiB repeat.");
    std::puts("Surface metadata only: 1C20 / 1C00, zero BIT i product, 86.06.62.00.01, tails 2/1.");
    if (summary) *summary=g;
    std::puts("ROM alone supplies no programming layout, measured capacity, firmware approval or CUDA result.");
    if (!g.banks) {
        std::puts("Not a full bank or board window. No bank count or placement estimate.");
        return 77;
    }
#ifdef ORCHARD_HOST_PREOS
    if (g.nested) std::puts("PCI: primary and terminal EFI 1C20. Embedded NVIDIA E0 records 1C00.");
    if (g.opaquePreos) std::puts("PRE_OS: no v1 interface. No startup policy or execution.");
#endif
    std::printf("E0 count: %u.\n",g.banks);
#ifdef ORCHARD_EFI_PACKING
    using Check=CacheGeometry::Check;
    if (g.check==Check::measured) {
        std::printf("Version records: %s.\n",g.biosData ? "B and i agree" : "i only");
        const char *names[]={"table tail","script tail","boot status","source pointers",
                             "table span","instruction transfer","data transfer","data alignment","gap before tables",
                             "PRE_OS data word"};
        if (!g.conflicts) std::puts("No packing conflict in these checks. Not a transfer test.");
        else for (unsigned bit=0;bit<sizeof(names)/sizeof(*names);++bit)
            if (g.conflicts&(1u<<bit)) std::printf("Packing concern: %s.\n",names[bit]);
#ifdef ORCHARD_HOST_PREOS
        const auto &pre=g.preosProgram;
        if (pre.tags)
            std::printf("PRE_OS host match: %u tags, %u instruction words (%u padding), %u initial data words.\n",
                        pre.tags,pre.instructionWords,pre.zeroWords,pre.dataWords);
        else if (g.nested && g.combined) std::puts("No complete PRE_OS program comparison.");
        if (g.nested && g.words.available) {
            auto extra=[](const char *kind, CacheGeometry::WordReview::Extra e) {
                std::printf("%s: %u bytes beyond BIT length, %u nonzero, %u in other parsed ranges.\n",
                            kind,e.bytes,e.nonzero,e.claimed);
                if (e.overlapsToken) std::printf("%s overlaps a declared BIT token.\n",kind);
            };
            extra("Direct table tail",g.words.table);
            extra("Direct script tail",g.words.script);
            extra("Staged table only",g.words.stagedOnly);
            if (g.words.tags)
                std::printf("DEVINIT host match: %u tags, %u instruction words (%u padding), %u initial data words.\n",
                            g.words.tags,g.words.instructionWords,g.words.zeroWords,g.words.dataWords);
            else std::puts("No complete DEVINIT program comparison.");
            if (g.words.directCount)
                std::printf("Direct table and script: %u host words matched the bounded source bytes.\n",g.words.directCount);
            else std::puts("No complete direct-word comparison.");
            std::printf("Staged transfer also zeroes %u bytes after the last direct word.\n",g.words.trailingZeros);
            std::puts("No padding policy inferred. No firmware bytes emitted.");
        } else if (g.nested && g.biosData && !g.words.firstDevinit) {
            std::puts("First application interface is not DEVINIT. Do not follow it as a table pointer.");
        }
#endif
    } else if (g.check==Check::biosConflict) std::puts("Version records conflict; packing not compared.");
    else if (g.check==Check::pointers) std::puts("Source disagreement; packing not compared.");
    else std::puts("Packing comparison unavailable.");
#endif
    if (!g.init) return 77;
    std::printf("Estimated DEVINIT blocks IMEM/DMEM: %u/%u.\n",g.init>>16,g.init&65535);
    if (g.combined)
        std::printf("With PRE_OS: %u/%u.\n",g.combined>>16,g.combined&65535);
    const bool same=g.init==((63u<<16)|89u);
    std::puts(same ? "Matches the One estimate only." : "Estimate differs from One.");
#ifdef ORCHARD_EFI_PACKING
    if (review) {
#ifdef ORCHARD_HOST_PREOS
        if (g.opaquePreos) return 77;
#endif
        const bool bounds=same && (!g.combined || g.combined==g.init);
        if (!bounds || g.check!=Check::measured || !g.biosData || g.conflicts) {
            std::puts("Structure, paired version, placement or source checks incomplete. Keep the private capture.");
            return 77;
        }
        std::puts("Offline checks agree. An independently reviewed reference and live PMU evidence are still required.");
    }
#else
    if (review) return 77;
#endif
    return same ? 0 : 77;
}
}
