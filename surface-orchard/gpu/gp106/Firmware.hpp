#pragma once
#include <stddef.h>
#include <stdint.h>

namespace orchard {
namespace firmware {
// GP106 metadata only. Success is not signature verification or permission to
// program the GPU. Check each complete file against the pinned set separately.
struct Bytes {
    const uint8_t *p;
    size_t size;

    bool has(size_t off, size_t count) const {
        return p && off <= size && count <= size - off;
    }
    bool is(size_t off, uint32_t value) const {
        if (!has(off, 4)) return false;
        return (uint32_t(p[off]) | uint32_t(p[off + 1]) << 8 |
                uint32_t(p[off + 2]) << 16 | uint32_t(p[off + 3]) << 24) == value;
    }
};

enum class Falcon : uint32_t { fecs = 2, gpccs = 3, sec2 = 7 };
struct Image {
    Falcon owner;
    uint32_t boot, code, data;  // Padded lengths, not offsets in the input file.
};

inline bool signature(Bytes sig, Falcon owner) {
    const bool sec = owner == Falcon::sec2;
    return sig.size == 192 && sig.is(64, 1) && sig.is(72, uint32_t(owner)) &&
           sig.is(76, 1) && sig.is(80, sec ? 1 : 2) && sig.is(84, sec ? 7 : 0);
}

inline bool acr(Bytes boot, Bytes ucode, bool unload) {
    const uint32_t payload = unload ? 2816 : 16640;
    const uint32_t dataAt = unload ? 2560 : 10496;
    const uint32_t dataSize = unload ? 256 : 4096;
    const auto header = [](Bytes b, uint32_t n) {
        return b.size == 512 + n && b.is(0, 0x10de) && b.is(4, 1) &&
               b.is(8, 512 + n) && b.is(12, 256) && b.is(16, 512) && b.is(20, n);
    };
    // Fixed descriptor and segment boundaries for this pair of load/unload images.
    return header(boot, 768) && boot.is(256, unload ? 256 : 253) &&
           boot.is(260, 0) && boot.is(264, 0) && boot.is(268, 512) &&
           boot.is(272, 512) && boot.is(276, 256) && header(ucode, payload) &&
           ucode.is(256, 288) && ucode.is(260, 16) && ucode.is(264, 304) &&
           ucode.is(268, 16) && ucode.is(272, 320) && ucode.is(276, 324) &&
           ucode.is(280, 328) && ucode.is(284, 36) &&
           ucode.is(320, unload ? 2560 : 14368) && ucode.is(324, 0) &&
           ucode.is(328, 0) && ucode.is(332, 256) && ucode.is(336, dataAt) &&
           ucode.is(340, dataSize) && ucode.is(344, 1) &&
           ucode.is(348, 256) && ucode.is(352, dataAt - 256) &&
           ucode.is(356, 256) && ucode.is(360, 0);
}

// SEC2 interface 1 only. The field at +4 does not describe the complete
// image. The padded loader followed by the entire application must fit.
inline bool sec2(Bytes desc, Bytes image, Bytes sig, Image &out) {
    if (!signature(sig, Falcon::sec2) || desc.size != 656 ||
        !desc.is(0, 656) || !desc.is(4, 25344) || !desc.is(8, 2) ||
        !desc.is(12, 22859582) || !desc.is(80, 0) || !desc.is(84, 402) ||
        !desc.is(88, 64768) || !desc.is(92, 64768) || !desc.is(96, 512) ||
        !desc.is(100, 109056) || !desc.is(104, 0) || !desc.is(108, 1280) ||
        !desc.is(112, 0) || !desc.is(116, 1280) || !desc.is(120, 8624) ||
        !desc.is(124, 21248) || !desc.is(128, 21620) ||
        !desc.is(132, 14) || !desc.is(136, 15) || !desc.is(652, 0) ||
        !image.p || image.size != 512 + 109056) return false;
    out = {Falcon::sec2, 512, 21248, 109056 - 21248};
    return true;
}

inline bool graphics(Falcon owner, Bytes bl, Bytes inst, Bytes data, Bytes sig, Image &out) {
    const bool front = owner == Falcon::fecs;
    // Unlike ACR, the GR wrapper has a zero bin_size and a 64-byte header.
    if ((!front && owner != Falcon::gpccs) || !signature(sig, owner) ||
        bl.size != 576 || !bl.is(0, 0x3b1d14f0) || !bl.is(4, 1) || !bl.is(8, 0) ||
        !bl.is(12, 32) || !bl.is(16, 64) || !bl.is(20, 512) ||
        !bl.is(32, front ? 92 : 52) || !bl.is(36, 0) || !bl.is(40, 0) ||
        !bl.is(44, 256) || !bl.is(48, 256) || !bl.is(52, 256) ||
        !inst.p || inst.size != (front ? 20927 : 13307) ||
        !data.p || data.size != (front ? 2256 : 1832)) return false;
    out = {owner, 256, uint32_t((inst.size + 255) & ~255u),
           uint32_t((data.size + 255) & ~255u)};
    return true;
}

struct Slot {
    uint32_t header, image, loaderData;
};
struct Plan {
    static constexpr uint32_t bankBytes = 0x40000;
    Slot slots[3];
    uint32_t used, perCopy, total;
};

// Relative offsets only, in SEC2/FECS/GPCCS order. Keep the calculation within
// one 256 KiB bank; GP106 also needs an equally sized shadow, unlike GM200.
inline bool plan(const Image (&images)[3], Plan &out) {
    constexpr uint32_t bank = Plan::bankBytes;
    const Falcon owners[] = {Falcon::sec2, Falcon::fecs, Falcon::gpccs};
    Plan next{};
    uint32_t cursor = 768;  // Eleven 24-byte headers rounded to 256, plus shared headers.
    for (size_t i = 0; i < 3; ++i) {
        const Image &im = images[i];
        if (im.owner != owners[i]) return false;
        Slot &s = next.slots[i];
        s.header = cursor;
        s.image = cursor = (cursor + 240 + 4095) & ~4095u;
        if (cursor >= bank) return false;
        const uint32_t lengths[] = {im.boot, im.code, im.data, 256};
        for (uint32_t n : lengths) {
            if (!n || n % 256 || n > bank - cursor) return false;
            cursor += n;
        }
        s.loaderData = cursor - 256;
    }
    next.used = cursor;
    next.perCopy = bank;
    next.total = bank * 2;
    out = next;
    return true;
}
}
}
