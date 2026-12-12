// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "NativeScan.hpp"

namespace orchard::wifi {
// Host-side time accounting for a single-radio AWDL port. This component has
// no firmware calls. Serialize it with joins, scans and station power changes.
class PeerWindow {
public:
    static constexpr uint32_t slotUs=16*1024;
    struct Budget {
        uint64_t slotStartUs, homeDueUs;
        uint32_t maxStartUs, maxReturnUs;
        uint8_t home, peer;
        bool stationIdle, separateAddressVerified, timedArrivalVerified;
    };
    struct Lease {
        uint64_t token;
        uint32_t durationMs;
    };

    bool begin(const ChannelPlan &plan, const Budget &b, uint64_t now, Lease &out) {
        if (phase!=Idle || serial==UINT64_MAX || now<last || now<b.slotStartUs ||
            b.slotStartUs>UINT64_MAX-slotUs || !b.stationIdle ||
            !b.separateAddressVerified || !b.timedArrivalVerified ||
            !plan.known() || !plan.allowed(b.home) || !plan.allowed(b.peer) ||
            plan.passive(b.home) || plan.passive(b.peer) || b.home==b.peer ||
            !b.maxStartUs || !b.maxReturnUs) return false;

        const uint64_t slotEnd=b.slotStartUs+slotUs;
        const uint64_t limit=slotEnd<b.homeDueUs ? slotEnd : b.homeDueUs;
        const uint64_t reserve=uint64_t(b.maxStartUs)+b.maxReturnUs;
        if (now>=limit || limit-now<=reserve) return false;
        // MLAN wants whole milliseconds. Rounding up steals time from the AP.
        const auto duration=uint32_t((limit-now-reserve)/1000);
        if (!duration) return false;
        last=now;
        latest=now+b.maxStartUs;
        lengthUs=duration*1000;
        home=b.home;
        peer=b.peer;
        phase=Pending;
        out={++serial,duration};
        return true;
    }

    // A command response or "remain_on_channel" bit is NOT an arrival.
    // Accept only a positively timed radio transition for this exact request.
    bool arrived(uint64_t token,uint8_t channel,uint64_t at) {
        if (phase!=Pending || token!=serial) return false;
        if (channel!=peer || at<last || at>latest) {
            cancel(token,at);
            return false;
        }
        last=at;
        end=at+lengthUs;
        phase=Active;
        return true;
    }

    bool active(uint64_t token,uint8_t channel,uint64_t at) {
        if (token!=serial || phase!=Active) return false;
        if (channel!=peer || at<last || at>=end) {
            cancel(token,at);
            return false;
        }
        last=at;
        return true;
    }

    // Cancel on scan, reassociation, sleep, disconnect or elapsed dwell.
    // Expiration cannot imply that the AP channel has been restored.
    void cancel(uint64_t token,uint64_t at) {
        if (token==serial && phase!=Idle) {
            if (at>last) last=at;
            phase=Returning;
        }
    }
    bool restored(uint64_t token,uint8_t channel,uint64_t at) {
        if (phase!=Returning || token!=serial || channel!=home || at<last) return false;
        last=at;
        phase=Idle;
        return true;
    }

private:
    enum Phase { Idle, Pending, Active, Returning };
    Phase phase=Idle;
    uint64_t serial=0, last=0, latest=0, end=0;
    uint32_t lengthUs=0;
    uint8_t home=0, peer=0;
};
}
