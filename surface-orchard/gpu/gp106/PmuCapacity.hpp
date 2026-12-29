// SPDX-License-Identifier: MIT
#pragma once
#include "PmuReport.h"
#ifdef ORCHARD_PMU_STATUS
#include "PmuStatus.h"
#endif

namespace orchard::pascal::pmu {
// GP106 PPWR Falcon only. No ports for data, instructions, boot or reset.
constexpr uint32_t page=0x10a000;
enum class Field : uint32_t {
#ifdef ORCHARD_PMU_LIMITS
    interrupt=0x008,
#ifdef ORCHARD_PMU_LINES
    mask=0x018,external=0x16c,
#endif
#endif
    engine=0x3c0, dma=0x10c, idle=0x04c, control=0x100, capacity=0x108
};
constexpr uint32_t resetOn=1,resetOff=0,scrubCode=4,scrubData=2;
constexpr uint32_t scrub=scrubCode|scrubData;
enum class State : uint8_t {
    unknown,reset=OrchardPmuReset,occupied=OrchardPmuOccupied,
    tooSmall=OrchardPmuSmall,sufficient=OrchardPmuFits
};
struct Evidence {
    State state;
    uint32_t imem,dmem;
};

inline uint32_t encode(Evidence r) {
    return (uint32_t(r.state)<<28)|(r.imem<<16)|r.dmem;
}

// A fit does not grant ownership of the Falcon. Reject truncation before
// checking the same report format as the Objective-C request helper.
inline bool valid(Evidence r,uint32_t init,uint32_t combined,bool preos) {
    return r.state<=State::sufficient && r.imem<=511 && r.dmem<=511 &&
           orchard_pmu_report(encode(r),init,combined,preos);
}

namespace detail {
struct Sample { uint32_t engine,dma,idle,control,size; };

// Never interpret a failed read as a busy flag or a pair of nonzero sizes.
inline bool readable(uint32_t word) {
    return word!=UINT32_MAX && word>>20!=0xbad && word>>16!=0xdead;
}

// Stop at the first unavailable prerequisite. Do not read through a
// transition and do not poll for idle. An idle indication alone never
// authorizes a reset or use of firmware memory.
template<class Read> bool observe(Read &read,Sample &s) {
    if (!read(Field::engine,s.engine)) return false;
    if (s.engine==resetOn) return true;
    if (s.engine!=resetOff || !read(Field::dma,s.dma) || !readable(s.dma)) return false;
    if (s.dma&scrub) return true;
    if (!read(Field::idle,s.idle) || !readable(s.idle)) return false;
    if (s.idle) return true;
    if (!read(Field::control,s.control) || !readable(s.control)) return false;
    if (s.control) return true;
    return read(Field::capacity,s.size) && readable(s.size) &&
           (s.size&511) && ((s.size>>9)&511);
}

template<class Read> bool confirm(Read &read,const Sample &s) {
    uint32_t v=0;
    auto same=[&](Field f,uint32_t value) { return read(f,v) && v==value; };
    if (s.engine) return same(Field::engine,s.engine);
    if (!(s.dma&scrub)) {
        if (!s.idle) {
            if (!s.control && !same(Field::capacity,s.size)) return false;
            if (!same(Field::control,s.control)) return false;
        }
        if (!same(Field::idle,s.idle)) return false;
    }
    return same(Field::dma,s.dma) && same(Field::engine,s.engine);
}
}

#ifdef ORCHARD_PMU_STATUS
// Only label fields which the GP106 power header actually defines. In
// particular HALT_INTR (bit 4) alone doesn't prove the controller halted.
struct Status {
    uint32_t word;
#ifdef ORCHARD_PMU_SETTLE
    uint32_t trace=0;
#endif
};
template<class Read> bool diagnose(Read &read,Status &out) {
    detail::Sample s{};
    if (!detail::observe(read,s)) return false;
#ifdef ORCHARD_PMU_LIMITS
    // This is status only. Never pass a size through compare() or
    // geometry() while CPUCTL is nonzero. IRQSTAT is not IRQSCLR.
    uint32_t irq=0;
#ifdef ORCHARD_PMU_LINES
    uint32_t lines=0;
#endif
    if (s.control==0x10) {
        uint32_t v=0;
        if (!read(Field::interrupt,irq) || !detail::readable(irq)) return false;
        if (!(irq&~0x10u)) {
            if (!read(Field::capacity,s.size) || !detail::readable(s.size) ||
                !(s.size&511) || !((s.size>>9)&511)) return false;
#ifdef ORCHARD_PMU_LINES
            // GP106 IRQMASK and EXTERRSTAT only. Do not select IRQMSET,
            // IRQMCLR, an error address or an acknowledgement register.
            if (!irq) {
                uint32_t mask=0,external=0;
                if (!read(Field::mask,mask) || !detail::readable(mask) ||
                    !read(Field::external,external) || !detail::readable(external) ||
                    !read(Field::external,v) || v!=external ||
                    !read(Field::mask,v) || v!=mask) return false;
                lines=OrchardLinesChecked|(mask ? OrchardLocalMask : 0)|
                      ((external>>31) ? OrchardExternalError : 0);
            }
#endif
            if (!read(Field::capacity,v) || v!=s.size) return false;
        }
        if (!read(Field::interrupt,v) || v!=irq) return false;
    }
#endif
    if (!detail::confirm(read,s)) return false;
    unsigned kind=0;
    if (s.engine) kind=OrchardPowerReset;
    else if (s.dma&scrub) kind=(s.dma&scrub)==scrub ? OrchardScrubBoth :
        (s.dma&scrubCode) ? OrchardScrubCode : OrchardScrubData;
    else if (s.idle) kind=s.idle>>16 ? OrchardUnknownIdle :
        s.idle==1 ? OrchardBusyCore : (s.idle&1) ? OrchardBusyBoth : OrchardBusyExternal;
#ifdef ORCHARD_PMU_LIMITS
    else if (s.control==0x10) kind=!irq ? OrchardHaltClear :
        irq==0x10 ? OrchardHaltPending : OrchardHaltOther;
#endif
    else if (s.control) kind=s.control==0x10 ? OrchardHaltFlag :
        s.control==0x40 ? OrchardAliasFlag : OrchardOtherControl;
    else kind=OrchardQuiet;
    uint32_t word=0x60000000u|(kind<<18)|(s.size&0x3ffff);
    if (orchard_power_reason(word)!=kind) return false;
    out={word};
#ifdef ORCHARD_PMU_LINES
    out.trace=lines;
#endif
    return true;
}

#ifdef ORCHARD_PMU_SETTLE
#if !defined(ORCHARD_PMU_FENCED) || defined(ORCHARD_POWER_VISIT)
#error "Only the separate per-access fenced status build may wait for scrub"
#endif
// A scrub bit may clear between complete pairs, never reappear. Reject
// a changed engine or unrelated DMA bit before reading any deeper fields.
template<class Read,class Wait> bool settle(Read &read,Wait &wait,Status &out) {
    uint32_t trace=ORCHARD_TRACE_TAG, prior=0, elapsed=0;
    for (unsigned i=0;i<3;++i) {
        if (i) {
            const uint32_t target=i==1 ? 1000u : 10000u;
            uint32_t us=0;
            if (!wait(target,us) || us<target || us>=250000 || us<elapsed) return false;
            elapsed=us;
        }
        uint32_t dma=0;
        auto guarded=[&](Field f,uint32_t &v) {
            if (!read(f,v)) return false;
            if (i && f==Field::engine && v!=resetOff) return false;
            if (f==Field::dma) {
                if (i && ((v&~prior) || ((prior^v)&~scrub))) return false;
                dma=v;
            }
            return true;
        };
        Status sample{};
        if (!diagnose(guarded,sample)) return false;
        const auto kind=orchard_power_reason(sample.word);
        if (!i || (i==1 && orchard_scrubbing(kind))) trace|=kind<<(4*i);
        if (i==2 || !orchard_scrubbing(kind)) {
            sample.trace|=trace|(elapsed<<8);
            if (orchard_power_samples(sample.word,sample.trace)!=i+1) return false;
            out=sample;
            return true;
        }
        prior=dma;
    }
    return false;
}
#endif
#endif

#ifdef ORCHARD_BOARD_SHAPE
// A raw capacity has no "fits" interpretation. Keep it outside Evidence
// and use a distinct tag that orchard_pmu_report cannot accept as a fit.
template<class Read> bool geometry(Read &read,uint32_t &word) {
    detail::Sample s{};
    if (!detail::observe(read,s) || !detail::confirm(read,s)) return false;
    word=s.engine ? 0x10000000u : !s.size ? 0x20000000u :
         0x50000000u|((s.size&511u)<<16)|((s.size>>9)&511u);
    return true;
}
#endif

template<class Read> bool compare(Read &read,uint32_t init,uint32_t combined,
                                  bool preos,Evidence &out) {
    detail::Sample s{};
    if (!orchard_boot_blocks(init,combined,preos) || !detail::observe(read,s) ||
        !detail::confirm(read,s)) return false;
    Evidence r{s.engine ? State::reset : State::occupied,0,0};
    if (s.size) {
        const uint32_t need=preos ? combined : init;
        r.imem=s.size&511;
        r.dmem=(s.size>>9)&511;
        r.state=r.imem>=(need>>16) && r.dmem>=(need&0xffff) ? State::sufficient : State::tooSmall;
    }
    if (!valid(r,init,combined,preos)) return false;
    out=r;
    return true;
}
}
