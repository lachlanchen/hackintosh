#include "../gpu/gp106/FirmwareBank.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

using namespace orchard::firmware;

static Components inputs(const Bytes (&b)[15]) {
    return {b[0], b[1], b[2], b[3], b[4], b[5], b[6],
            {b[7], b[8], b[9], b[10]}, {b[11], b[12], b[13], b[14]}};
}

static void selftest() {
    uint8_t raw[] = {0, 0xde, 0x10, 0, 0};
    Bytes bytes{raw + 1, 4}, empty{nullptr, 4};
    assert(bytes.is(0, 0x10de) && !bytes.is(1, 0) && !empty.is(0, 0));
    assert(!bytes.has(SIZE_MAX, 4) && !bytes.has(1, SIZE_MAX));
    assert(!acr(bytes, bytes, false));
    Image images[3] = {{Falcon::sec2, 512, 21248, 87808},
                       {Falcon::fecs, 256, 20992, 2304},
                       {Falcon::gpccs, 256, 13312, 2048}};
    Plan p{};
    assert(plan(images, p));
    assert(p.used == 155136 && p.perCopy == 262144 && p.total == 524288);
    assert(p.slots[0].header == 768 && p.slots[1].image == 114688);
    assert(p.slots[2].loaderData == 154880);
    for (uint32_t bad : {0u, 255u, 257u, 262144u, 0xffffff00u, UINT32_MAX}) {
        images[2].data = bad;
        assert(!plan(images, p) && p.used == 155136);
    }
    images[2] = images[1];
    assert(!plan(images, p) && p.slots[2].loaderData == 154880);
}

#ifdef ORCHARD_HS_REFERENCE
extern "C" void orchard_hs_reference(const uint8_t *boot, const uint8_t *image, unsigned unload,
                                      uint64_t va, uint64_t shadow, uint8_t *pages, uint8_t *loader,
                                      uint8_t *record, uint32_t *start);
#endif

static void verifyBootstrap(const Components &c, BankPlacement region) {
    const uint64_t top = UINT64_C(1) << 40, high = UINT64_C(1) << 32;
    const BootstrapMapping mappings[] = {
        {4096, 24576}, {high-4096, high+16384}, {high+4096, high}, {top-24576, top-4096}
    };
    Bootstrap out{};
    for (BootstrapMapping m : mappings) {
        std::memset(&out, 0x7a, sizeof(out));
        assert(stageBootstrap(c, region, m, out));
        assert(out.sec2Start==0xfd00 && out.pmuStart==0x10000);
        assert(!std::memcmp(out.sec2Boot, c.loadBoot.p+512, 512));
        assert(!std::memcmp(out.pmuBoot, c.unloadBoot.p+512, 512));
        assert(!std::memcmp(out.loadPages+14368, c.load.p+304, 16));
        assert(!std::memcmp(out.unloadPages+2560, c.unload.p+304, 16));
        assert((Bytes{out.loadPages,sizeof(out.loadPages)}.is(10496+544,(region.shadowStart+262144)>>8)));
        assert((Bytes{out.loadPages,sizeof(out.loadPages)}.is(10496+568,region.shadowStart>>8)));
#ifdef ORCHARD_HS_REFERENCE
        Bootstrap expected{};
        orchard_hs_reference(c.loadBoot.p, c.load.p, 0, m.loadVA, region.shadowStart,
                             expected.loadPages, expected.sec2Boot, expected.sec2Dmem, &expected.sec2Start);
        orchard_hs_reference(c.unloadBoot.p, c.unload.p, 1, m.unloadVA, region.shadowStart,
                             expected.unloadPages, expected.pmuBoot, expected.pmuDmem, &expected.pmuStart);
        assert(!std::memcmp(&out, &expected, sizeof(expected)));
#endif
    }
}

