// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

namespace orchard::pascal::copy::status {
// GP106 PFIFO + CE, not the larger address ranges the generic TOP format
// can represent. Never use a channel or runlist number as an engine index.
constexpr unsigned engines=9, queues=4;
constexpr uint32_t dmaPage=0x3000, copyPage=0x104000;
constexpr unsigned fifoInterrupt=0x2100, mmuFault=0x259c, dmaInterrupt=0x25a0;
constexpr unsigned engine(unsigned i) { return 0x2640+8*i; }
constexpr unsigned dma(unsigned i) { return 0x3080+4*i; }
constexpr unsigned interrupt(unsigned i) { return 0x104410+128*i; }
struct Sample {
    uint32_t fifoInterrupt,mmuFault,dmaInterrupt,copyInterrupt,engineState,dmaState,binding;
};
enum class Result { reject, busy, idle };

inline bool context(uint32_t word,uint32_t channel,uint32_t group) {
    // This experiment accepts reset or a single stable context only.
    // Nonzero next-owner fields, context switches and fault bits veto it.
    return !word || word==(0x2000|channel) || word==(0x3000|group);
}

inline Result inspect(const Sample &s,uint32_t channel,uint32_t group,uint32_t bound) {
    if (channel>=4096 || group>=4096 || !(bound&0x80000000u) ||
        s.fifoInterrupt || s.mmuFault || s.dmaInterrupt || s.copyInterrupt ||
        (s.binding && s.binding!=bound)) return Result::reject;
    if (!s.engineState && !s.dmaState) return Result::idle;
    constexpr uint32_t busy=0x80000000u;
    const uint32_t state=s.engineState&~busy;
    if (s.binding!=bound || !context(state,channel,group) ||
        !context(s.dmaState,channel,group) || (s.engineState==busy)) return Result::reject;
    return (s.engineState&busy) || s.dmaState ? Result::busy : Result::idle;
}
}
