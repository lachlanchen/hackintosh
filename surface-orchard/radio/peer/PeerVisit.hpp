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

    bool begin(const ChannelPlan &plan, const PeerWindow::Budget &budget,
               uint64_t at, Operation &out) {
        if (pending || !clock.begin(plan,budget,at,lease)) return false;
        issuedRemoval=false;
        create(false,out);
        return true;
    }

    bool remove(uint64_t token,uint64_t at,Operation &out) {
        if (token!=lease.token || pending || issuedRemoval || !clock.tick(token,at)) return false;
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
        if (op.remove) return clock.tick(op.token,at) && valid;
        return clock.settled(lease,valid,at);
    }

    bool arrived(uint64_t token,uint8_t ch,uint64_t at) { return clock.arrived(token,ch,at); }
    bool fits(uint64_t token,uint8_t ch,uint64_t at,uint32_t worstUs) {
        return !pending && clock.fits(token,ch,at,worstUs);
    }
    void cancel(uint64_t token,uint64_t at) { clock.cancel(token,at); }
    bool tick(uint64_t token,uint64_t at) { return clock.tick(token,at); }
    bool restored(uint64_t token,uint8_t ch,uint64_t at) {
        return !pending && clock.restored(token,ch,at);
    }
    bool waiting() const { return pending; }
    bool returning() const { return clock.returning(); }
    bool missed() const { return clock.missed(); }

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
    bool pending=false, issuedRemoval=false;
};
}
