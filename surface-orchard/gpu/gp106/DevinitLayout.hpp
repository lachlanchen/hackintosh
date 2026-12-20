// SPDX-License-Identifier: MIT
#pragma once
#include "Devinit.hpp"

// Placement arithmetic only. Requires a layout from vbios::inspect on
// a single stable image. Does not read the PMU or emit upload operations.
namespace orchard::vbios::devinit::placement {
constexpr uint32_t block = 256, addressLimit = 256 * block;
struct Limits { uint32_t instructions, data; };
inline uint32_t limit(uint32_t blocks) {
    // HWCFG counts nine bits of blocks, but a direct port starts from
    // an eight-bit block number. Never rely on carry beyond that range.
    const uint32_t bytes = (blocks & 0x1ffu) * block;
    return bytes < addressLimit ? bytes : addressLimit;
}

inline bool placed(uint32_t start, uint32_t bytes, uint32_t capacity) {
    return bytes && !((start | bytes) & 3) && start < capacity && bytes <= capacity - start;
}

#ifdef ORCHARD_DMEM_WORDS
// The Falcon data port transfers words. Keep the original extent for
// the source and reserve the entire last word at the destination.
inline bool dataEnd(uint32_t start, uint32_t bytes, uint32_t capacity, uint32_t &end) {
    if (!bytes || (start & 3u) || capacity>addressLimit || start>=capacity || bytes>capacity-start)
        return false;
    const uint32_t limit=(start+bytes+3u)&~3u;
    if (limit>capacity) return false;
    end=limit;
    return true;
}
#endif

inline bool program(const Application &app, Limits limits, Footprint &out) {
    // The boot and secure transfers set separate tags. The last block
    // of code is zero-filled; that entire block must fit in IMEM.
#ifdef ORCHARD_DMEM_WORDS
    uint32_t data = 0;
#endif
    if ((app.imem | app.boot.bytes) & (block - 1) ||
        !placed(app.imem, app.boot.bytes, limits.instructions) ||
        !placed(app.imem + app.boot.bytes, app.code.bytes, limits.instructions) ||
#ifdef ORCHARD_DMEM_WORDS
        !dataEnd(app.dmem, app.data.bytes, limits.data, data) ||
#else
        !placed(app.dmem, app.data.bytes, limits.data) ||
#endif
        app.entry < app.imem || app.entry - app.imem >= app.boot.bytes) return false;
    const auto padded = (app.code.bytes + block - 1) & ~(block - 1);
    const auto end = app.imem + app.boot.bytes + padded;
    if (end > limits.instructions) return false;
    out = {end,
#ifdef ORCHARD_DMEM_WORDS
           data,
#else
           app.dmem + app.data.bytes,
#endif
           (end - app.imem) / block,
           (padded - app.code.bytes) / 4};
    return true;
}

inline Result prepare(const Layout &layout,Limits limits,bool preos,Plan &out) {
    out = {};
    if (preos && !layout.preos.boot.bytes) return Result::missingPreos;
    // inspect() already proved that the data, tables and scripts are
    // disjoint. Do not round a partial source word into an adjacent range.
    Plan plan{};
#ifdef ORCHARD_DMEM_WORDS
    uint32_t tables=0,scripts=0;
    if (!program(layout.devinit, limits, plan.init) ||
        !dataEnd(layout.tableBase, layout.tables.bytes, limits.data, tables) ||
        !dataEnd(layout.scriptBase, layout.scripts.bytes, limits.data, scripts) ||
        plan.init.dataEnd>layout.tableBase || plan.init.dataEnd>layout.scriptBase ||
        (layout.tableBase<scripts && layout.scriptBase<tables) ||
        (preos && !program(layout.preos, limits, plan.preos))) return Result::badPlacement;
#else
    if (!program(layout.devinit, limits, plan.init) ||
        !placed(layout.tableBase, layout.tables.bytes, limits.data) ||
        !placed(layout.scriptBase, layout.scripts.bytes, limits.data) ||
        (preos && !program(layout.preos, limits, plan.preos))) return Result::badPlacement;
    const uint32_t tables = layout.tableBase + layout.tables.bytes;
    const uint32_t scripts = layout.scriptBase + layout.scripts.bytes;
#endif
    plan.init.dataEnd = tables > scripts ? tables : scripts;
    out = plan;
    return Result::fits;
}

struct Blocks { uint32_t imem, dmem; };

// The two programs run sequentially and do not share a live footprint.
// Never use this lower bound as evidence of installed device capacity.
inline Blocks minimum(const Layout &layout,bool preos) {
    Plan p{};
    if (prepare(layout,{addressLimit,addressLimit},preos,p)!=Result::fits) return {};
    const auto blocks=[](uint32_t a,uint32_t b) {
        return ((a>b ? a : b)+block-1)/block;
    };
    return {blocks(p.init.instructionEnd,p.preos.instructionEnd),
            blocks(p.init.dataEnd,p.preos.dataEnd)};
}
}
