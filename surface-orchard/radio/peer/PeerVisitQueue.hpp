// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerVisit.hpp"
extern "C" {
#include "PeerVisitWire.h"
}

namespace orchard::wifi {
// One receive-only visit. The host supplies a verified regulatory plan,
// local receipt bounds and a deadline on the worker's monotonic clock.
// Keep this owner alive until both transport cells have drained.
class PeerVisitQueue {
public:
    enum Phase { Idle, Setting, Waiting, Listening, Removing, CheckingHome, Returned, Failed };

    bool begin(void *adapter,const ChannelPlan &plan,const PeerWindow::Budget &b,uint64_t at) {
        if (!adapter || state!=Idle || !visit.begin(plan,b,at,op)) return false;
        owner=adapter;
        home=b.home;
        return submit(at);
    }

    // True means the worker must dispatch an enqueued command. A timeout
    // cannot recycle a pending IOCTL, even after the return budget expires.
    bool poll(void *adapter,uint64_t at,bool cancel=false) {
        if (adapter!=owner || state==Idle || state==Returned || state==Failed) return false;
        t_u64 current=at;
        if (!orchard_visit_now(owner,&current)) current=0;
        bool timely=visit.tick(op.token,current);
        at=current;
        if (timely && !op.remove && (cancel || !orchard_visit_quiet(owner))) visit.cancel(op.token,at);
        if (visit.waiting()) {
            const auto result=orchard_visit_drain(owner,op.request,op.remove,&current);
            if (result==ORCHARD_VISIT_PENDING) return false;
            at=current;
            timely=timely && visit.tick(op.token,at);
            const bool confirmed=result==ORCHARD_VISIT_CONFIRMED;
            const bool accepted=visit.complete(op,confirmed ? MLAN_STATUS_SUCCESS : MLAN_STATUS_FAILURE,at);
            if (!timely || !confirmed || (!accepted && (op.remove || !visit.returning()))) {
                state=Failed;
                return false;
            }
            if (op.remove) {
                state=CheckingHome;
                return false;
            }
            state=heardPeer ? Listening : Waiting;
        }
        if (!timely || visit.missed() || orchard_visit_expired(owner)) state=Failed;
        else if (visit.returning() && !op.remove) {
            if (visit.remove(op.token,at,op)) return submit(at);
            state=Failed;
        }
        return false;
    }

    bool receipt(uint8_t channel,const PeerWindow::Receipt &r) {
        const bool returning=state==CheckingHome;
        if (!returning && ((state!=Setting && state!=Waiting) || heardPeer)) return false;
        t_u64 consumed=r.deliveredUs;
        if (!r.after(0) || !orchard_visit_receipt(owner,home,returning,r.earliestUs,&consumed)) return false;
        // Charge processing latency too. Never move a radio evidence interval forward.
        const PeerWindow::Receipt checked{r.earliestUs,r.latestUs,consumed};
        if (returning) {
            if (!visit.heardHome(op.token,channel,checked)) return false;
            state=Returned;
            return true;
        }
        if (!visit.heard(op.token,channel,checked)) return false;
        heardPeer=true;
        if (state==Waiting) state=Listening;
        return true;
    }

    // A sequence advertises possible overlap. Only expose the hint after
    // independent return evidence; never use it to authorize a transmission.
    bool observe(orchard_visit_evidence *evidence) {
        const bool returning=state==CheckingHome && lastEdge.generation;
        orchard_visit_notice n{};
        if ((!returning && state!=Waiting) || !orchard_visit_observe(owner,op.token,evidence,&n) ||
            n.returning!=returning || (returning && !consistent(n.edge)) ||
            !receipt(n.channel,{n.early_us,n.late_us,n.consumed_us})) return false;
        if (returning) measuredReturn=true;
        else {
            lastEdge=n.edge;
            advertised=n.advertised_home;
        }
        return true;
    }
    uint16_t advertisedHome() const { return state==Returned && measuredReturn ? advertised : 0; }

    Phase phase() const { return state; }
    bool pending() const { return visit.waiting(); }
private:
    // Even two internally plausible pairs can straddle a clock reset.
    // Compare elapsed intervals between the two innermost latches.
    bool consistent(const orchard_visit_edge &b) const {
        const auto &a=lastEdge;
        if (b.generation!=a.generation || b.serial<=a.serial || b.period_ns!=a.period_ns || a.ppm!=b.ppm ||
            a.high_ns>=b.low_ns || a.after_ns>=b.before_ns || b.high_ns-a.low_ns>131072000) return false;
        const uint64_t least=(b.low_ns-a.high_ns)*(1000000-a.ppm)/1000000;
        const uint64_t most=((b.high_ns-a.low_ns)*(1000000+a.ppm)+999999)/1000000;
        return least<=b.after_ns-a.before_ns && most>=b.before_ns-a.after_ns;
    }

    bool submit(uint64_t at) {
        if (!orchard_visit_submit(owner,op.request,home,at,visit.dispatchLimit(op))) {
            visit.complete(op,MLAN_STATUS_FAILURE,at);
            state=Failed;
            return false;
        }
        state=op.remove ? Removing : Setting;
        return true;
    }

    PeerVisit visit;
    PeerVisit::Operation op{};
    void *owner=nullptr;
    Phase state=Idle;
    uint8_t home=0;
    orchard_visit_edge lastEdge{};
    uint16_t advertised=0;
    bool heardPeer=false,measuredReturn=false;
};
}
