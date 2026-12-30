// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerLocalChannels.h"
#ifdef ORCHARD_PEER_FOLLOW
#include "PeerFollow.h"
#endif
#if !defined(ORCHARD_PEER_SETUP) || !defined(ORCHARD_PEER_IDLE_QUERY)
#error "Only for the reviewed idle peer interface"
#endif

// 24G720 has a separate, zero-initialized path for the manager's own
// configure() requests. Neither a version word nor one of these records
// authorizes a radio command, a network change, or a synchronization grant.
static_assert(sizeof(apple80211_awdl_sync_params)==24 &&
    __builtin_offsetof(apple80211_awdl_sync_params,synchronization_frame_period)==16 &&
    __builtin_offsetof(apple80211_awdl_sync_params,reserved)==20);
static_assert(sizeof(apple80211_awdl_sync_channel_sequence)==OrchardSequenceBytes &&
    __builtin_offsetof(apple80211_awdl_sync_channel_sequence,version)==0);
static_assert(sizeof(apple80211_awdl_bssid)==16 && __builtin_offsetof(apple80211_awdl_bssid,bssid)==4 &&
              __builtin_offsetof(apple80211_awdl_bssid,unk_mac)==10);
static_assert(sizeof(apple80211_awdl_election_id)==8 && __builtin_offsetof(apple80211_awdl_election_id,election_id)==4);
static_assert(sizeof(apple80211_awdl_election_metric)==12 &&
              __builtin_offsetof(apple80211_awdl_election_metric,explicitValue)==8);
static_assert(sizeof(apple80211_awdl_election_rssi_thresholds)==20 &&
              __builtin_offsetof(apple80211_awdl_election_rssi_thresholds,levels)==4);
static_assert(sizeof(apple80211_awdl_min_rate)==8 && __builtin_offsetof(apple80211_awdl_min_rate,min_rate)==4);
static_assert(sizeof(apple80211_awdl_af_tx_mode)==8 && __builtin_offsetof(apple80211_awdl_af_tx_mode,mode)==4);
static_assert(sizeof(apple80211_awdl_cap)==5 && __builtin_offsetof(apple80211_awdl_cap,cap)==4);
static_assert(sizeof(apple80211_awdl_sync_state)==24 && __builtin_offsetof(apple80211_awdl_sync_state,master)==8 &&
              __builtin_offsetof(apple80211_awdl_sync_state,mode)==16);
static_assert(sizeof(apple80211_awdl_master_channel)==8 && sizeof(apple80211_awdl_presence_mode)==8);

// Per named port, under its Wi-Fi gate. These are local preferences,
// not a report about a remote peer or about the radio's tuned channel.
struct OrchardPeerSetup {
    enum Field : unsigned {
        cluster=1, identity=2, weight=4, home=8, rssi=16, rate=32, presence=64, root=128,
        timing=256, sequence=512
    };
    enum Event : uint32_t {
        complete=1024, requested=2048, disabled=4096, refused=8192, readBack=16384
    };
#ifdef ORCHARD_PEER_INTENT
#if !defined(ORCHARD_PEER_TRY_SESSION) || !defined(ORCHARD_TX_OVERLAP)
#error "Delayed discovery requires the bounded station gate and overlap build"
#endif
    // Private gate operation, disjoint from the 15-bit history. Never a
    // firmware command, a user argument, or a bit read from that history.
    static constexpr uint32_t listenOnce=0x80000000u;
#endif
    unsigned fields=0;
#ifdef ORCHARD_PEER_FOLLOW
    orchard_follow_source selected{};
    bool select(const apple80211_awdl_sync_state &r,const orchard_follow_source &from) {
        if (!from.probe || !from.confirmed_ns || !(fields&home) || !(fields&identity) ||
            !channel || r.state!=1 || !r.mode || r.mode>255 || r.reserved ||
            r.padding[0] || r.padding[1] || __builtin_memcmp(r.master,from.master,6)) return false;
        mode=r.mode;
        selected=from;
        fields|=root;
        return true;
    }
    bool plan(const orchard_follow_source &from,orchard_follow_plan &v) const {
        if (!selected.probe || selected.probe!=from.probe || selected.confirmed_ns!=from.confirmed_ns ||
            __builtin_memcmp(selected.master,from.master,6) || !configured() ||
            !(fields&timing) || !(fields&sequence) || !period || !mode || mode>255 ||
            !channel || channel>165) return false;
        v.source=from;
        v.mode=uint8_t(mode);
        v.channel=uint8_t(channel);
        v.period=period;
        __builtin_memcpy(v.slots,slots,sizeof(slots));
        return true;
    }
#endif
    uint32_t election=0,metric=0,channel=0,mode=0;
    int32_t levels[4]{};
    uint8_t minimum=0,explicitMetric=0;
    uint16_t period=0;
    uint8_t slots[OrchardActiveSequenceBytes]{};
    bool configured() const {
        constexpr unsigned all=cluster|identity|weight|home|rssi|rate|presence|root;
        return (fields&all)==all;
    }

