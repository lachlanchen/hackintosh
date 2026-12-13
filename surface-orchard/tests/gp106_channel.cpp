// SPDX-License-Identifier: MIT
#include "../gpu/gp106/ChannelImage.hpp"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <utility>

using namespace orchard::pascal;
using namespace orchard::pascal::channel;

#ifdef ORCHARD_CHANNEL_ORACLE
extern "C" bool progress(unsigned, unsigned, unsigned);
extern "C" bool reference(const uint8_t *, const uint8_t *, const uint8_t *, const uint8_t *,
                          uint64_t, uint64_t, uint64_t, unsigned, unsigned, unsigned,
                          uint64_t, uint64_t, uint64_t, uint64_t);
#endif

static uint64_t read(const uint8_t *p, unsigned n = 8) {
    uint64_t v = 0;
    for (unsigned i = 0; i < n; ++i) v |= uint64_t{p[i]} << (8*i);
    return v;
}

static void expectZero(const uint8_t *p, unsigned n) {
    for (unsigned i = 0; i < n; ++i) assert(!p[i]);
}

static Image image;
static unsigned tracedFaults;
static void check(const Slots &s, const Mappings &m) {
    std::memset(&image, 0x77, sizeof(image));
    assert(build(s, m, 1024, image));
    assert(trace(m, 1024, image));
    assert(!trace(m, 1025, image));
    auto corrupt = [&](uint8_t *p, uint8_t mask = 1) {
        *p ^= mask;
        assert(!trace(m, 1024, image));
        *p ^= mask;
        ++tracedFaults;
    };
    for (unsigned i : {0x48u,0x4eu,0xe4u,0x200u,0x208u,0x210u})
        corrupt(image.instance+i);
    corrupt(image.userd+0x88);
    corrupt(image.userd+0x8c);
    corrupt(image.fifo+2048);
    corrupt(image.fifo+2052);
    corrupt(image.fifo+8*(steps+1));
    corrupt(image.training+191);
    corrupt(image.training+vm::pd0*page+476*8);
    corrupt(image.training+vm::pd1*page+281*8+1);
    for (unsigned i = 3; i <= 11; ++i) {
        corrupt(image.training + vm::small*page + i*8, 0x40);
        corrupt(image.training + vm::small*page + i*8 + 1);
    }
    uint8_t *w = image.training + constants + orchard::step::weightsArg;
    uint8_t *l = image.training + constants + orchard::step::labelsArg;
    for (unsigned i = 0; i < 8; ++i) std::swap(w[i],l[i]);
    assert(!trace(m, 1024, image));
    for (unsigned i = 0; i < 8; ++i) std::swap(w[i],l[i]);
    for (unsigned i = 0; i < steps; ++i) {
        corrupt(image.fifo + (i+1)*8);
        corrupt(image.fifo + (i+1)*8 + 5, 4);
        corrupt(image.training + commands + i * rowStride + 24);
        uint8_t *desc = image.training + qmd + i * qmdStride;
        for (unsigned j : {32u,92u,100u,128u,134u}) corrupt(desc + j);
        corrupt(image.training + completion + i * rowStride);
    }
    assert(trace(m, 1024, image));
    assert(read(image.instance + 8) == s.userdPoolVram + 512 * s.channel);
    assert(read(image.instance + 0x48) == (fifoVA | (8ULL << 48)));
    assert(read(image.instance + 0xe4, 4) == 0);
    assert(read(image.instance + 0x200) == (m.training[vm::root] | 0xc06));
    assert(read(image.instance + 0x208) == vaLimit - 1);
    expectZero(image.instance + 0x210, page - 0x210);
    expectZero(image.userd, sizeof(image.userd));
    assert(read(image.runlist) == (0x0600e000 | s.group));
    assert(read(image.runlist + 8, 4) == (s.channel | (s.runQueue << 14)));
    assert(read(image.runlist + 12, 4) == s.instanceVram >> 12);

    uint8_t original[vm::extent];
    assert(vm::build(m.training, 1024, original, sizeof(original)));
    const unsigned leaf = vm::small * page + 8 * ((fifoVA >> 12) & 511);
    assert(!read(original + leaf));
    assert(!std::memcmp(original, image.training, leaf));
    assert(read(image.training + leaf) == ((m.fifoIOVA >> 4) | 0x4d));
    assert(!std::memcmp(original + leaf + 8, image.training + leaf + 8, vm::extent - leaf - 8));

    for (unsigned i = 0; i <= steps; ++i) {
        const uint64_t entry = read(image.fifo + i * 8);
        const uint64_t va = i ? vm::arena.gpuBase + commands + (i-1)*rowStride : fifoVA + 2048;
        assert((entry & (vaLimit - 1)) == va);
        assert((entry >> 40) == ((i ? 9u : 2u) << 2));
    }
    expectZero(image.fifo + 8*(steps+1), 2048 - 8*(steps+1));
    assert(read(image.fifo + 2048) == 0x0000c1c020012000ULL);
    expectZero(image.fifo + 2056, page - 2056);
#ifdef ORCHARD_CHANNEL_ORACLE
    auto match = [&] {
        return reference(image.instance, image.userd, image.runlist, image.fifo, s.instanceVram,
                         s.userdPoolVram, m.training[vm::root], s.channel, s.group, s.runQueue,
                         fifoVA, vm::arena.gpuBase + commands, rowStride, vaLimit);
    };
    assert(match());
    uint8_t *faults[] = {image.instance + 0x94, image.instance + 0xe4, image.instance + 0x200,
                         image.instance + 0x210, image.runlist, image.runlist + 12,
                         image.userd + 0x8c, image.fifo + 2048, image.fifo + steps*8};
    for (auto p : faults) {
        *p ^= 1;
        assert(!match());
        *p ^= 1;
    }
#endif
}

