#pragma once
#include <stddef.h>
#include <stdint.h>
#include "OrchardStepImage.hpp"
#include "clc1c0qmd.h"

namespace orchard {
namespace pascal {
// A future backend must supply GPU virtual addresses in its own context. This
// host serializer does not allocate, map, submit, or accept a physical address.
struct Arena {
    uint64_t programRegion, gpuBase, mappedBytes;
};
constexpr unsigned page = 4096, code = 0, constants = page, qmd = 2*page;
constexpr unsigned weights = 4*page, labels = 5*page, commands = 6*page, completion = 7*page;
constexpr unsigned bytes = 8*page, steps = 24, qmdStride = 256, rowStride = 64, pushWords = 9;
static_assert(qmd + steps*qmdStride <= weights && steps*rowStride <= page &&
              4*pushWords <= rowStride, "nonoverlapping training buffers");
constexpr uint64_t vaLimit = uint64_t{1} << 40; // deliberately narrower than the CB field

inline void put32(uint8_t *dst, uint32_t x) {
    for (unsigned i = 0; i < 4; ++i) dst[i] = static_cast<uint8_t>(x >> (8*i));
}
inline void put64(uint8_t *dst, uint64_t x) {
    put32(dst,static_cast<uint32_t>(x));
    put32(dst+4,static_cast<uint32_t>(x >> 32));
}
template<unsigned hi, unsigned lo>
inline void field(uint32_t (&words)[64], uint32_t value) {
    static_assert(hi < 2048 && hi >= lo && hi/32 == lo/32, "single-word QMD field");
    constexpr uint32_t mask = UINT32_MAX >> (31-(hi-lo));
    words[lo/32] |= (value & mask) << (lo%32);
}

inline bool valid(Arena a) {
    return a.mappedBytes >= bytes && a.gpuBase && !(a.gpuBase & (page-1)) &&
        a.gpuBase < vaLimit && a.mappedBytes <= vaLimit-a.gpuBase &&
        !(a.programRegion & UINT32_MAX) && a.gpuBase >= a.programRegion &&
        a.gpuBase-a.programRegion <= (uint64_t{1}<<32)-sizeof(step::code);
}

// C06F incrementing method packet for an already-bound C1C0 on subchannel 1.
constexpr uint32_t method(unsigned offset, unsigned count) {
    return (1u<<29) | (count<<16) | (1u<<13) | (offset>>2);
}
struct FifoEntry { uint32_t lo, hi; };
inline bool fifoEntry(Arena a, unsigned index, FifoEntry &out) {
    if (index >= steps || !valid(a)) return false;
    const uint64_t addr = a.gpuBase+commands+index*rowStride;
    out = {static_cast<uint32_t>(addr),static_cast<uint32_t>(addr>>32) | (pushWords<<10)};
    return true;
}

// Initialize fresh backing once. Never reupload between optimizer steps.
inline bool initialize(Arena a, uint32_t runBase, uint8_t *dst, size_t capacity) {
    static_assert(sizeof(step::code) == 192 && sizeof(step::targets) == 32*4, "fixed kernel");
    static_assert(step::constants <= page && step::constants%16 == 0, "CB0 extent");
    if (!dst || capacity < bytes || !valid(a) || !runBase || runBase > UINT32_MAX-steps) return false;
    uint32_t base[64] = {};
    // Vendor MW uses the high:low notation. Both arms here are compile-time constants.
#define MW(range) (true ? range), (false ? range)
#define STEP_FIELD(name, value) field<NVC1C0_QMDV02_01_##name>(base,(value))
    STEP_FIELD(QMD_MAJOR_VERSION,2); STEP_FIELD(QMD_VERSION,1);
    STEP_FIELD(SM_GLOBAL_CACHING_ENABLE,1);
    STEP_FIELD(API_VISIBLE_CALL_LIMIT,NVC1C0_QMDV02_01_API_VISIBLE_CALL_LIMIT_NO_CHECK);
    STEP_FIELD(SAMPLER_INDEX,NVC1C0_QMDV02_01_SAMPLER_INDEX_INDEPENDENTLY);
    STEP_FIELD(PROGRAM_OFFSET,static_cast<uint32_t>(a.gpuBase-a.programRegion));
    STEP_FIELD(CTA_RASTER_WIDTH,1); STEP_FIELD(CTA_RASTER_HEIGHT,1); STEP_FIELD(CTA_RASTER_DEPTH,1);
    STEP_FIELD(CTA_THREAD_DIMENSION0,step::threads); STEP_FIELD(CTA_THREAD_DIMENSION1,1);
    STEP_FIELD(CTA_THREAD_DIMENSION2,1); STEP_FIELD(REGISTER_COUNT,step::registers);
    const uint64_t cb = a.gpuBase+constants;
    STEP_FIELD(CONSTANT_BUFFER_VALID(0),1);
    STEP_FIELD(CONSTANT_BUFFER_ADDR_LOWER(0),static_cast<uint32_t>(cb));
    STEP_FIELD(CONSTANT_BUFFER_ADDR_UPPER(0),static_cast<uint32_t>(cb>>32));
    STEP_FIELD(CONSTANT_BUFFER_SIZE_SHIFTED4(0),step::constants/16);
    STEP_FIELD(SEMAPHORE_RELEASE_ENABLE0,1);
    STEP_FIELD(RELEASE0_STRUCTURE_SIZE,NVC1C0_QMDV02_01_RELEASE0_STRUCTURE_SIZE_ONE_WORD);
    STEP_FIELD(RELEASE_MEMBAR_TYPE,NVC1C0_QMDV02_01_RELEASE_MEMBAR_TYPE_FE_SYSMEMBAR);
    STEP_FIELD(CWD_MEMBAR_TYPE,NVC1C0_QMDV02_01_CWD_MEMBAR_TYPE_L1_SYSMEMBAR);
#undef STEP_FIELD
    for (unsigned i=0;i<bytes;++i) dst[i]=0;
    for (unsigned i=0;i<sizeof(step::code);++i) dst[code+i]=step::code[i];
    for (unsigned i=0;i<sizeof(step::targets);++i) dst[labels+i]=step::targets[i];
    put64(dst+constants+step::weightsArg,a.gpuBase+weights);
    put64(dst+constants+step::labelsArg,a.gpuBase+labels);
    for (unsigned i=0;i<steps;++i) {
        uint32_t desc[64];
        for (unsigned j=0;j<64;++j) desc[j]=base[j];
        const uint64_t release = a.gpuBase+completion+i*rowStride;
        field<NVC1C0_QMDV02_01_RELEASE0_ADDRESS_LOWER>(desc,static_cast<uint32_t>(release));
        field<NVC1C0_QMDV02_01_RELEASE0_ADDRESS_UPPER>(desc,static_cast<uint32_t>(release>>32));
        field<NVC1C0_QMDV02_01_RELEASE0_PAYLOAD>(desc,runBase+i+1);
        const unsigned descriptor = qmd+i*qmdStride;
        for (unsigned j=0;j<64;++j) put32(dst+descriptor+4*j,desc[j]);
        // SET_PROGRAM_REGION_A/B, INVALIDATE_SKED_CACHES, SEND_PCAS_A,
        // SEND_SIGNALING_PCAS_B (invalidate and schedule), per NVIDIA clc1c0.h.
        const uint32_t push[pushWords] = {
            method(0x1608,2), static_cast<uint32_t>(a.programRegion>>32), 0,
            method(0x0298,1), 0, method(0x02b4,1), static_cast<uint32_t>((a.gpuBase+descriptor)>>8),
            method(0x02bc,1), 3
        };
        for (unsigned j=0;j<pushWords;++j) put32(dst+commands+i*rowStride+4*j,push[j]);
    }
#undef MW
    return true;
}
}
}
