#include "../gpu/gp106/FirmwareBank.hpp"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstring>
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
    for (const Slot &s : p.slots)
        std::printf("%u %u %u\n", s.header, s.image, s.loaderData);
    std::printf("%u %u %u\n", p.used, p.perCopy, p.total);
}