static unsigned rejected;
static void reject(Slots s, Mappings m, unsigned tag = 1) {
    std::memset(&image, 0xa5, sizeof(image));
    assert(!build(s, m, tag, image));
    for (unsigned i = 0; i < sizeof(image); ++i)
        assert(reinterpret_cast<const uint8_t *>(&image)[i] == 0xa5);
    ++rejected;
}

int main() {
#ifdef ORCHARD_CHANNEL_ORACLE
    assert(progress(userdBytes,gpGet,gpPut) && !progress(userdBytes,gpPut,gpGet));
#endif
    Mappings m{};
    for (unsigned i = 0; i < vm::pages; ++i)
        m.training[i] = 0x100001000ULL + i * 0x11000;
    m.fifoIOVA = (1ULL << vm::dmaBits) - page;
    const Slots good{6ULL << 30, 0x100100000ULL, 0x200000, 4096, 3, 7, 1};
    for (unsigned i = 0; i < 16; ++i) {
        Slots s = good;
        s.channel = i * 273;
        s.group = 4095 - s.channel;
        s.runQueue = i & 1;
        if (i & 2) s.instanceVram = s.vramBytes - page;
        if (i & 4) s.userdPoolVram += 1ULL << 32;
        m.training[vm::root] = ((i & 8) ? (1ULL << vm::dmaBits) : (1ULL << 32)) - 2 * page;
        check(s, m);
    }
    for (uint64_t addr : m.training) {
        Mappings bad = m;
        bad.fifoIOVA = addr;
        reject(good, bad);
    }
    const uint64_t invalid[] = {0, 1, UINT64_MAX, 1ULL << vm::dmaBits, UINT64_MAX - page + 1};
    for (uint64_t addr : invalid) {
        Mappings bad = m;
        bad.fifoIOVA = addr;
        reject(good, bad);
        Slots s = good;
        s.instanceVram = addr;
        reject(s, m);
        s = good;
        s.userdPoolVram = addr;
        reject(s, m);
    }
    Slots s = good;
    s.instanceVram = s.userdPoolVram + userdBytes * s.capacity - page;
    reject(s, m);
    s = good; s.userdPoolVram = s.vramBytes - page; reject(s, m);
    s = good; s.runQueue = 2; reject(s, m);
    s = good; s.group = s.capacity; reject(s, m);
    s = good; s.channel = s.capacity; reject(s, m);
    s = good; s.capacity = 4097; reject(s, m);
    s = good; s.capacity = 0; reject(s, m);
    reject(good, m, 0);
    reject(good, m, UINT32_MAX);
    m.training[0] = m.training[1]; reject(good, m);
    std::printf("GP106 channel host layout: 16 placements, %u rejected inputs. No submission.\n", rejected);
    std::printf("End-to-end address walks rejected %u corruptions plus all swapped arguments.\n", tracedFaults);
}
