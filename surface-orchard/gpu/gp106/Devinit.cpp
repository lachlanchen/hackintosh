// SPDX-License-Identifier: MIT
#include "DevinitLayout.hpp"

namespace orchard::vbios::devinit {
namespace {
using placement::block;
constexpr uint32_t halt = 1u << 4, marker = 1u << 1;
constexpr uint32_t increment = 1u << 24, secure = 1u << 28;
constexpr uint32_t timeoutUs = 2000000, pollUs = 100;

Result prepare(firmware::Bytes rom, uint32_t hwcfg, bool preos, Layout &layout, Plan &out) {
    out = {};
    const placement::Limits limits{placement::limit(hwcfg), placement::limit(hwcfg >> 9)};
    if (hwcfg == UINT32_MAX || !limits.instructions || !limits.data)
        return Result::badCapacity;
    if (inspect(rom, layout) != vbios::Result::layoutOnly) return Result::invalidImage;
    return placement::prepare(layout, limits, preos, out);
}

uint32_t word(const uint8_t *p) {
    return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
}

bool plausible(Sample s) {
    return s.generation && s.us && s.control != UINT32_MAX && s.scratch != UINT32_MAX;
}

struct Replay {
    const uint8_t *rom;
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

    bool run(const Application &app, const Layout *init) {
        const uint32_t prior = init ? 0 : marker;
        if (!send(Step::reset)) return false;
        if ((last.control & halt) || (last.scratch & marker) != prior) {
            result = Result::badReceipt;
            return false;
        }
        if (!code(app.boot, app.imem, false) || !code(app.code, app.imem + app.boot.bytes, true) ||
            !data(app.data, app.dmem)) return false;
        if (init && (!data(init->tables, init->tableBase) || !data(init->scripts, init->scriptBase)))
            return false;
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
    Replay pass{rom.p, trace, initial};
    if (!pass.run(layout.devinit, &layout) ||
        (requirePreos && !pass.run(layout.preos, nullptr))) return pass.result;
    return Result::traceComplete;
}
}
