// SPDX-License-Identifier: MIT
#include "GrContext.hpp"

namespace orchard::pascal::gr {
namespace {
// Parameter selection: Linux v6.12 nvkm/engine/gr/ctxgp104.c.
constexpr unsigned alphaMax = 0xc00, alpha = 0x800, attrib = 0x320, gfxp = 0xba8;
constexpr unsigned common = 4 + 5 + 5 + 3 + 2;
static_assert((common + 7 * maxGPC * ppcs) * 8 <= page);

unsigned bits(unsigned v) {
    unsigned n = 0;
    while (v) { v &= v-1; ++n; }
    return n;
}

struct Shape {
    unsigned total, peak, live;
    Requirements required;
};

bool measure(const Topology &t, Shape &s) {
    if (!t.gpcs || t.gpcs > maxGPC) return false;
    s = {};
    for (unsigned g = 0; g < maxGPC; ++g) {
        unsigned seen = 0;
        if (t.count[g] > maxTPC || (g < t.gpcs) != bool(t.count[g])) return false;
        for (unsigned mask : t.mask[g]) {
            if (mask >= (1u << maxTPC) || (seen & mask)) return false;
            seen |= mask;
            const unsigned n = bits(mask);
            if (n > s.peak) s.peak = n;
            if (n) ++s.live;
        }
        if (bits(seen) != t.count[g]) return false;
        s.total += t.count[g];
    }
    // Capacity reserves every PPC slot, including holes; patches describe
    // only active slots. Each attribute entry occupies 32 bytes.
    const unsigned slots = alphaMax * s.total + gfxp * s.peak * ppcs * t.gpcs;
    s.required = {(slots * 32 + 127) & ~127u, common + s.live * 7};
    return true;
}

bool valid(const Layout &m, unsigned attribBytes) {
    // Exclude the complete training leaf, including its reserved entries.
    constexpr uint64_t leaf = 1u << 21;
    Region regs[] = {{vm::arena.gpuBase & ~(leaf-1), leaf}, m.pagePool, m.bundle, m.attrib, m.patch};
    const uint64_t sizes[] = {leaf, poolBytes, bundleBytes, (attribBytes+page-1) & ~(page-1), page};
    for (unsigned i = 1; i < 5; ++i) {
        const auto r = regs[i];
        if (!r.va || (r.va & (page-1)) || r.extent != sizes[i] ||
            r.va >= vaLimit || r.extent > vaLimit-r.va) return false;
        for (unsigned j = 0; j < i; ++j)
            if (r.va < regs[j].va + regs[j].extent && regs[j].va < r.va + r.extent) return false;
    }
    return true;
}

// Addresses are record keys in an in-memory patch list. This file has no
// hardware writer, register mapping, doorbell or command submission path.
bool emit(const Topology &t, const Layout &m, const Shape &s, uint8_t *out, const uint8_t *check) {
    unsigned cursor = 0;
    bool match = true;
    auto word = [&](uint32_t v) {
        if (out) put32(out + cursor, v);
        else for (unsigned i = 0; i < 4; ++i)
            if (check[cursor+i] != static_cast<uint8_t>(v >> (8*i))) match = false;
        cursor += 4;
    };
    auto pair = [&](uint32_t key, uint32_t value) { word(key); word(value); };
    // valid() bounds the shifted fields, including the flag at bit 28 of attrs.
    static_assert(vaLimit <= (uint64_t{1} << 40));
    const auto pool = static_cast<uint32_t>(m.pagePool.va >> 8);
    const auto bundle = static_cast<uint32_t>(m.bundle.va >> 8);
    const auto attrs = static_cast<uint32_t>(m.attrib.va >> 12);
    pair(0x40800c, pool);
    pair(0x408010, 0x8007d800);
    pair(0x419004, pool);
    pair(0x419008, 0);
    constexpr uint32_t span = 0x80000000 | (bundleBytes >> 8);
    pair(0x408004, bundle);
    pair(0x408008, span);
    pair(0x418e24, bundle);
    pair(0x418e28, span);
    pair(0x4064c8, (0x180u << 16) | 0x900);
    pair(0x418810, 0x80000000 | attrs);
    pair(0x419848, 0x10000000 | attrs);
    pair(0x419c2c, 0x10000000 | attrs);
    pair(0x419b00, attrs);
    pair(0x419b04, 0x80000000 | (s.required.attribBytes >> 7));
    pair(0x405830, attrib);
    pair(0x40585c, alpha);
    pair(0x4064c4, ((alpha/4) << 16) | 0xffff);
    unsigned a = 0, b = alphaMax * s.total;
    for (unsigned g = 0; g < t.gpcs; ++g) {
        const uint32_t base = 0x500000 + 0x8000 * g;
        for (unsigned p = 0; p < ppcs; ++p) {
            const unsigned units = bits(t.mask[g][p]);
            if (!units) continue;
            const unsigned ix = g * ppcs + p;
            const uint32_t ppc = base + 0x3000 + 0x200 * p;
            pair(ppc + 0xc0, gfxp * s.peak);
            pair(base + 0xc44 + 4*p, attrib * s.peak);
            pair(ppc + 0xf4, b);
            pair(ppc + 0xf0, attrib * s.peak);
            pair(ppc + 0xe4, alpha * units);
            pair(ppc + 0xf8, a);
            pair(0x418ea0 + 4*ix, attrib * s.peak);
            a += alphaMax * units;
            b += gfxp * s.peak;
        }
    }
    pair(0x4181e4, 0x100);
    pair(0x41befc, 0x100);
    if (cursor != s.required.patchPairs*8 || a != alphaMax*s.total || b*32 > s.required.attribBytes)
        return false;
    while (cursor < page) word(0);
    return match;
}

bool separate(const void *a, size_t n, const void *b, size_t m) {
    const auto x = reinterpret_cast<uintptr_t>(a), y = reinterpret_cast<uintptr_t>(b);
    return x < y ? y-x >= n : x-y >= m;
}
}

bool requirements(const Topology &t, Requirements &result) {
    Shape s;
    if (!measure(t, s)) return false;
    result = s.required;
    return true;
}

bool encode(const Topology &topology, const Layout &layout, PatchPage &patch) {
    const Topology t = topology;
    const Layout m = layout;
    Shape s;
    return measure(t, s) && valid(m, s.required.attribBytes) && emit(t, m, s, patch, nullptr);
}

bool verify(const Topology &t, const Layout &m, const PatchPage &patch) {
    Shape s;
    return measure(t, s) && valid(m, s.required.attribBytes) && emit(t, m, s, nullptr, patch);
}

bool specialize(const Topology &t, const Layout &m, const PatchPage &patch, Template src,
                uint8_t *out, size_t capacity) {
    const size_t n = src.bytes;
    if (!src.data || !out || n != src.discoveredBytes || n < page || n > maxContext ||
        n % 4 || capacity < n || !separate(src.data, n, out, n) ||
        !separate(patch, page, out, n) || !separate(patch, page, src.data, n) ||
        !separate(&m, sizeof(m), out, n) || !separate(&t, sizeof(t), out, n)) return false;
    Shape s;
    if (!measure(t, s) || !valid(m, s.required.attribBytes) || !emit(t, m, s, nullptr, patch))
        return false;
    bool nonzero = false, nonFF = false;
    for (size_t i = 0x100; i < n; ++i) {
        nonzero |= src.data[i] != 0;
        nonFF |= src.data[i] != 0xff;
    }
    if (!nonzero || !nonFF) return false;
    for (size_t i = 0; i < n; ++i) out[i] = src.data[i];
    // External FECS format. Preserve all fields not owned by the channel.
    put32(out+0x10, s.required.patchPairs);
    put64(out+0x14, m.patch.va);
    put32(out+0x1c, 1);
    put32(out+0x20, 0);
    put64(out+0x28, 0);
    put64(out+0xf4, 0);
    return true;
}
}
