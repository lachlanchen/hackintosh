// Parser-only tests. Never call IOKit or issue a real request.
#include <assert.h>
#define main diagnostic_main
#include "../tools/marvell_hci.c"
#undef main

int main(void) {
    uint8_t raw[177] = {
        9, 2, 177, 0, 2, 1, 0, 0x80, 0,
        9, 4, 0, 0, 3, 0xe0, 1, 1, 0,
        7, 5, 0x81, 3, 16, 0, 1,
        7, 5, 0x82, 2, 64, 0, 0,
        7, 5, 0x02, 2, 64, 0, 0
    };
    size_t offset = 39;
    for (uint8_t alt = 0; alt < 6; ++alt) {
        uint8_t frame[] = {
            9, 4, 1, alt, 2, 0xe0, 1, 1, 0,
            7, 5, 0x83, 1, 0, 0, 1,
            7, 5, 0x03, 1, 0, 0, 1
        };
        memcpy(raw + offset, frame, sizeof(frame));
        offset += sizeof(frame);
    }
    assert(offset == sizeof(raw) && supported(raw, offset));
    assert(!supported(NULL, offset));
    for (size_t n = 0; n < sizeof(raw); ++n) assert(!supported(raw, n));
    const uint8_t invalid[][2] = {
        {5, 2}, {9, 0}, {14, 0xff}, {18, 0}, {19, 4}, {20, 0x80},
        {20, 0x82}, {20, 0x91}, {21, 2}, {34, 0x82}, {39, 255}, {42, 1},
        {43, 3}, {44, 0}, {170, 6}, {170, 8}, {172, 0x83}, {173, 2}
    };
    for (size_t i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i) {
        uint8_t copy[sizeof(raw)];
        memcpy(copy, raw, sizeof(copy));
        copy[invalid[i][0]] = invalid[i][1];
        assert(!supported(copy, sizeof(copy)));
    }
    uint8_t reply[14] = {0x0e, 12, 1, 1, 0x10, 0, 8, 0, 0, 8, 72, 0, 0, 0};
    assert(versionReply(reply, sizeof(reply)));
    assert(!versionReply(reply, 13));
    reply[5] = 12;
    assert(!versionReply(reply, sizeof(reply)));
    reply[5] = 0;
    reply[3] = 2;
    assert(!versionReply(reply, sizeof(reply)));
    uint8_t status[] = {0x0f, 4, 0, 1, 1, 0x10};
    assert(!versionReply(status, sizeof(status)));
    assert(versionStatus(status, sizeof(status)) == 0);
    assert(beforeVersion(status, sizeof(status)));
    status[2] = 12;
    assert(versionStatus(status, sizeof(status)) == 12);
    assert(!beforeVersion(status, sizeof(status)));
    status[4] = 3;
    assert(versionStatus(status, sizeof(status)) == -1);
    assert(beforeVersion(status, sizeof(status)));
    uint8_t credit[] = {0x0f, 4, 0, 1, 0, 0};
    assert(beforeVersion(credit, sizeof(credit)) && !versionReply(credit, sizeof(credit)));
    assert(!beforeVersion(NULL, 0) && !beforeVersion(reply, sizeof(reply)));
    for (size_t n = 0; n < sizeof(status); ++n) assert(!beforeVersion(status, n));
    status[0] = 0x10;
    assert(!beforeVersion(status, sizeof(status)));
    status[0] = 0xff;
    assert(beforeVersion(status, sizeof(status)));
    status[1] = 3;
    assert(!beforeVersion(status, sizeof(status)));
    puts("Marvell USB configuration and version fixtures passed.");
    return 0;
}
