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
        const bool timely=visit.tick(op.token,at);
        if (timely && !op.remove && (cancel || !orchard_visit_quiet(owner))) visit.cancel(op.token,at);
        if (visit.waiting()) {
            const auto result=orchard_visit_drain(owner,op.request,op.remove,at);
            if (result==ORCHARD_VISIT_PENDING) return false;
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
        if (!timely || visit.missed()) state=Failed;
        else if (visit.returning() && !op.remove) {
            if (visit.remove(op.token,at,op)) return submit(at);
            state=Failed;
        }
        return false;
    }

    bool receipt(uint8_t channel,const PeerWindow::Receipt &r) {
        if (state==CheckingHome) {
            if (!orchard_visit_home(owner,home,r.deliveredUs) || !visit.heardHome(op.token,channel,r)) return false;
            state=Returned;
            return true;
        }
        if ((state!=Setting && state!=Waiting) || heardPeer || !visit.heard(op.token,channel,r))
            return false;
        heardPeer=true;
        if (state==Waiting) state=Listening;
        return true;
    }

    Phase phase() const { return state; }
    bool pending() const { return visit.waiting(); }
private:
    bool submit(uint64_t at) {
        if (!orchard_visit_submit(owner,op.request,home,at)) {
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
    bool heardPeer=false;
};
}
