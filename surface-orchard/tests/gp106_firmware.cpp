#include "../gpu/gp106/Firmware.hpp"
#include <cassert>
#include <cstdio>
#include <utility>
#include <vector>

using namespace orchard::firmware;

static bool layout(const Bytes *b, Plan &p) {
    Image images[3]{};
    return acr(b[0], b[1], false) && acr(b[2], b[3], true) &&
        sec2(b[4], b[5], b[6], images[0]) &&
        graphics(Falcon::fecs, b[7], b[8], b[9], b[10], images[1]) &&
        graphics(Falcon::gpccs, b[11], b[12], b[13], b[14], images[2]) &&
        plan(images, p);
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
    if (std::getchar() != EOF || std::ferror(stdin) || !layout(files, p)) return 2;
    for (Bytes &file : files) {
        --file.size;
        if (layout(files, p)) return 3;
        ++file.size;
    }
    for (const auto &pair : {std::make_pair(0, 2), std::make_pair(7, 11),
                             std::make_pair(10, 14), std::make_pair(6, 10)}) {
        std::swap(files[pair.first], files[pair.second]);
        if (layout(files, p)) return 3;
        std::swap(files[pair.first], files[pair.second]);
    }
    for (const Slot &s : p.slots)
        std::printf("%u %u %u\n", s.header, s.image, s.loaderData);
    std::printf("%u %u %u\n", p.used, p.perCopy, p.total);
}
