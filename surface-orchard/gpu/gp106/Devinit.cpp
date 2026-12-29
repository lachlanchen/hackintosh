// SPDX-License-Identifier: MIT
#ifdef ORCHARD_GP106_NESTED
#include "ProgramWords.hpp"
#include "BankReference.hpp"
#include "DirectWords.hpp"
#else
#include "DevinitLayout.hpp"
#endif

namespace orchard::vbios::devinit {
namespace {
constexpr uint32_t halt = 1u << 4, marker = 1u << 1;
constexpr uint32_t increment = 1u << 24;
#ifndef ORCHARD_GP106_NESTED
using placement::block;
constexpr uint32_t secure = 1u << 28;
#endif
constexpr uint32_t timeoutUs = 2000000, pollUs = 100;

Result prepare(firmware::Bytes rom, uint32_t hwcfg, bool preos, Layout &layout, Plan &out) {
    out = {};
    const placement::Limits limits{placement::limit(hwcfg), placement::limit(hwcfg >> 9)};
    if (hwcfg == UINT32_MAX || !limits.instructions || !limits.data)
        return Result::badCapacity;
    if (inspect(rom, layout) != vbios::Result::layoutOnly) return Result::invalidImage;
#ifdef ORCHARD_GP106_NESTED
    // No decoded v1 interface for the second application. Never infer
    // permission to execute it from the DEVINIT map or capacity.
    if (preos) return Result::missingPreos;
#endif
    return placement::prepare(layout, limits, preos, out);
}

#ifndef ORCHARD_GP106_NESTED
uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}
#endif

bool plausible(Sample s) {
    return s.generation && s.us && s.control != UINT32_MAX && s.scratch != UINT32_MAX;
}

struct Replay {
#ifdef ORCHARD_GP106_NESTED
    firmware::Bytes rom;
#else
    const uint8_t *rom;
#endif
    Recorder &trace;
    Sample last;
    Result result = Result::interrupted;

    bool send(Step step, uint32_t value = 0) {
        Sample next{};
        if (!trace.record({step, value}, next)) {
            result = Result::interrupted;
            return false;
        }
        if (!plausible(next) || next.generation != last.generation ||
            next.hwcfg != last.hwcfg || next.us < last.us) {
            result = Result::stale;
            return false;
        }
        // The worker has issued no clear or reset between samples. Do not
        // combine a new completion with a halt from an earlier execution.
        if (step == Step::poll && (((last.control & ~next.control) & halt) ||
                                  ((last.scratch & ~next.scratch) & marker))) {
            result = Result::badReceipt;
            return false;
        }
        if (step >= Step::instructionMode && step <= Step::data &&
            ((next.control & halt) || ((next.scratch ^ last.scratch) & marker))) {
            result = Result::badReceipt;
            return false;
        }
        last = next;
        return true;
    }

#ifndef ORCHARD_GP106_NESTED
    // Keep the already qualified staged emitter separate from the
    // nested direct source words, for both host replay and kernel builds.
    bool code(Extent src, uint32_t dst, bool protectedCode) {
        if (!send(Step::instructionMode, increment | dst | (protectedCode ? secure : 0))) return false;
        const uint32_t bytes = (src.bytes + block - 1) & ~(block - 1);
        for (uint32_t i = 0; i < bytes; i += 4) {
            if (!(i % block) && !send(Step::tag, (dst + i) / block)) return false;
            if (!send(Step::instruction, i < src.bytes ? word(rom + src.offset + i) : 0)) return false;
        }
        return true;
    }

    bool data(Extent src, uint32_t dst) {
        if (!send(Step::dataMode, increment | dst)) return false;
        for (uint32_t i = 0; i < src.bytes; i += 4) {
#ifdef ORCHARD_DMEM_WORDS
            const uint32_t left=src.bytes-i;
            if (left<4) {
                uint32_t value=0;
                for (uint32_t n=0;n<left;++n) value|=uint32_t(rom[src.offset+i+n])<<(8*n);
                return send(Step::data,value);
            }
#endif
            if (!send(Step::data, word(rom + src.offset + i))) return false;
        }
        return true;
    }
#endif

    bool run(const Application &app, const Layout *init) {
        const uint32_t prior = init ? 0 : marker;
        if (!send(Step::reset)) return false;
        if ((last.control & halt) || (last.scratch & marker) != prior) {
            result = Result::badReceipt;
            return false;
        }
#ifdef ORCHARD_GP106_NESTED
        const placement::Limits limits{placement::limit(last.hwcfg), placement::limit(last.hwcfg >> 9)};
        if (!programWords(rom,app,limits,[&](Step s,uint32_t v) { return send(s,v); })) return false;
        // GP106 uses two independently addressed runs. Do not fill the
        // interval between them or round the final span to a DMA block.
        if (!init || !directWords(rom,*init,limits.data,[&](uint32_t dst,uint32_t value) {
                if ((dst==init->tableBase || dst==init->scriptBase) &&
                    !send(Step::dataMode,increment|dst)) return false;
                return send(Step::data,value);
            })) return false;
#else
        if (!code(app.boot, app.imem, false) || !code(app.code, app.imem + app.boot.bytes, true) ||
            !data(app.data, app.dmem)) return false;
        if (init && (!data(init->tables, init->tableBase) || !data(init->scripts, init->scriptBase)))
            return false;
#endif
        const auto began = last.us;
        if (!send(Step::vector, app.entry)) return false;
        // PRE_OS inherits DEVINIT's completion marker. A disappearing
        // marker invalidates this boot even if a later poll restores it.
        if (prior && !(last.scratch & marker)) {
            result = Result::badReceipt;
            return false;
        }
        // Bound both elapsed time and count; a stuck clock must not spin.
        for (unsigned i = 0; i < timeoutUs / pollUs; ++i) {
            if (last.us - began >= timeoutUs) break;
            if (!send(Step::poll, pollUs)) return false;
            if (last.us - began >= timeoutUs) break;
            if (prior && !(last.scratch & marker)) {
                result = Result::badReceipt;
                return false;
            }
            if (!(last.control & halt) || !(last.scratch & marker)) continue;
            if (!send(Step::clearHalt)) return false;
            if (last.us - began >= timeoutUs) break;
            if ((last.control & halt) || !(last.scratch & marker)) {
                result = Result::badReceipt;
                return false;
            }
            return true;
        }
        result = Result::timedOut;
        return false;
    }
};
}

Result size(firmware::Bytes rom, uint32_t hwcfg, bool requirePreos, Plan &out) {
    Layout layout{};
    return prepare(rom, hwcfg, requirePreos, layout, out);
}

Result replay(firmware::Bytes rom, bool requirePreos, Sample initial, Recorder &trace) {
    if (!plausible(initial) || (initial.scratch & marker) || (initial.control & halt))
        return Result::stale;
    Layout layout{};
    Plan plan{};
    const auto fit = prepare(rom, initial.hwcfg, requirePreos, layout, plan);
    if (fit != Result::fits) return fit;
#ifdef ORCHARD_GP106_NESTED
    Replay pass{rom, trace, initial};
#else
    Replay pass{rom.p, trace, initial};
#endif
    if (!pass.run(layout.devinit, &layout) ||
        (requirePreos && !pass.run(layout.preos, nullptr))) return pass.result;
    return Result::traceComplete;
}
}
