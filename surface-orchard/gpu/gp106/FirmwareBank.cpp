#include "FirmwareBank.hpp"

namespace orchard {
namespace firmware {
bool layout(const Components &c, Image (&images)[3], Plan &p) {
    return acr(c.loadBoot, c.load, false) && acr(c.unloadBoot, c.unload, true) &&
           sec2(c.descriptor, c.sec2Image, c.sec2Signature, images[0]) &&
           graphics(Falcon::fecs, c.fecs.boot, c.fecs.code, c.fecs.data, c.fecs.signature, images[1]) &&
           graphics(Falcon::gpccs, c.gpccs.boot, c.gpccs.code, c.gpccs.data, c.gpccs.signature, images[2]) &&
           plan(images, p);
}

namespace bank {
inline bool separate(const uint8_t *target, size_t size, Bytes input) {
    uintptr_t a = reinterpret_cast<uintptr_t>(target);
    uintptr_t b = reinterpret_cast<uintptr_t>(input.p);
    return target && input.p && a <= UINTPTR_MAX - size && b <= UINTPTR_MAX - input.size &&
           (b + input.size <= a || a + size <= b);
}

// The packed v1 records contain unaligned little-endian words.
inline void word(uint8_t *p, uint32_t x) {
    for (unsigned i = 0; i < 4; ++i) p[i] = uint8_t(x >> (8 * i));
}

template<size_t N>
inline void words(uint8_t *p, const uint32_t (&values)[N]) {
    for (size_t i = 0; i < N; ++i) word(p + 4 * i, values[i]);
}

inline void component(const Components &inputs, const Image &im, const Slot &s,
                      size_t index, uint64_t base, uint8_t *out) {
    const bool sec = im.owner == Falcon::sec2;
    const bool gp = im.owner == Falcon::gpccs;
    const auto &gr = gp ? inputs.gpccs : inputs.fecs;
    const Bytes sig = sec ? inputs.sec2Signature : gr.signature;
    const uint32_t app = s.image + im.boot;
    const uint32_t data = app + im.code;
    // Only the fixed descriptor accepted by sec2(). Distinguish resident
    // sizes from the padded extents used for the signature region.
    const uint32_t residentCode = sec ? 8624 : im.code;
    const uint32_t residentData = sec ? 21620 : im.data;
    const uint32_t imem = sec ? 64768 : (gp ? 52u : 92u) * 256;
    const uint32_t entry[] = {uint32_t(im.owner), s.header, uint32_t(Falcon::sec2),
                              sec ? 0u : 1u, sec ? 1u : 2u, 1u};
    words(out + 24 * index, entry);
    __builtin_memcpy(out + s.header, sig.p, sig.size);
    const uint32_t tail[] = {s.image, im.boot + im.code, im.data, im.boot, imem, s.loaderData, 256,
                             im.boot + (sec ? 1280u : 0u), residentCode, im.boot + im.code,
                             residentData, gp ? 8u : 0u};
    words(out + s.header + 192, tail);
    uint8_t *loader = out + s.loaderData;
    const uint64_t codeBase = base + app, dataBase = base + data;
    if (sec) {
        __builtin_memcpy(out + s.image, inputs.sec2Image.p, inputs.sec2Image.size);
        // The -1 files select gp102_sec2_acr_1 (flcn_bl_dmem_desc_v2).
        // The older loader_config_v1 has a third, overlay base. This one does not.
        const uint32_t config[] = {6, uint32_t(codeBase), uint32_t(codeBase >> 32),
                                   1280, residentCode, 0, 0, 1280, uint32_t(dataBase),
                                   uint32_t(dataBase >> 32), residentData, 1, 0x01000000};
        static_assert(32 + sizeof(config) == 84, "SEC2 v2 loader size");
        words(loader + 32, config);
    } else {
        __builtin_memcpy(out + s.image, gr.boot.p + 64, im.boot);
        __builtin_memcpy(out + app, gr.code.p, gr.code.size);
        __builtin_memcpy(out + data, gr.data.p, gr.data.size);
        // GR flcn_bl_dmem_desc_v1 after the 32 reserved/signature bytes.
        const uint32_t config[] = {0, uint32_t(codeBase), uint32_t(codeBase >> 32),
                                   0, residentCode, 0, 0, 0, uint32_t(dataBase),
                                   uint32_t(dataBase >> 32), residentData};
        words(loader + 32, config);
    }
}
} // namespace bank

static bool build(const Components &c, const BankPlacement *region, uint8_t *out, size_t bytes) {
    Image images[3]{};
    Plan p{};
    if (!out || !layout(c, images, p) || bytes != p.perCopy) return false;
    uint64_t base = 0;
    if (region) {
        // GP102 ACR stores even the exclusive end in 32 bits of 256-byte
        // units. Place the shadow first; only the second bank addresses code.
        const uint64_t maxEnd = uint64_t(UINT32_MAX) << 8;
        if (!region->shadowStart || region->shadowStart % p.perCopy ||
            region->allocationBytes != p.total || region->shadowStart > maxEnd - p.total ||
            region->shadowStart + p.total > region->memoryLimit) return false;
        base = region->shadowStart + p.perCopy;
    }
    const Bytes sources[] = {
        {reinterpret_cast<const uint8_t *>(&c), sizeof(c)}, c.loadBoot, c.load, c.unloadBoot, c.unload,
        c.descriptor, c.sec2Image, c.sec2Signature, c.fecs.boot, c.fecs.code, c.fecs.data,
        c.fecs.signature, c.gpccs.boot, c.gpccs.code, c.gpccs.data, c.gpccs.signature};
    for (Bytes b : sources) if (!bank::separate(out, bytes, b)) return false;
    __builtin_memset(out, 0, bytes);
    for (size_t i = 0; i < 3; ++i) bank::component(c, images[i], p.slots[i], i, base, out);
    bank::word(out + 3 * 24, UINT32_MAX);
    return true;
}

bool stageBank(const Components &c, uint8_t *out, size_t bytes) {
    return build(c, nullptr, out, bytes);
}

bool stagePlacedBank(const Components &c, BankPlacement region, uint8_t *out, size_t bytes) {
    return build(c, &region, out, bytes);
}
} // namespace firmware
} // namespace orchard
