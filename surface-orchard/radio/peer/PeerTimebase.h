// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerClock.h"
#include "PeerPacket.h"

/* Offline station TSF correlation. These limits are test acceptance bounds,
 * not measured tolerances of a Surface or its firmware. Serialize with MLAN
 * and discard all samples on sleep. Never submit from a completion callback. */
typedef struct {
    t_u64 epoch, association, before_ns, after_ns, tsf_us;
    t_u8 channel, bssid[6];
    const mlan_ioctl_req *request;
    const mlan_ds_misc_cfg *result;
    t_ptr token;
} orchard_clock_sample;

static inline int orchard_clock_current(const mlan_private *sta, const orchard_clock_sample *s)
{
    return s && orchard_clock_connected(sta) && s->epoch == orchard_epoch(sta->adapter, 0) &&
        orchard_same_association(sta->adapter, s->association) &&
        sta->curr_bss_params.bss_descriptor.channel == s->channel &&
        !__builtin_memcmp(s->bssid, sta->curr_bss_params.bss_descriptor.mac_address, 6);
}

static inline int orchard_clock_now(const mlan_adapter *a, t_u64 *ns)
{
    return a->callbacks.moal_get_boot_ktime &&
        a->callbacks.moal_get_boot_ktime(a->pmoal_handle, ns) == MLAN_STATUS_SUCCESS && *ns;
}

/* One non-reusable sample per request. The owner retains storage through
 * the actual completion even if the time budget has already expired. */
static inline int orchard_clock_begin(const mlan_private *sta, orchard_clock_sample *s,
                                       const mlan_ioctl_req *r)
{
    if (!s || s->before_ns || s->after_ns || s->tsf_us || s->request || !orchard_clock_connected(sta) ||
        !orchard_clock_request(r) || !r->reserved_1 || r->data_read_written ||
        ((const mlan_ds_misc_cfg *)r->pbuf)->param.misc_tsf)
        return 0;
    orchard_clock_sample next = {0};
    next.request = r;
    next.result = (const mlan_ds_misc_cfg *)r->pbuf;
    next.token = r->reserved_1;
    next.epoch = orchard_epoch(sta->adapter, 0);
    next.association = orchard_association(sta->adapter);
    next.channel = (t_u8)sta->curr_bss_params.bss_descriptor.channel;
    __builtin_memcpy(next.bssid, sta->curr_bss_params.bss_descriptor.mac_address, 6);
    if (!orchard_clock_now(sta->adapter, &next.before_ns) || !orchard_clock_current(sta, &next))
        return 0;
    *s = next;
    return 1;
}

static inline int orchard_clock_finish(const mlan_private *sta, orchard_clock_sample *s,
                                       const mlan_ioctl_req *r, t_ptr token, mlan_status status)
{
    if (!s || !r || r != s->request || token != s->token || status == MLAN_STATUS_PENDING)
        return 0;
    const mlan_ds_misc_cfg *result = s->result;
    s->request = MNULL;
    s->result = MNULL;
    if (status != MLAN_STATUS_SUCCESS || !orchard_clock_current(sta, s) ||
        !orchard_clock_request(r) || r->pbuf != (const t_u8 *)result || r->reserved_1 != token ||
        r->data_read_written != __builtin_offsetof(mlan_ds_misc_cfg, param.misc_tsf) + sizeof(t_u64) ||
        !result->param.misc_tsf || result->param.misc_tsf == ~(t_u64)0 ||
        !orchard_clock_now(sta->adapter, &s->after_ns) || s->after_ns <= s->before_ns ||
        s->after_ns - s->before_ns > 1000000)
        return 0;
    s->tsf_us = result->param.misc_tsf;
    return 1;
}

/* TSF is quantized to whole microseconds. A sample falls somewhere inside
 * the request bracket and an integer clock tick. Project both extremes with
 * outward rounding. Bound the horizon before doing any multiplication. */
static inline int orchard_clock_bounds(const orchard_clock_sample *s, t_u64 target_us, t_u32 ppm,
                                       t_u64 *early_ns, t_u64 *late_ns)
{
    if (!s || !s->tsf_us || target_us <= s->tsf_us || target_us - s->tsf_us > 65536 ||
        !s->before_ns || s->after_ns <= s->before_ns || s->after_ns - s->before_ns > 1000000 ||
        !ppm || ppm > 1000 || !early_ns || !late_ns)
        return 0;
    const t_u64 ticks = target_us - s->tsf_us;
    const t_u64 early = (ticks - 1) * 1000 - ((ticks - 1) * ppm + 999) / 1000;
    const t_u64 late = ticks * 1000 + (ticks * ppm + 999) / 1000;
    if (s->after_ns > ~(t_u64)0 - late)
        return 0;
    *early_ns = s->before_ns + early;
    *late_ns = s->after_ns + late;
    return 1;
}

/* Require overlapping uncertainty intervals, then use their outer limits.
 * A timing disagreement must only shrink the usable window, never widen it. */
static inline int orchard_clock_boundary(const orchard_clock_sample *a, const orchard_clock_sample *b,
                                         t_u64 tick, t_u32 ppm, int opening, t_u64 *ns)
{
    t_u64 lo1, hi1, lo2, hi2;
    if (!orchard_clock_bounds(a, tick, ppm, &lo1, &hi1) ||
        !orchard_clock_bounds(b, tick, ppm, &lo2, &hi2) || hi1 < lo2 || hi2 < lo1)
        return 0;
    *ns = opening ? (hi1 > hi2 ? hi1 : hi2) : (lo1 < lo2 ? lo1 : lo2);
    return 1;
}

/* The caller must independently obtain the two boundaries in station TSF.
 * A station clock alone does not tell us when a peer will be listening. */
static inline int orchard_clock_slot(const mlan_private *sta, const orchard_clock_sample *a,
                                    const orchard_clock_sample *b, t_u64 start_us, t_u64 end_us,
                                    t_u32 ppm, t_u64 worst_ns, orchard_home_slot *out)
{
    t_u64 earliest, latest, unused, now = 0;
    orchard_home_slot next = {0};
    if (!out || !worst_ns || end_us <= start_us || end_us - start_us > 16384 ||
        !orchard_clock_current(sta, a) || !orchard_clock_current(sta, b) ||
        !a->token || !b->token || a->token == b->token || a->request || b->request ||
        a->result || b->result || a->after_ns >= b->before_ns ||
        (a->channel != 6 && a->channel != 44 && a->channel != 149) ||
        b->tsf_us == ~(t_u64)0 ||
        !orchard_clock_bounds(a, b->tsf_us, ppm, &earliest, &unused) ||
        !orchard_clock_bounds(a, b->tsf_us + 1, ppm, &unused, &latest) ||
        earliest > b->after_ns || latest < b->before_ns ||
        !orchard_clock_boundary(a, b, start_us, ppm, 1, &next.start_ns) ||
        !orchard_clock_boundary(a, b, end_us, ppm, 0, &next.end_ns) ||
        next.start_ns >= next.end_ns || worst_ns > next.end_ns - next.start_ns ||
        !orchard_clock_now(sta->adapter, &now) || now < b->after_ns ||
        now > next.end_ns - worst_ns || !orchard_clock_current(sta, b))
        return 0;
    next.worst_ns = worst_ns;
    next.channel = b->channel;
    next.association = b->association;
    __builtin_memcpy(next.bssid, b->bssid, 6);
    *out = next;
    return 1;
}
