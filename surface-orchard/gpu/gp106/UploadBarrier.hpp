// SPDX-License-Identifier: MIT
#pragma once
#include "CopyFlush.hpp"
#if !defined(ORCHARD_UPLOAD_SYNC) || !defined(ORCHARD_UPLOAD_WINDOW)
#error "Only the isolated GP106 saved-context upload"
#endif

namespace orchard::pascal::frame::acr {
enum class UploadSync { drain, visibility, invalidate };

// The GP106 HAL uses the GK20A flush engine and GM20B FB invalidate
// command. System-line eviction is not implied by dirty writeback.
namespace barrier {
namespace flush=copy::flush;
constexpr uint32_t fb=flush::base+flush::framebuffer;
constexpr uint32_t dirty=flush::base+flush::dirty;
constexpr uint32_t evict=flush::base+4;
constexpr uint32_t control=0x100c80, pdb=0x100cb8, command=0x100cbc;
constexpr uint32_t allVA=0x80000001, system=2;
constexpr unsigned dirtySamples=2000, evictSamples=200, fifoSamples=1000;
constexpr unsigned fifoDelay=2;
constexpr uint64_t budgetUs=20000;

// The channel accepts a wider IOVA. The per-directory invalidate has
// only 28 bits for the page number. Never truncate or flush all PDBs.
constexpr bool fits(uint64_t root) {
    return root && !(root&4095u) && root<(uint64_t{1}<<40);
}
constexpr uint32_t directory(uint64_t root) {
    return fits(root) ? uint32_t(root>>12)<<4 | system : 0;
}
#ifdef ORCHARD_INSTANCE_WINDOW
// The temporary FECS root is in device memory, not the host DMA domain.
constexpr uint32_t localDirectory(uint64_t root) {
    return fits(root) ? uint32_t(root>>12)<<4 : 0;
}
#endif
constexpr bool space(uint32_t word) { return (word&0xff0000)!=0; }
constexpr bool empty(uint32_t word) { return (word&0x8000)!=0; }

template<class Bus>
static bool fence(Bus &bus,uint32_t reg,unsigned limit) {
    // The board owner excludes other submitters. Do not take over an
    // outstanding request or accept an unrecognized status encoding.
    uint32_t word=0;
    if (!bus.read(reg,word) || word || !bus.write(reg,flush::request)) return false;
    for (unsigned n=0;n<limit;++n) {
        if (!bus.read(reg,word)) return false;
        switch (flush::state(word)) {
            case flush::State::invalid: return false;
            case flush::State::empty: return true;
            case flush::State::busy: break;
        }
        if (n+1==limit || !bus.pause(flush::delayUs)) return false;
    }
    return false;
}

template<class Bus>
static bool ready(Bus &bus) {
    for (unsigned n=0;n<fifoSamples;++n) {
        uint32_t word=0;
        if (!bus.read(control,word) || word==UINT32_MAX) return false;
        if (space(word) && empty(word)) return true;
        if (n+1==fifoSamples || !bus.pause(fifoDelay)) return false;
    }
    return false;
}

template<class Bus>
static bool complete(Bus &bus,UploadSync operation,uint64_t root) {
    if (!fits(root)) return false;
    switch (operation) {
        case UploadSync::drain:
            return fence(bus,fb,flush::samples);
        case UploadSync::visibility:
            return fence(bus,fb,flush::samples) && fence(bus,dirty,dirtySamples) &&
                   fence(bus,evict,evictSamples);
        case UploadSync::invalidate:
            return ready(bus) && bus.write(pdb,directory(root)) &&
                   bus.write(command,allVA) && ready(bus);
    }
    return false;
}
}
}