    bool set(const apple80211_awdl_sync_params &r) {
        if (!(fields&cluster) || r.reserved) return false;
        const auto valid=[this](uint32_t v) { return v==16 || (v==UINT32_MAX && period); };
        if (!valid(r.availability_window_length) || !valid(r.availability_window_period) ||
            !valid(r.extension_length)) return false;
        const uint32_t frame=r.synchronization_frame_period;
        const uint32_t next=frame==UINT32_MAX ? period : frame;
        if (!next || next>65535) return false;
        if (period!=next) fields&=~root;
        period=uint16_t(next);
        fields|=timing;
        return true;
    }
    bool get(apple80211_awdl_sync_params &r) const {
        r.availability_window_length=r.availability_window_period=r.extension_length=16;
        r.synchronization_frame_period=period;
        return fields&timing;
    }
    // Consume only the 16 reviewed entries, even though the ABI has room
    // for 32. The rest of a reply comes from a fresh zeroed record.
    bool setSlots(const uint8_t *p) {
        if (!(fields&home) || !channel || orchard_local_word(p)>1) return false;
        uint8_t value[sizeof(slots)];
        __builtin_memcpy(value,p,sizeof(value));
        value[0]=APPLE80211_VERSION;
        uint16_t mask=0;
        if (!orchard_local_active_mask(value,sizeof(value),uint8_t(channel),&mask)) return false;
        if (__builtin_memcmp(value,slots,sizeof(slots))) fields&=~root;
        __builtin_memcpy(slots,value,sizeof(slots));
        fields|=sequence;
        return true;
    }
    bool get(apple80211_awdl_sync_channel_sequence &r) const {
        if (!(fields&sequence)) return false;
        __builtin_memcpy(&r,slots,sizeof(slots));
        return true;
    }

    bool set(const apple80211_awdl_bssid &r) {
        // Only the standard cluster pair. The secondary address is
        // reserved; it is not a second enabled packet path.
        static const uint8_t normal[]={0,0x25,0,0xff,0x94,0x73};
        static const uint8_t secondary[]={0,0x25,0,0xff,0x94,0x74};
        if (__builtin_memcmp(r.bssid,normal,6) || __builtin_memcmp(r.unk_mac,secondary,6)) return false;
        *this={};
        fields=cluster;
        return true;
    }

    bool set(const apple80211_awdl_election_id &r) {
        if (!(fields&cluster) || r.election_id>0xffff) return false;
        if (r.election_id!=election) fields&=~root;
        election=r.election_id;
        fields|=identity;
        return true;
    }
    bool get(apple80211_awdl_election_id &r) const {
        r.election_id=election;
        return fields&identity;
    }
    bool set(const apple80211_awdl_election_metric &r) {
        if (!(fields&identity) || r.explicitValue>1 || r.metric>0xffff) return false;
        if (metric!=r.metric || explicitMetric!=r.explicitValue) fields&=~root;
        metric=r.metric;
        explicitMetric=r.explicitValue;
        fields|=weight;
        return true;
    }
    bool get(apple80211_awdl_election_metric &r) const {
        r.metric=metric;
        r.explicitValue=explicitMetric;
        return fields&weight;
    }
    bool set(const apple80211_awdl_master_channel &r) {
        const auto c=r.master_channel;
        if (!(fields&cluster) || (c && c!=6 && c!=36 && c!=44 && c!=149)) return false;
        if (channel!=c) fields&=~(root|sequence);
        channel=c;
        fields|=home;
        return true;
    }
    bool get(apple80211_awdl_master_channel &r) const {
        r.master_channel=channel;
        return fields&home;
    }
    bool set(const apple80211_awdl_election_rssi_thresholds &r) {
        if (!(fields&cluster)) return false;
        for (unsigned i=0;i<4;++i)
            if (r.levels[i]<-127 || r.levels[i]>0) return false;
        __builtin_memcpy(levels,r.levels,sizeof(levels));
        fields|=rssi;
        return true;
    }
    bool get(apple80211_awdl_election_rssi_thresholds &r) const {
        __builtin_memcpy(r.levels,levels,sizeof(levels));
        return fields&rssi;
    }
    bool set(const apple80211_awdl_min_rate &r) {
        if (!(fields&cluster) || (r.min_rate!=6 && r.min_rate!=12 && r.min_rate!=24)) return false;
        minimum=r.min_rate;
        fields|=rate;
        return true;
    }
    bool get(apple80211_awdl_min_rate &r) const {
        r.min_rate=minimum;
        return fields&rate;
    }
    bool set(const apple80211_awdl_presence_mode &r) {
        if (!(fields&cluster) || r.mode!=4) return false;
        fields|=presence;
        return true;
    }
    bool get(apple80211_awdl_presence_mode &r) const {
        r.mode=4;
        return fields&presence;
    }
    bool ownRoot(const apple80211_awdl_sync_state &r,const uint8_t *local) {
        if (!local || !(fields&home) || !(fields&identity) || r.state!=1 || r.mode>255 ||
            __builtin_memcmp(local,r.master,6) || r.reserved) return false;
#ifdef ORCHARD_PEER_FOLLOW
        selected={};
#endif
        mode=r.mode;
        fields|=root;
        return true;
    }
    // A local root request is not evidence of a synchronized neighbor.
    // Never synthesize its sync state, a transmission or a secondary payload.
    bool get(apple80211_awdl_cap &r) const { r.cap=0; return true; }
    bool get(apple80211_awdl_af_tx_mode &r) const { r.mode=0; return true; }
    bool set(const apple80211_awdl_af_tx_mode &r) { return r.mode==0; }
};