static void rejectBootstrap(Bytes (&files)[15]) {
    const uint64_t top = UINT64_C(1) << 40;
    const BankPlacement region{0x40000, 0x80000, 0x100000};
    const BootstrapMapping good{4096, 24576};
    const BootstrapMapping invalid[] = {
        {0,32768}, {4096,0}, {4097,32768}, {4096,32767}, {4096,4096}, {4096,20480},
        {top-16384,4096}, {4096,top}, {UINT64_MAX-4095,4096}, {4096,UINT64_MAX-4095}
    };
    Bootstrap out{};
    std::memset(&out, 0x6a, sizeof(out));
    Bootstrap original=out;
    unsigned rejected = 0;
    auto reject = [&](const Components &c, BankPlacement r, BootstrapMapping m) {
        assert(!stageBootstrap(c, r, m, out));
        assert(!std::memcmp(&out, &original, sizeof(out)));
        ++rejected;
    };
    const Components base = inputs(files);
    for (auto m : invalid) reject(base,region,m);
    reject(base, {0, 0x80000, top}, good);
    reject(base, {0x40000, 0x80000, 0xbffff}, good);
    reject(base, {top-0x80000, 0x80000, top}, good);
    for (Bytes &f : files) {
        const Bytes saved=f;
        f.p=out.loadPages;
        reject(inputs(files),region,good);
        f=saved;
        --f.size;
        reject(inputs(files),region,good);
        f=saved;
    }
    for (unsigned i : {1u,3u}) {
        const Bytes saved=files[i];
        std::vector<uint8_t> copy(saved.p,saved.p+saved.size);
        files[i].p=copy.data();
        for (unsigned start : {272u,320u,356u,512u+(i==1 ? 14368u : 2560u)}) {
            const unsigned n=start>512 ? 16 : 8;
            for (unsigned j=start; j<start+n; ++j) {
                copy[j]^=1;
                reject(inputs(files),region,good);
                copy[j]^=1;
            }
        }
        std::memset(copy.data()+304,0,16);
        reject(inputs(files),region,good);
        std::memcpy(copy.data()+304,copy.data()+288,16);
        reject(inputs(files),region,good);
        files[i]=saved;
    }
    auto overlap=base;
    overlap.load.p=reinterpret_cast<const uint8_t *>(&out)+sizeof(out)-1;
    reject(overlap,region,good);
    std::vector<uint8_t> copy(base.load.p,base.load.p+base.load.size);
    overlap.load.p=copy.data();
    for (unsigned i=0;i<72;++i) {
        auto &v=copy[512+10496+528+i];
        v^=1;
        reject(overlap,region,good);
        v^=1;
    }
    assert(rejected==200);
}

static bool placements(const Components &c, const Plan &p, const std::vector<uint8_t> &relative) {
    const uint64_t boundary = UINT64_C(1) << 32;
    const uint64_t top = UINT64_C(1) << 40;
    std::vector<uint8_t> scratch(p.perCopy + 2, 0x5a);
    uint8_t *out = scratch.data() + 1;
    const BankPlacement invalid[] = {
        {0, p.total, boundary}, {1, p.total, boundary}, {p.perCopy, p.total-1, boundary},
        {p.perCopy, p.total+1, boundary}, {p.perCopy, p.total, p.perCopy+p.total-1},
        {top-p.total, p.total, top}, {UINT64_MAX-p.perCopy+1, p.total, UINT64_MAX}
    };
    for (auto region : invalid) {
        if (stagePlacedBank(c, region, out, p.perCopy) ||
            !std::all_of(scratch.begin(),scratch.end(),[](uint8_t x){return x==0x5a;})) return false;
    }
    const uint64_t starts[] = {p.perCopy, boundary-p.perCopy, boundary, top-p.total-p.perCopy};
    for (uint64_t shadow : starts) {
        const BankPlacement region = {shadow, p.total, shadow+p.total};
        verifyBootstrap(c, region);
        if (!stagePlacedBank(c, region, out, p.perCopy)) return false;
        // Derive the expected 64-bit fields from the independent Python
        // reference. No other bytes (including signatures) may change.
        std::vector<uint8_t> expected(relative);
        for (const Slot &s : p.slots) for (unsigned offset : {36u,64u}) {
            uint8_t *target = expected.data()+s.loaderData+offset;
            uint64_t value;
            std::memcpy(&value, target, sizeof(value));
            if (value < s.image || value >= s.loaderData) return false;
            value += region.memoryLimit - p.perCopy;
            std::memcpy(target, &value, sizeof(value));
        }
        if (std::memcmp(out,expected.data(),p.perCopy) ||
            scratch.front()!=0x5a || scratch.back()!=0x5a) return false;
    }
    return true;
}

#ifdef ORCHARD_ACR_SPACE
#include "gp106_mapped_firmware.inc"
#endif
#ifdef ORCHARD_ACR_DMA
#include "gp106_acr_dma.inc"
#endif
#ifdef ORCHARD_FALCON_BOOT
#include "gp106_falcon_boot.inc"
#endif
#ifdef ORCHARD_FALCON_WINDOW
#include "gp106_falcon_window.inc"
#endif
#ifdef ORCHARD_FECS_WINDOW
#include "gp106_graphics_window.inc"
#endif
#ifdef ORCHARD_BOUND_WINDOW
#include "gp106_bound_window.inc"
#endif
#ifdef ORCHARD_QUEUE_WINDOW
#include "gp106_queue_window.inc"
#endif
#ifdef ORCHARD_UPLOAD_WINDOW
#include "gp106_upload_window.inc"
#endif
#ifdef ORCHARD_TRAINING_WINDOW
#include "gp106_training_window.inc"
#endif
#ifdef ORCHARD_CARD_WINDOW
#include "gp106_card_window.inc"
#endif

