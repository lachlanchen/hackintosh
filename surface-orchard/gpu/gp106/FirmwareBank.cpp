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
// Even the exclusive end has to fit in 32 bits of 256-byte units.
static bool fits(BankPlacement r, const Plan &p) {
    const uint64_t maxEnd = uint64_t(UINT32_MAX) << 8;
    return r.shadowStart && r.shadowStart % p.perCopy == 0 &&
           r.allocationBytes == p.total && r.shadowStart <= maxEnd - p.total &&
           r.shadowStart + p.total <= r.memoryLimit;
}

static bool disjoint(const Components &c, const uint8_t *out, size_t bytes) {
    const Bytes sources[] = {
        {reinterpret_cast<const uint8_t *>(&c), sizeof(c)}, c.loadBoot, c.load, c.unloadBoot, c.unload,
        c.descriptor, c.sec2Image, c.sec2Signature, c.fecs.boot, c.fecs.code, c.fecs.data,
        c.fecs.signature, c.gpccs.boot, c.gpccs.code, c.gpccs.data, c.gpccs.signature};
    for (Bytes b : sources) if (!bank::separate(out, bytes, b)) return false;
    return true;
}
} // namespace bank

static bool build(const Components &c, const BankPlacement *region, uint8_t *out, size_t bytes) {
    Image images[3]{};
    Plan p{};
    if (!out || !bank::disjoint(c, out, bytes) || !layout(c, images, p) || bytes != p.perCopy ||
        (region && !bank::fits(*region, p))) return false;
    const uint64_t base = region ? region->shadowStart + p.perCopy : 0;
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

namespace bank {
static bool vacant(Bytes blob, size_t off, size_t count) {
    if (!blob.has(off, count)) return false;
    for (size_t i = 0; i < count; ++i)
        if (blob.p[off+i]) return false;
    return true;
}

static bool production(Bytes blob, size_t at) {
    // A hash-qualified GP106 file has one distinct production signature.
    // This checks its location and the empty slot, not its authenticity.
    return blob.is(320, uint32_t(at)) && vacant(blob, 512+at, 16) &&
           !vacant(blob, 304, 16) && __builtin_memcmp(blob.p+288, blob.p+304, 16);
}

static void hs(Bytes blob, uint64_t va, uint32_t data, uint32_t dataBytes, uint32_t signatureAt,
               uint8_t *image, uint8_t *descriptor) {
    __builtin_memcpy(image, blob.p+512, blob.size-512);
    __builtin_memcpy(image+signatureAt, blob.p+304, 16);
    // Packed v1 descriptor. ctx_dma is VIRT, not SEC2's LS UCODE index.
    const uint64_t dataVA = va+data;
    const uint32_t fields[] = {
        1, uint32_t(va), uint32_t(va >> 32), 0, 256, 256, data-256, 0,
        uint32_t(dataVA), uint32_t(dataVA >> 32), dataBytes
    };
    static_assert(32 + sizeof(fields) == sizeof(Bootstrap::sec2Dmem), "v1 HS loader");
    words(descriptor+32, fields);
}
} // namespace bank

bool stageBootstrap(const Components &c, BankPlacement r, BootstrapMapping m, Bootstrap &out) {
    Image images[3]{};
    Plan p{};
    constexpr uint64_t limit = uint64_t(1) << 40;
    constexpr size_t loadSig = 14368, unloadSig = 2560;
    constexpr size_t dmem = 10496, regionId = 528;
    if (!bank::disjoint(c, reinterpret_cast<const uint8_t *>(&out), sizeof(out)) ||
        !layout(c, images, p) || !bank::fits(r, p) ||
        !m.loadVA || !m.unloadVA || m.loadVA % 4096 || m.unloadVA % 4096 ||
        m.loadVA > limit - sizeof(out.loadPages) || m.unloadVA > limit - sizeof(out.unloadPages) ||
        !(m.loadVA + sizeof(out.loadPages) <= m.unloadVA ||
          m.unloadVA + sizeof(out.unloadPages) <= m.loadVA) ||
        !bank::production(c.load, loadSig) || !bank::production(c.unload, unloadSig) ||
        !bank::vacant(c.load, 512+dmem+regionId, 72)) return false;

    __builtin_memset(&out, 0, sizeof(out));
    bank::hs(c.load, m.loadVA, dmem, 4096, loadSig, out.loadPages, out.sec2Dmem);
    bank::hs(c.unload, m.unloadVA, 2560, 256, unloadSig, out.unloadPages, out.pmuDmem);
    __builtin_memcpy(out.sec2Boot, c.loadBoot.p+512, sizeof(out.sec2Boot));
    __builtin_memcpy(out.pmuBoot, c.unloadBoot.p+512, sizeof(out.pmuBoot));
    out.sec2Start = 253u << 8;
    out.pmuStart = 256u << 8;
    // Only the load image carries a GP102 ACR v1 region descriptor.
    uint8_t *region = out.loadPages+dmem+regionId;
    bank::word(region, 1);
    const uint32_t regions[] = {
        2, uint32_t((r.shadowStart+p.perCopy) >> 8), uint32_t((r.shadowStart+p.total) >> 8),
        1, 0xf, 0xc, 2, uint32_t(r.shadowStart >> 8)
    };
    bank::words(region+12, regions);
    return true;
}
} // namespace firmware
} // namespace orchard
