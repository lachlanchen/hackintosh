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
        uint8_t channel=0;
    };
    // A bounded, independently dated receive event on the local clock.
    // Not a packet's sender timestamp or the time the host dequeued it.
    struct Receipt {
        uint64_t earliestUs, latestUs, deliveredUs;

        bool after(uint64_t fence) const {
            return fence<earliestUs && earliestUs<=latestUs && latestUs<=deliveredUs;
        }
    };

    PeerWindow() = default;
    PeerWindow(const PeerWindow &)=delete;
    PeerWindow &operator=(const PeerWindow &)=delete;

    bool begin(const ChannelPlan &plan, const Budget &b, uint64_t now, Lease &out) {
        if (phase!=Idle || serial==UINT64_MAX || now<last || now<b.slotStartUs ||
            b.slotStartUs>UINT64_MAX-slotUs || !b.stationIdle ||
            !b.separateAddressVerified || !b.timedArrivalVerified ||
            !plan.known() || !plan.allowed(b.home) || !plan.allowed(b.peer) ||
            plan.passive(b.home) || plan.passive(b.peer) || b.home==b.peer ||
            (b.peer!=6 && b.peer!=44 && b.peer!=149) ||
            !b.maxStartUs || !b.maxReturnUs) return false;

        const uint64_t slotEnd=b.slotStartUs+slotUs;
        const uint64_t limit=slotEnd<b.homeDueUs ? slotEnd : b.homeDueUs;
        const uint64_t reserve=uint64_t(b.maxStartUs)+b.maxReturnUs;
        if (now>=limit || limit-now<=reserve) return false;
        // MLAN wants whole milliseconds. Rounding up steals time from the AP.
        const auto duration=uint32_t((limit-now-reserve)/1000);
        if (!duration) return false;
        issued=last=now;
        latest=now+b.maxStartUs;
        lengthUs=duration*1000;
        returnUs=b.maxReturnUs;
        home=b.home;
        peer=b.peer;
        completed=accepted=false;
        phase=Pending;
        out={++serial,duration,peer};
        return true;
    }

    // Only the SET completion releases the request. Even a successful
    // completion after cancellation must drain before reusing the radio.
    bool settled(const Lease &l,bool success,uint64_t at) {
        if (l.token!=serial || completed || !tick(l.token,at)) return false;
        completed=true;
        if (!success || l.channel!=peer || l.durationMs!=lengthUs/1000 || phase==Returning) {
            cancel(l.token,at);
            return false;
        }
        accepted=true;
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

    // A frame proves occupancy, not the instant of transition. The firmware
    // could have started the dwell at SET submission, even when the frame
    // reached the host after completion. Never grant that elapsed time again.
    bool heard(uint64_t token,uint8_t channel,const Receipt &r) {
        if (phase!=Pending || token!=serial) return false;
        const uint64_t cutoff=issued+lengthUs;
        if (!tick(token,r.deliveredUs)) return false;
        if (phase!=Pending || channel!=peer || !r.after(issued) || r.deliveredUs>=cutoff) {
            cancel(token,r.deliveredUs);
            if (returnBy>cutoff+returnUs) returnBy=cutoff+returnUs;
            if (last>returnBy) phase=Missed;
            return false;
        }
        end=cutoff;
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
        return accepted;
    }

    // Worst case includes queueing, transmission, retries and clock error.
    bool fits(uint64_t token,uint8_t channel,uint64_t at,uint32_t worstUs) {
        return active(token,channel,at) && worstUs && worstUs<=end-at;
    }

    // Cancel on scan, reassociation, sleep, disconnect or elapsed dwell.
    // Expiration cannot imply that the AP channel has been restored.
    void cancel(uint64_t token,uint64_t at) {
        if (token!=serial || phase==Idle || phase==Missed) return;
        if (at>last) last=at;
        if (phase!=Returning) {
            // The owner must act by the end of the planned phase, even
            // when the timer runs late. A second cancel cannot buy time.
            const uint64_t bound=phase==Pending ? latest : end;
            returnBy=(last<bound ? last : bound)+returnUs;
            phase=Returning;
        }
        if (last>returnBy) phase=Missed;
    }
    bool restored(uint64_t token,uint8_t channel,uint64_t at) {
        if (phase!=Returning || token!=serial || at<last) return false;
        last=at;
        if (at>returnBy) { phase=Missed; return false; }
        if (channel!=home || !completed) return false;
        phase=Idle;
        return true;
    }

    // A caller needs a timer even if the firmware never sends another
    // event. No recovery or new peer lease after a missed return bound.
    bool tick(uint64_t token,uint64_t at) {
        if (token!=serial || phase==Idle || phase==Missed) return false;
        if (at<last) { phase=Missed; return false; }
        last=at;
        if ((phase==Pending && at>latest) || (phase==Active && at>=end) || phase==Returning)
            cancel(token,at);
        return phase!=Missed;
    }
    bool returning() const { return phase==Returning; }
    bool missed() const { return phase==Missed; }
    uint64_t dispatchLimit(uint64_t token,bool remove) const {
        if (token!=serial) return 0;
        if (remove) return phase==Returning ? returnBy : 0;
        return phase==Pending ? latest : 0;
    }

private:
    enum Phase { Idle, Pending, Active, Returning, Missed };
    Phase phase=Idle;
    uint64_t serial=0, issued=0, last=0, latest=0, end=0, returnBy=0;
    uint32_t lengthUs=0, returnUs=0;
    uint8_t home=0, peer=0;
    bool completed=false, accepted=false;
};
}
