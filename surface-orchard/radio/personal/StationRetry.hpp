// SPDX-License-Identifier: GPL-2.0-only
#pragma once

namespace orchard::wifi {
// The station queue serializes these calls. No timer initiates a join. Apple
// decides when to try again; an unrelated AP is never delayed by this one.
struct StationRetry {
    struct Entry {
        uint8_t peer[6];
        uint8_t failures;
        uint64_t failedAt;
    } entries[4]{};

    static bool same(const Entry &e,const uint8_t *peer,uint64_t now) {
        return e.failures && now>=e.failedAt && now-e.failedAt<600000 &&
               !memcmp(e.peer,peer,sizeof(e.peer));
    }
    bool waiting(const uint8_t *peer,uint64_t now) const {
        constexpr unsigned delay[]={5000,30000,120000,300000};
        for (const auto &e:entries)
            if (same(e,peer,now)) return now-e.failedAt<delay[e.failures-1];
        return false;
    }
    void fail(const uint8_t *peer,uint64_t now) {
        Entry *slot=&entries[0];
        for (auto &e:entries) {
            if (same(e,peer,now)) {
                if (e.failures<4) ++e.failures;
                e.failedAt=now;
                return;
            }
            if (!e.failures || e.failedAt<slot->failedAt) slot=&e;
        }
        memcpy(slot->peer,peer,sizeof(slot->peer));
        slot->failures=1;
        slot->failedAt=now;
    }
    void succeeded(const uint8_t *peer) {
        for (auto &e:entries) if (!memcmp(e.peer,peer,sizeof(e.peer))) e={};
    }
};
}
