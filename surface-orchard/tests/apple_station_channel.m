// Host values only. Do not create a Wi-Fi client or request a scan.
#include <assert.h>
#define main inspectAppleWiFi
#import "../tools/apple_wifi_preflight.m"
#undef main

int main(void) {
    StationChannel absent = stationChannel(nil);
    assert(!stableChannel(absent, absent) && !homeBit(absent) && !peerBands(nil));
    unsigned count = 0;
    for (NSInteger band = 0; band <= 4; ++band) {
        for (NSInteger n = -1; n <= 256; ++n) {
            StationChannel first = {band, n, kCWChannelWidth20MHz};
            BOOL low = band == kCWChannelBand2GHz && n >= 1 && n <= 14;
            BOOL high = band == kCWChannelBand5GHz && n >= 36 && n <= 165;
            assert(stableChannel(first, first) == (low || high));
            if (homeBit(first)) {
                ++count;
                assert((low && n == 6) || (high && (n == 44 || n == 149)));
                unsigned expected = n == 6 ? 1 : n == 44 ? 2 : 4;
                assert(homeBit(first) == expected);
                for (unsigned prior = 0; prior < 16; ++prior) {
                    for (unsigned now = 0; now < 16; ++now) {
                        BOOL listed = prior == now && (prior & 8) && (prior & 1) && (prior & expected);
                        assert((strstr(peerHint(first, prior, now), "Required channels listed") != NULL) == listed);
                        StationChannel wide = {band, n, kCWChannelWidth40MHz};
                        assert(!strstr(peerHint(wide, prior, now), "Required channels listed"));
                    }
                }
            } else {
                assert(!strstr(peerHint(first, 15, 15), "Required channels listed"));
            }
            assert(!stableChannel(first, absent));
            assert(!stableChannel(absent, first));
            assert(!stableChannel(first, (StationChannel){band, n+1, first.width}));
            assert(!stableChannel(first, (StationChannel){band+1, n, first.width}));
            assert(!stableChannel(first, (StationChannel){band, n, kCWChannelWidth40MHz}));
        }
    }
    assert(count == 3);
    assert(!cachedHomes(nil));
    for (unsigned i = 0; i < 65536; ++i) {
        unsigned bands = i & 15, latest = (i >> 4) & 15;
        unsigned first = (i >> 8) & 15, last = i >> 12;
        unsigned result = cachedMatches(bands, latest, first, last);
        for (unsigned bit = 1; bit <= 4; bit <<= 1) {
            BOOL present = bands == latest && first == last &&
                bands >= 8 && first >= 8 && (bands & 1) && (bands & bit) && (first & bit);
            assert(!!(result & bit) == present);
        }
        assert(result < 8);
    }
    puts("Cached 20 MHz candidates: 65536 support and cache pairs.");
    puts("Stable channel checks: 1290 combinations, 3 possible homes, 1536 width and list pairs. No Wi-Fi I/O.");
    return 0;
}
