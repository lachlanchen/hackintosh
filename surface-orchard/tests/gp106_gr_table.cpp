#include "../gpu/gp106/GrTable.hpp"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace orchard::gr;

int main(int argc, char **argv) {
    if (argc == 1) {
        uint8_t bytes[] = {0, 0xc0,0xc1,0,0x0d, 0x78,0x56,0x34,0x12, 4,3,2,1};
        Entry out{};
        assert(decode(Kind::method, bytes+1, 8, 0, out));
        assert(out.kind == Kind::method && out.objectClass == 0xc1c0 &&
               out.address == 0x3400 && out.value == 0x12345678);
        assert(decode(Kind::bundle, bytes+1, 8, 0, out) && out.address == 0x0d00c1c0);
        assert(decode(Kind::context, bytes+1, 12, 0, out) &&
               out.index == 0x12345678 && out.value == 0x01020304);
        assert(!decode(Kind::context, bytes+1, 11, 0, out));
        assert(!decode(Kind::context, bytes+1, 12, SIZE_MAX, out));
        assert(!decode(static_cast<Kind>(99), bytes, 12, 0, out));
        assert(!decode(Kind::bundle, nullptr, 8, 0, out));
        bytes[1] = 1;
        assert(!decode(Kind::noncontext, bytes+1, 8, 0, out));
        bytes[1] = bytes[2] = 0;
        assert(!decode(Kind::method, bytes+1, 8, 0, out));
        assert(out.kind == Kind::context && out.index == 0x12345678);
        return 0;
    }
    if (argc != 2 || argv[1][0] < '0' || argv[1][0] > '3' || argv[1][1]) return 2;
    const auto kind = static_cast<Kind>(argv[1][0]-'0');
    std::vector<uint8_t> data;
    for (int c; (c = getchar()) != EOF;) {
        if (data.size() == 65536) return 2;
        data.push_back(static_cast<uint8_t>(c));
    }
    if (ferror(stdin) || data.empty() || data.size() % stride(kind)) return 2;
    for (size_t i = 0; i < data.size()/stride(kind); ++i) {
        Entry e{};
        if (!decode(kind, data.data(), data.size(), i, e)) return 2;
        std::printf("%u %u %u %u\n", e.address, e.value, e.index, e.objectClass);
    }
}
