// SPDX-License-Identifier: MIT
#include "ChannelImage.hpp"

namespace orchard::pascal::channel {
namespace {
uint32_t word(const uint8_t *p) {
    return p[0] | uint32_t{p[1]} << 8 | uint32_t{p[2]} << 16 | uint32_t{p[3]} << 24;
}

uint64_t pair(const uint8_t *p) {
    return word(p) | (uint64_t{word(p + 4)} << 32);
}

// Resolve only explicitly owned IOVAs. Nothing supplied by the image is
// converted to a CPU pointer or used as an unchecked offset.
struct Walker {
    const Mappings &maps;
    const Image &image;

    const uint8_t *lookup(uint64_t va, unsigned length, bool writable) const {
        const unsigned offset = va & 4095;
        if (va >= vaLimit || !length || length > page - offset) return nullptr;
        uint64_t dir = pair(image.instance + 0x200);
        if (dir != (maps.training[vm::root] | 0xc06)) return nullptr;
        const unsigned indices[] = {unsigned(va >> 47), unsigned(va >> 38) & 511,
                                    unsigned(va >> 29) & 511, (unsigned(va >> 21) & 255) * 2 + 1};
        for (unsigned i = 0; i < 4; ++i) {
            const auto *table = image.training + (vm::root + i) * page;
            dir = pair(table + indices[i] * 8);
            if (dir != ((maps.training[vm::root + i + 1] >> 4) | 0x0c)) return nullptr;
        }
        const uint64_t pte = pair(image.training + vm::small * page + ((va >> 12) & 511) * 8);
        if ((pte & 255) != (writable ? 0x0du : 0x4du) || pte >> (vm::dmaBits - 4)) return nullptr;
        const uint64_t iova = (pte >> 8) << 12;
        if (iova == maps.fifoIOVA) return image.fifo + offset;
        for (unsigned i = 0; i < vm::dataPages; ++i)
            if (iova == maps.training[i]) return image.training + i * page + offset;
        return nullptr;
    }

    bool mapped() const {
        for (unsigned i = 0; i <= vm::pages; ++i) {
            const uint64_t a = i < vm::pages ? maps.training[i] : maps.fifoIOVA;
            if (!a || (a & 4095) || (a >> vm::dmaBits)) return false;
            for (unsigned j = 0; j < i; ++j)
                if (a == maps.training[j]) return false;
        }
        // The one branch and nine leaves must be the only valid entries,
        // including the otherwise unused large-page half of PD0.
        unsigned count = 0;
        for (unsigned i = vm::root * page; i < vm::extent; i += 8)
            if (pair(image.training + i)) ++count;
        if (count != 13) return false;
        for (unsigned i = 0; i < vm::dataPages; ++i) {
            const bool write = i == 2 || i == 3 || i == 4 || i == 7;
            if (lookup(vm::arena.gpuBase + i*page, page, write) != image.training + i*page)
                return false;
        }
        return lookup(fifoVA, page, false) == image.fifo;
    }
};
}

bool trace(const Mappings &maps, uint32_t runBase, const Image &image) {
    const Walker w{maps, image};
    if (!runBase || runBase > UINT32_MAX - steps || !w.mapped() ||
        pair(image.instance + 0x208) != vaLimit - 1 || pair(image.instance + 0x210) ||
        word(image.instance + 0xe4) || pair(image.userd + 0x88)) return false;

    const uint64_t queue = pair(image.instance + 0x48);
    if ((queue >> 40) != (8u << 8)) return false;
    const auto *ring = w.lookup(queue & (vaLimit - 1), 256 * 8, false);
    if (ring != image.fifo) return false;
    for (unsigned i = 0; i < 256; ++i) {
        const uint64_t entry = pair(ring + i * 8);
        if (i > steps) {
            if (entry) return false;
            continue;
        }
        const unsigned words = i ? 9 : 2;
        if ((entry >> 40) != (words << 2)) return false;
        const auto *push = w.lookup(entry & (vaLimit - 1), words * 4, false);
        if (!i) {
            if (push != image.fifo + bindOffset || pair(push) != 0x0000c1c020012000ULL)
                return false;
            continue;
        }
        const unsigned stepIndex = i - 1;
        if (push != image.training + commands + stepIndex*rowStride ||
            word(push) != 0x20022582 || word(push+12) != 0x200120a6 || word(push+16) ||
            word(push+20) != 0x200120ad || word(push+28) != 0x200120af || word(push+32) != 3)
            return false;
        const uint64_t region = (uint64_t{word(push+4)} << 32) | word(push+8);
        const auto *desc = w.lookup(uint64_t{word(push+24)} << 8, qmdStride, true);
        if (desc != image.training + qmd + stepIndex*qmdStride || region != vm::arena.programRegion)
            return false;
        const auto *program = w.lookup(region + word(desc+32), sizeof(step::code), false);
        if (program != image.training + code) return false;
        for (unsigned j = 0; j < sizeof(step::code); ++j)
            if (program[j] != step::code[j]) return false;
        const uint64_t buffer = pair(desc + 128);
        if (word(desc+80) != 1 || buffer >> 49 != uint64_t{step::constants/16} << 2) return false;
        const auto *cb = w.lookup(buffer & ((1ULL << 49) - 1), step::constants, false);
        if (cb != image.training + constants ||
            w.lookup(pair(cb + step::weightsArg), 128, true) != image.training + weights ||
            w.lookup(pair(cb + step::labelsArg), 128, false) != image.training + labels)
            return false;
        const uint64_t release = pair(desc + 92);
        if (!(word(desc+16) & (1u << 10)) || release >> 40 != (1u << 23) ||
            word(desc+100) != runBase + i) return false;
        const auto *done = w.lookup(release & (vaLimit - 1), 4, true);
        if (done != image.training + completion + stepIndex * rowStride || word(done)) return false;
    }
    return true;
}
}
