// SPDX-License-Identifier: MIT
namespace di = orchard::vbios::devinit;
#ifdef ORCHARD_VBIOS_NVGPU
extern "C" uint32_t nvgpu_trace(const uint8_t *, uint32_t, uint32_t, uint32_t, uint32_t,
                                 uint32_t, uint32_t, uint32_t, uint32_t *, uint32_t);
extern "C" uint32_t nvgpu_capacities(uint32_t);
#endif
constexpr uint32_t config(unsigned instructions, unsigned data) { return instructions | data << 9; }
#ifdef ORCHARD_GP106_NESTED
// Use the measured Join geometry, not the smaller placement estimate.
constexpr di::Sample first{71, 1234, config(256, 256), 0, 0};
#elif defined(ORCHARD_COLD_SURFACE)
constexpr di::Sample first{71, 1234, config(63, 89), 0, 0};
#else
constexpr di::Sample first{71, 1234, config(32, 12), 0, 0};
#endif
enum class Fault { none, io, detach, resize, backstep, inaccessible, oldHalt, oldMarker, stuck };
struct Trace final : di::Recorder {
    di::Sample sample = first;
    unsigned count = 0, starts = 0, polls = 0, clears = 0, busy = 0;
    unsigned spoil = 0, timeoutStage = 0;
    bool haltOnly = false, freeze = false, capture = true;
    Fault fault = Fault::none;
    std::vector<uint32_t> words;
    bool record(di::Operation op, di::Sample &next) override {
        if (capture) {
            words.push_back(unsigned(op.step));
            words.push_back(op.value);
        }
        ++count;
        if (!freeze) sample.us += op.step == di::Step::poll ? op.value : 1;
        switch (op.step) {
        case di::Step::vector: ++starts; break;
        case di::Step::poll:
            ++polls;
            if (starts == timeoutStage) {
                if (haltOnly) sample.control = 16;
                else sample.scratch = 2;
            } else if (polls > busy) {
                sample.control = 16;
                sample.scratch = 2;
            }
            break;
        case di::Step::clearHalt:
            ++clears;
            sample.control = 0;
            break;
        default: break;
        }
        next = sample;
        if (count != spoil) return true;
        switch (fault) {
        case Fault::none: assert(false); break;
        case Fault::io: return false;
        case Fault::detach: ++next.generation; break;
        case Fault::resize: ++next.hwcfg; break;
        case Fault::backstep: next.us = 1; break;
        case Fault::inaccessible: next.control = UINT32_MAX; break;
        case Fault::oldHalt: next.control |= 16; break;
        case Fault::oldMarker: next.scratch ^= 2; break;
        case Fault::stuck: next.us += 2000000; break;
        }
        return true;
    }
};

#ifdef ORCHARD_PMU_SEQUENCE
#include "gp106_sequence.inc"
#endif

unsigned comparedSteps;
void compareTrace(const Buffer &b, unsigned prefix, unsigned base, bool both, unsigned n) {
    orchard::firmware::Bytes rom{b.data(), b.size()};
    di::Plan plan{};
    assert(di::size(rom, first.hwcfg, both, plan) == di::Result::fits);
    assert(plan.init.instructionEnd == (n + (n ? 3 : 2)) * 256);
    assert(plan.init.tags == (n ? 3u : 2u));
    assert(plan.init.zeroWords == (n ? 64 - n : 0));
    assert(plan.init.dataEnd == 2048 + 4 * n + 76);
    assert(plan.preos.instructionEnd == (both ? 20u * 256 : 0));
    assert(plan.preos.dataEnd == (both ? 128u : 0));
    Trace trace;
    trace.busy = n;
    assert(di::replay(rom, both, first, trace) == di::Result::traceComplete);
    const unsigned runs = both ? 2 : 1;
    assert(trace.starts == runs && trace.clears == runs && trace.polls == n + runs);
    assert(trace.count == 5 + 67 + plan.init.tags * 65 + 4 + n +
                          (both ? (3 + 32 + 3 * 65 + 4) : 0));
    comparedSteps += trace.count;
#ifdef ORCHARD_PMU_SEQUENCE
    sequenceCase(rom,both,n,trace.words);
#endif
#ifdef ORCHARD_VBIOS_NVGPU
    uint32_t nv[2048]{};
    const auto len = nvgpu_trace(b.data(), base + app, both ? base + preos : 0,
                                  base + 512, prefix + 640, 64, 76, n, nv, 2048);
    assert(len == trace.words.size() && !std::memcmp(nv, trace.words.data(), len * 4));
#else
    (void)prefix;
    (void)base;
#endif
}