int main(int argc, char **) {
    selftest();
    if (argc == 1) return 0;
    // Same in-memory bytes as the host-side digest check. Never reopen a path.
    std::vector<uint8_t> payloads[15];
    Bytes files[15];
    for (size_t i = 0; i < 15; ++i) {
        uint8_t prefix[4];
        if (std::fread(prefix, 1, 4, stdin) != 4) return 2;
        size_t size = 0;
        for (int k = 3; k >= 0; --k) size = size * 256 + prefix[k];
        if (!size || size > 131072) return 2;
        payloads[i].resize(size);
        if (std::fread(payloads[i].data(), 1, size, stdin) != size) return 2;
        files[i] = {payloads[i].data(), size};
    }
#ifdef ORCHARD_BOUND_WINDOW
    if (!windowtest::readTables()) return 2;
#endif
    Plan p{};
    Image images[3]{};
    if (!layout(inputs(files), images, p)) return 2;
    std::vector<uint8_t> expected(p.perCopy);
    if (std::fread(expected.data(), 1, expected.size(), stdin) != expected.size() ||
        std::getchar() != EOF || std::ferror(stdin)) return 2;
    std::vector<uint8_t> scratch(p.perCopy + 2, 0xa5);
    uint8_t *out = scratch.data() + 1;
    auto rejected = [&](const Components &c, size_t bytes) {
        return !stageBank(c, out, bytes) &&
               std::all_of(scratch.begin(), scratch.end(), [](uint8_t x){ return x == 0xa5; });
    };
    if (!rejected(inputs(files), p.perCopy - 1) || !rejected(inputs(files), p.perCopy + 1) ||
        stageBank(inputs(files), nullptr, p.perCopy)) return 3;
    auto overlap = inputs(files);
    overlap.sec2Image.p = out + 256;
    if (!rejected(overlap, p.perCopy)) return 3;
    for (Bytes &file : files) {
        --file.size;
        if (!rejected(inputs(files), p.perCopy)) return 3;
        ++file.size;
    }
    for (const auto &pair : {std::make_pair(0, 2), std::make_pair(7, 11),
                             std::make_pair(10, 14), std::make_pair(6, 10)}) {
        std::swap(files[pair.first], files[pair.second]);
        if (!rejected(inputs(files), p.perCopy)) return 3;
        std::swap(files[pair.first], files[pair.second]);
    }
    if (!stageBank(inputs(files), out, p.perCopy) || scratch.front() != 0xa5 || scratch.back() != 0xa5 ||
        std::memcmp(out, expected.data(), p.perCopy)) return 4;
    if (!placements(inputs(files),p,expected)) return 5;
#ifdef ORCHARD_ACR_SPACE
    verifyMapped(inputs(files),p,expected);
#endif
#ifdef ORCHARD_ACR_DMA
    verifyDMA(inputs(files));
#endif
#ifdef ORCHARD_FALCON_BOOT
    verifyController(inputs(files));
#endif
#ifdef ORCHARD_FALCON_WINDOW
    verifyWindows(inputs(files));
#endif
#ifdef ORCHARD_FECS_WINDOW
    verifyGraphics(inputs(files));
#endif
#ifdef ORCHARD_BOUND_WINDOW
    windowtest::verifyBound(inputs(files));
#endif
#if defined(ORCHARD_QUEUE_WINDOW) && !defined(ORCHARD_UPLOAD_WINDOW)
    windowtest::verifyQueuedWindow(inputs(files));
#endif
#ifdef ORCHARD_TRAINING_WINDOW
    windowtest::verifyTrainingWindow(inputs(files));
#endif
#ifdef ORCHARD_CARD_WINDOW
    windowtest::verifyCardWindow(inputs(files));
#endif
    rejectBootstrap(files);
#ifdef ORCHARD_HS_REFERENCE
    std::puts("Matched 25760 bytes against upstream SEC2 load + PMU unload at 16 placement pairs.");
    std::puts("Rejected 200 invalid HS input, buffer, signature-slot or placement cases without output changes.");
#endif
    for (const Slot &s : p.slots)
        std::printf("%u %u %u\n", s.header, s.image, s.loaderData);
    std::printf("%u %u %u\n", p.used, p.perCopy, p.total);
}
