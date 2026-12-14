// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "NativeScan.hpp"

namespace orchard::wifi {
// Apple's menu can outlive a partial MLAN scan. A hint may start a
// confirmation scan, never replace its result or authorize a link.
struct StationHistory {
    struct Hint {
        uint64_t seen;
        BeaconMetadata meta;
        Security mode;
    };
    static constexpr unsigned capacity=48;
    Hint slots[capacity]{};
    bool overflow=false;

    void clear() {
        memset(slots,0,sizeof(slots));
        overflow=false;
    }

    static bool recent(const Hint &h,uint64_t now) {
        return h.meta.channel && now>=h.seen && now-h.seen<60000;
    }

    void begin(const Sweep &s,uint64_t now) {
        if (overflow) clear();
        for (auto &h:slots)
            if (!recent(h,now) || !supportedBand(h.meta.channel) || s.types[h.meta.channel])
                h={};
    }

    void posted(const Beacon &b,uint64_t now) {
        if (overflow) return;
        Hint *space=nullptr;
        for (auto &h:slots) {
            if (!h.meta.channel) {
                if (!space) space=&h;
            } else if (!memcmp(h.meta.bssid,b.meta.bssid,6)) {
                // Duplicate BSSID or an unexpected change on a different
                // channel. Require new evidence rather than pick one.
                h.mode=Security::unknown;
                return;
            }
        }
        if (!space) { clear(); overflow=true; return; }
        space->seen=now;
        space->meta=b.meta;
        space->meta.ieLength=0;
        space->mode=b.security();
    }

    bool find(const ChannelPlan &plan,const ScanWindow &window,uint64_t now,
              const AirportWCL::JoinRequest &j,Beacon &out) const {
        if (overflow || !window.joinable(now) || !window.visible.channelCount) return false;
        for (const auto &h:slots) {
            if (!recent(h,now) || !plan.allowed(h.meta.channel) ||
                AirportWCL::scanChannelSelected(window.visible.channels,true,h.meta.channel) ||
                checkSelection(h.meta,h.mode,j)!=StationStep::none) continue;
            out.meta=h.meta;
            memset(out.elements,0,sizeof(out.elements));
            return true;
        }
        return false;
    }
};
static_assert(sizeof(StationHistory)<=4096,"Bound protocol-object growth");
} // namespace orchard::wifi