void limits() {
    Buffer b = romFixture(0, 0, false, true, 1);
    orchard::firmware::Bytes rom{b.data(), b.size()};
    di::Plan plan{};
    for (unsigned i = 0; i < 512; ++i) {
        for (unsigned d = 0; d < 512; ++d) {
            const auto cfg = config(i, d) | (0x2au << 24);
#ifdef ORCHARD_VBIOS_NVGPU
            assert(nvgpu_capacities(cfg) == (i | (d << 16)));
#endif
            const auto expected = (!i || !d) ? di::Result::badCapacity
                : (i < 20 || d < 9) ? di::Result::badPlacement : di::Result::fits;
            assert(di::size(rom, cfg, true, plan) == expected);
            assert(plan.init.tags == (expected == di::Result::fits ? 3u : 0u));
            assert(plan.preos.dataEnd == (expected == di::Result::fits ? 128u : 0u));
        }
    }
    assert(di::size(rom, UINT32_MAX, false, plan) == di::Result::badCapacity);
    assert(di::size(rom, config(4, 9), false, plan) == di::Result::fits);
    assert(!plan.preos.instructionEnd && plan.init.instructionEnd == 1024);
    assert(di::size(rom, config(3, 9), false, plan) == di::Result::badPlacement);
    assert(!plan.init.tags && !plan.init.dataEnd);

    auto check = [](Buffer copy, di::Result result) {
        checksum(copy, 0, primary);
        auto initial = first;
        initial.hwcfg = config(511, 511);
        auto bytes = orchard::firmware::Bytes{copy.data(), copy.size()};
        di::Plan output{};
        assert(di::size(bytes, initial.hwcfg, true, output) == result);
        if (result != di::Result::fits) {
            Trace trace;
            trace.sample = initial;
            assert(di::replay(bytes, true, initial, trace) == result);
            assert(!trace.count && !output.init.dataEnd && !output.preos.tags);
        }
    };
    check(romFixture(0, 0, false, false, 0), di::Result::missingPreos);
    Buffer v = b;
    dword(v, app + 8, 4); // would need a virtual tag other than the physical block
    check(v, di::Result::badPlacement);
    v = b;
    dword(v, app + 8, 512); // outside the boot section
    check(v, di::Result::badPlacement);
    v = b;
    dword(v, app + 28, 252);
    dword(v, app + 32, 264);
    check(v, di::Result::badPlacement);
    v = b;
#ifdef ORCHARD_DMEM_WORDS
    constexpr auto partial = di::Result::fits;
#else
    constexpr auto partial = di::Result::badPlacement;
#endif
    dword(v, app + 44, 127);
    check(v, partial);
    v = b;
    word(v, init + 22, 63);
    check(v, partial);
    v = b;
    dword(v, preos + 40, 1);
    check(v, di::Result::badPlacement);
    v = b;
    const unsigned mem = app + 48 + 256 + 260 + 4;
    dword(v, mem + 40, 65536 - 64);
    check(v, di::Result::fits);
    dword(v, mem + 40, 65536 - 60);
    check(v, di::Result::badPlacement);
    dword(v, mem + 40, 65536);
    check(v, di::Result::badPlacement);
    v = b;
    dword(v, app + 16, 65536 - 768);
    dword(v, app + 8, 65536 - 768 + 4);
    check(v, di::Result::fits);
    dword(v, app + 16, 65536 - 512);
    dword(v, app + 8, 65536 - 512 + 4);
    check(v, di::Result::badPlacement);
    v = b;
    dword(v, app + 20, 515);
    dword(v, app + 32, 259);
    check(v, di::Result::badPlacement);
    v = b;
    word(v, init + 26, 75);
    word(v, mem + 60, 75);
    check(v, partial);
    Trace trace;
    b.at(900) ^= 1;
    assert(di::replay(rom, true, first, trace) == di::Result::invalidImage && !trace.count);
}

