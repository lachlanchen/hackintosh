// Host values only. Do not create a Wi-Fi client or request a scan.
#include <assert.h>
#define main inspectAppleWiFi
#import "../tools/apple_wifi_preflight.m"
#undef main

int main(void) {
#ifdef ORCHARD_HOME_36
    const unsigned bits = 5, homes = 4;
#else
    const unsigned bits = 4, homes = 3;
#endif
    const unsigned limit = 1u << bits, mask = limit - 1;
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
                assert((low && n == 6) || (high && (n == 44 || n == 149 || (homes == 4 && n == 36))));
                unsigned expected = n == 6 ? 1 : n == 44 ? 2 : n == 149 ? 4 : 16;
                assert(homeBit(first) == expected);
                for (unsigned prior = 0; prior < limit; ++prior) {
                    for (unsigned now = 0; now < limit; ++now) {
                        BOOL listed = prior == now && (prior & 8) && (prior & 1) && (prior & expected);
                        assert((strstr(peerHint(first, prior, now), "Required channels listed") != NULL) == listed);
                        assert((peerIssue(first, prior, now) == NULL) == listed);
                        StationChannel wide = {band, n, kCWChannelWidth40MHz};
                        assert(peerIssue(wide, prior, now));
                        assert(!strstr(peerHint(wide, prior, now), "Required channels listed"));
                    }
                }
            } else {
                assert(!strstr(peerHint(first, mask, mask), "Required channels listed"));
                assert(peerIssue(first, mask, mask));
            }
            assert(!stableChannel(first, absent));
            assert(!stableChannel(absent, first));
            assert(!stableChannel(first, (StationChannel){band, n+1, first.width}));
            assert(!stableChannel(first, (StationChannel){band+1, n, first.width}));
            assert(!stableChannel(first, (StationChannel){band, n, kCWChannelWidth40MHz}));
        }
    }
    assert(count == homes);
    assert(!cachedHomes(nil));
    const unsigned tuples = 1u << (bits * 4);
    for (unsigned i = 0; i < tuples; ++i) {
        unsigned bands = i & mask, latest = (i >> bits) & mask;
        unsigned first = (i >> (bits * 2)) & mask, last = i >> (bits * 3);
        unsigned result = cachedMatches(bands, latest, first, last);
        for (unsigned bit = 1; bit < limit; bit <<= 1) {
            BOOL present = bands == latest && first == last &&
                bit != 8 && (bands & 8) && (first & 8) && (bands & 1) && (bands & bit) && (first & bit);
            assert(!!(result & bit) == present);
        }
        assert(result < limit);
    }
    printf("Cached 20 MHz candidates: %u support and cache pairs.\n", tuples);
    printf("Stable channel checks: 1290 combinations, %u possible homes, %u width and list pairs. No Wi-Fi I/O.\n",
           count, 2 * count * limit * limit);
    return 0;
}
