// SPDX-License-Identifier: MIT
// Each pair of bits removes 0..3 bytes from one of four aligned source
// ranges. The omitted bytes stay nonzero, including across the EFI gap.
Buffer tailImage(unsigned gap, unsigned mask, uint8_t poison = 0xd5) {
    auto b = romFixture(0, gap, bool(gap), true, 1);
    const auto base = gap ? primary + gap : 0;
    Layout full{};
    assert(inspect({b.data(), b.size()}, full) == Result::layoutOnly);
    auto shorten = [&](Extent part) {
        const auto bytes = part.bytes - (mask & 3u);
        mask >>= 2;
        for (auto i = bytes; i < part.bytes; ++i) b.at(part.offset + i) = poison;
        return bytes;
    };
    dword(b, base + app + 44, shorten(full.devinit.data));
    word(b, init + 22, shorten(full.tables));
    const auto scripts = shorten(full.scripts);
    word(b, init + 26, scripts);
    word(b, full.devinit.data.offset + 60, scripts);
    dword(b, base + preos + 44, shorten(full.preos.data));
    checksum(b, 0, primary);
    return b;
}

void dataWords() {
    using namespace di::placement;
    uint32_t end = 0;
    assert(dataEnd(65532, 1, 65536, end) && end == 65536);
    assert(!dataEnd(0, 3, 3, end) && !dataEnd(65532, 5, 65536, end));
    assert(!dataEnd(1, 2, 4, end) && !dataEnd(0, 0, 4, end));
    assert(!dataEnd(UINT32_MAX - 3, 4, UINT32_MAX, end));
    assert(!dataEnd(0, UINT32_MAX, 65536, end) && end == 65536);
    unsigned failures = 0;
    for (auto gap : {0u, 512u}) for (unsigned mask = 0; mask < 256; ++mask) {
        const auto b = tailImage(gap, mask);
        orchard::firmware::Bytes view{b.data(), b.size()};
        Layout l{};
        assert(inspect(view, l) == Result::layoutOnly);
        di::Plan plan{};
        assert(di::size(view, first.hwcfg, true, plan) == di::Result::fits);
        assert(plan.init.dataEnd == 2052 + 76 && plan.preos.dataEnd == 128);
        Trace trace;
        assert(di::replay(view, true, first, trace) == di::Result::traceComplete);
        const Extent parts[]{l.devinit.data, l.tables, l.scripts, l.preos.data};
        const uint32_t targets[]{l.devinit.dmem, l.tableBase, l.scriptBase, l.preos.dmem};
        unsigned seen = 0;
        for (unsigned i = 0; i < trace.count; ++i) {
            const auto step = di::Step(trace.words.at(2 * i));
            assert(step != di::Step::data);
            if (step != di::Step::dataMode) continue;
            assert(seen < 4 && trace.words.at(2*i + 1) == ((1u<<24) | targets[seen]));
            const auto part = parts[seen++];
            for (unsigned n = 0; n < part.bytes; n += 4) {
                ++i;
                assert(di::Step(trace.words.at(2 * i)) == di::Step::data);
                const auto value = trace.words.at(2*i + 1);
                for (unsigned j = 0; j < 4; ++j) {
                    const auto expected = n+j < part.bytes ? b.at(part.offset+n+j) : 0;
                    assert(uint8_t(value >> (8*j)) == expected);
                }
            }
            if (part.bytes & 3) {
                Trace stopped;
                stopped.capture = false;
                stopped.fault = Fault::io;
                stopped.spoil = i+1;
                assert(di::replay(view, true, first, stopped) == di::Result::interrupted);
                assert(stopped.count == i+1);
                ++failures;
            }
        }
        assert(seen == 4);
#ifdef ORCHARD_PMU_SEQUENCE
        sequenceCase(view, true, 0, trace.words);
#endif
#ifdef ORCHARD_VBIOS_NVGPU
        // The reference reads complete words, so give it a separate source
        // with explicit zeros beyond each declared extent.
        const auto padded = tailImage(gap, mask, 0);
        const auto base = gap ? primary + gap : 0;
        uint32_t nv[2048]{};
        const auto len = nvgpu_trace(padded.data(), base+app, base+preos, l.tables.offset,
                                     l.scripts.offset, l.tables.bytes, l.scripts.bytes, 0, nv, 2048);
        assert(len == trace.words.size() && !std::memcmp(nv, trace.words.data(), len*4));
#endif
        l.tableBase = 128;
        l.scriptBase = 192;
        constexpr Limits limits{8192, 3072};
        assert(prepare(l, limits, true, plan) == di::Result::fits && plan.init.dataEnd == 268);
        l.scriptBase = 188;
        assert(prepare(l, limits, true, plan) == di::Result::badPlacement);
        l.scriptBase = 192;
        l.tableBase = 124;
        assert(prepare(l, limits, true, plan) == di::Result::badPlacement);
    }
    assert(failures == 1536);
    std::printf("DMEM: 512 four-section layouts, %u interrupted tails.\n", failures);
}