void interrupted() {
    const Buffer b = romFixture(0, 0, true, true, 5);
    orchard::firmware::Bytes rom{b.data(), b.size()};
    Trace good;
    assert(di::replay(rom, true, first, good) == di::Result::traceComplete);
    // A transient completion followed by a normal-looking one must not
    // allow this job to clear a halt or proceed to the second program.
    for (const auto transient:{Fault::oldMarker,Fault::oldHalt}) {
        for (const auto when:{di::Step::vector,di::Step::poll}) {
            unsigned index=0;
            while (index<good.count && good.words[2*index]!=unsigned(when)) ++index;
            assert(index<good.count);
            Trace test;
            test.fault=transient;
            test.spoil=index+1;
            test.busy=2;
            assert(di::replay(rom,true,first,test)==di::Result::badReceipt);
            assert(test.count==index+2 && test.starts==1 && !test.clears);
        }
    }
    unsigned failed = 0;
    bool preosStage = false;
    for (unsigned i = 1; i <= good.count; ++i) {
        auto fail = [&](Fault fault, di::Result result) {
            Trace test;
            test.capture = false;
            test.fault = fault;
            test.spoil = i;
            assert(di::replay(rom, true, first, test) == result);
            assert(test.count == i);
            ++failed;
        };
        fail(Fault::io, di::Result::interrupted);
        for (auto fault : {Fault::detach, Fault::resize, Fault::backstep, Fault::inaccessible})
            fail(fault, di::Result::stale);
        const auto step = di::Step(good.words.at(2 * (i - 1)));
        if (step == di::Step::poll || step == di::Step::vector || step == di::Step::clearHalt)
            fail(Fault::stuck, di::Result::timedOut);
        if (step != di::Step::poll && step != di::Step::vector) {
            fail(Fault::oldHalt, di::Result::badReceipt);
            fail(Fault::oldMarker, di::Result::badReceipt);
        }
        if (preosStage && (step == di::Step::poll || step == di::Step::vector))
            fail(Fault::oldMarker, di::Result::badReceipt);
        if (step == di::Step::clearHalt) preosStage = true;
    }
    for (unsigned i = 0; i < 6; ++i) {
        Trace trace;
        auto s = first;
        if (i == 0) s.generation = 0;
        if (i == 1) s.us = 0;
        if (i == 2) s.control = 16;
        if (i == 3) s.scratch = 2;
        if (i == 4) s.control = UINT32_MAX;
        if (i == 5) s.scratch = UINT32_MAX;
        assert(di::replay(rom, true, s, trace) == di::Result::stale && !trace.count);
    }
    for (unsigned stage : {1u, 2u}) {
        for (bool freeze : {false, true}) {
            for (bool haltOnly : {false, true}) {
                if (stage == 2 && haltOnly) continue; // marker already set by first stage
                Trace trace;
                trace.timeoutStage = stage;
                trace.haltOnly = haltOnly;
                trace.freeze = freeze;
                trace.capture = false;
                assert(di::replay(rom, true, first, trace) == di::Result::timedOut);
                assert(trace.polls == 20000 + stage - 1 && trace.clears == stage - 1);
            }
        }
    }
    std::printf("DEVINIT limits: 262144 size pairs, %u interrupted cases, 6 stalled waits.\n", failed);
}
