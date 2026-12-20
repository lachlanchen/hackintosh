// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerWindow.hpp"
extern "C" {
#include "mlan.h"
}

namespace orchard::wifi {
// One serialized, noncopyable owner per adapter lifetime. Pending MLAN
// storage must survive cancellation, sleep and detach until callbacks drain.
class PeerVisit {
public:
    static_assert(sizeof(t_ptr)==sizeof(uint64_t), "MLAN host token must not truncate");
    struct Operation {
        mlan_ioctl_req *request;
        uint64_t token;
        bool remove;
    };
    struct Transfer {
        uint64_t visit, serial;
    };

    bool begin(const ChannelPlan &plan, const PeerWindow::Budget &budget,
               uint64_t at, Operation &out) {
        if (returnFault || pending || inFlight || !clock.begin(plan,budget,at,lease)) return false;
        issuedRemoval=false;
        create(false,out);
        return true;
    }

    bool remove(uint64_t token,uint64_t at,Operation &out) {
        if (token!=lease.token || pending || inFlight || issuedRemoval || !clock.tick(token,at)) return false;
        clock.cancel(token,at);
        if (!clock.returning()) return false;
        issuedRemoval=true;
        create(true,out);
        return true;
    }

    // The transport must preserve the original operation by value, not
    // reconstruct its identity by reading back a possibly reused pointer.
    bool complete(Operation op, mlan_status result, uint64_t at) {
        if (result==MLAN_STATUS_PENDING || !pending || op.token!=lease.token || op.request!=&request || op.remove!=issuedRemoval)
            return false;
        pending=false;
        const auto &cfg=radio.param.remain_chan;
        const uint8_t ch=op.remove ? 0 : lease.channel;
        const uint32_t ms=op.remove ? 0 : lease.durationMs;
        const bool valid=result==MLAN_STATUS_SUCCESS && !request.status_code &&
            request.reserved_1==op.token && request.bss_index==1 &&
            request.req_id==MLAN_IOCTL_RADIO_CFG && request.action==MLAN_ACT_SET &&
            request.pbuf==reinterpret_cast<t_u8 *>(&radio) && request.buf_len==sizeof(radio) &&
            request.data_read_written==sizeof(radio) && radio.sub_command==MLAN_OID_REMAIN_CHAN_CFG &&
            cfg.remove==op.remove && !cfg.status && cfg.channel==ch && cfg.remain_period==ms &&
            *reinterpret_cast<const t_u8 *>(&cfg.bandcfg)==(ch>14 ? BAND_5GHZ : BAND_2GHZ);
        if (op.remove) {
            // A failed REMOVE can leave MLAN's adapter-wide remain_on_channel
            // bit set. A frame on the AP channel alone cannot clear that state.
            returnFault=!clock.tick(op.token,at) || !valid;
            if (!returnFault) clearedAt=at;
            return !returnFault;
        }
        return clock.settled(lease,valid,at);
    }

    bool arrived(uint64_t token,uint8_t ch,uint64_t at) { return clock.arrived(token,ch,at); }
    bool heard(uint64_t token,uint8_t ch,const PeerWindow::Receipt &r) {
        return clock.heard(token,ch,r);
    }
    bool fits(uint64_t token,uint8_t ch,uint64_t at,uint32_t worstUs) {
        return !pending && !inFlight && clock.fits(token,ch,at,worstUs);
    }

    // A fit query alone cannot reserve airtime for an asynchronous transmit.
    // Retain the ticket until the transport actually returns ownership.
    bool reserve(uint64_t token,uint8_t ch,uint64_t at,uint32_t worstUs,Transfer &out) {
        if (sequence==UINT64_MAX || !fits(token,ch,at,worstUs)) return false;
        inFlight=true;
        deadline=at+worstUs; // fits() bounded the sum by the window end
        out={token,++sequence};
        return true;
    }
    bool finish(Transfer tx,bool success,uint64_t at) {
        if (!inFlight || tx.visit!=lease.token || tx.serial!=sequence) return false;
        const bool timely=tick(tx.visit,at);
        inFlight=false;
        if (!timely) return false;
        if (!success || at>deadline || clock.returning()) {
            clock.cancel(tx.visit,at);
            return false;
        }
        return true;
    }
    bool transmitting() const { return inFlight; }
    void cancel(uint64_t token,uint64_t at) {
        if (tick(token,at)) clock.cancel(token,at);
    }
    bool tick(uint64_t token,uint64_t at) {
        if (returnFault) return false;
        if (token==lease.token && inFlight && at>deadline)
            clock.cancel(token,deadline);
        return clock.tick(token,at);
    }
    bool restored(uint64_t token,uint8_t ch,uint64_t at) {
        return issuedRemoval && !returnFault && !pending && !inFlight && at>clearedAt &&
            clock.restored(token,ch,at);
    }
    bool heardHome(uint64_t token,uint8_t ch,const PeerWindow::Receipt &r) {
        if (!issuedRemoval || pending || inFlight || !tick(token,r.deliveredUs)) return false;
        return r.after(clearedAt) && clock.restored(token,ch,r.deliveredUs);
    }
    bool waiting() const { return pending; }
    uint64_t dispatchLimit(const Operation &op) const {
        if (!pending || op.request!=&request || op.remove!=issuedRemoval) return 0;
        return clock.dispatchLimit(op.token,op.remove);
    }
    bool returning() const { return !returnFault && clock.returning(); }
    bool missed() const { return returnFault || clock.missed(); }

private:
    void create(bool remove,Operation &out) {
        // Aggregate assignment may clear only the union's first member.
        // REMOVE must never inherit the SET channel, band or period.
        __builtin_memset(&radio,0,sizeof(radio));
        radio.sub_command=MLAN_OID_REMAIN_CHAN_CFG;
        auto &cfg=radio.param.remain_chan;
        cfg.remove=remove;
        if (!remove) {
            cfg.channel=lease.channel;
            cfg.bandcfg.chanBand=lease.channel>14 ? BAND_5GHZ : BAND_2GHZ;
            cfg.remain_period=lease.durationMs;
        }
        __builtin_memset(&request,0,sizeof(request));
        request.req_id=MLAN_IOCTL_RADIO_CFG;
        request.action=MLAN_ACT_SET;
        request.bss_index=1;
        request.reserved_1=lease.token;
        request.pbuf=reinterpret_cast<t_u8 *>(&radio);
        request.buf_len=sizeof(radio);
        pending=true;
        out={&request,lease.token,remove};
    }

    PeerWindow clock;
    PeerWindow::Lease lease{};
    mlan_ds_radio_cfg radio{};
    mlan_ioctl_req request{};
    bool pending=false, issuedRemoval=false, returnFault=false;
    bool inFlight=false;
    uint64_t sequence=0,deadline=0,clearedAt=0;
};
}
