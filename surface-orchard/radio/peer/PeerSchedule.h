// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIPv6.h"
#include "PeerCalibration.h"
#include "PeerEvidence.h"

/* Offline same-channel experiment. The caller, not this parser, must
 * authorize a peer and establish the origin and station-TSF uncertainty
 * of its timing data. No discovery or packet submission is done here.
 * Narrow subset: 16 TU windows, presence 4, 16 operating-class entries. */
static inline t_u16 orchard_aw16(const t_u8 *p)
{
    return (t_u16)(p[0] | ((unsigned)p[1] << 8));
}

/* A class-128 AWDL entry may name the primary of a wider 5 GHz group.
 * Require independent evidence of a legacy OFDM action on this primary.
 * Raw NXP RxPD codes 5..12 are not the normalized rate indices 4..11.
 * Never match a group centre, a neighbouring primary or a 6 GHz class. */
static inline t_u16 orchard_aw_channels(const t_u8 *sequence, t_u8 home, t_u8 primary_rate)
{
    t_u16 mask = 0;
    for (unsigned i=0;i<16;++i) {
        const unsigned ch=sequence[2*i], op=sequence[2*i+1];
        if (ch!=home) continue;
        if ((ch==44 || ch==149) && op==128) {
            if (primary_rate<5 || primary_rate>12) return 0;
            mask|=(t_u16)(1u<<i);
        } else if ((ch==6 && op==81) || (ch==44 && op==115) ||
                   (ch==149 && (op==124 || op==125)))
            mask |= (t_u16)(1u<<i);
    }
    return mask;
}

static inline int orchard_aw_consistent(const orchard_aw_timing *t, t_u8 home)
{
    static const t_u8 zero[6] = {0};
    return !(t->master[0]&1) && __builtin_memcmp(t->master,zero,6) &&
        t->guard<=4 && t->remaining && t->remaining<=64 &&
        ((64u-t->remaining)/16)==(t->counter&3) &&
        t->home && t->home==orchard_aw_channels(t->sequence,home,t->primary_rate);
}

static inline int orchard_aw_decode_rate(const t_u8 *data, unsigned bytes, t_u8 home,
                                        t_u8 primary_rate, orchard_aw_timing *out)
{
    if (!data || !out || bytes > 2048 || (home != 6 && home != 44 && home != 149))
        return 0;
    const t_u8 *sync = MNULL, *seq = MNULL;
    unsigned sync_n = 0;
    while (bytes) {
        if (bytes < 3) return 0;
        const unsigned tag = data[0], count = orchard_aw16(data+1);
        if (count > bytes-3) return 0;
        data += 3;
        if (tag == 4) {
            if (sync || (count != 33 && count != 73)) return 0;
            sync = data;
            sync_n = count;
        } else if (tag == 18) {
            if (seq || (count != 38 && count != 41)) return 0;
            if (count == 41 && (data[38] || data[39] || data[40])) return 0;
            seq = data;
        }
        data += count;
        bytes -= count+3;
    }
    if (!sync || !seq || seq[0]!=15 || seq[1]!=3 || seq[2] || seq[3]!=3 ||
        orchard_aw16(seq+4)!=0xffff || (sync_n==73 &&
            (__builtin_memcmp(sync+33,seq,38) || sync[71] || sync[72])))
        return 0;
    orchard_aw_timing value = {0};
    value.counter = orchard_aw16(sync+29);
    value.remaining = orchard_aw16(sync+1);
    value.guard = sync[4];
    __builtin_memcpy(value.master,sync+21,6);
    __builtin_memcpy(value.sequence,seq+6,sizeof(value.sequence));
    value.primary_rate = primary_rate;
    value.home = orchard_aw_channels(value.sequence,home,primary_rate);
    // This profile cannot follow a master or a next window off channel.
    if (sync[0]!=home || sync[3]!=home || sync[28] ||
        orchard_aw16(sync+5)!=16 || orchard_aw16(sync+11)!=16 || orchard_aw16(sync+13)!=16 ||
        sync[17]!=3 || sync[18]!=3 || sync[19]!=3 || sync[20]!=3 || sync[27]!=4 ||
        !orchard_aw_consistent(&value,home))
        return 0;
    *out = value;
    return 1;
}

/* A bare sequence has no local primary-channel evidence. */
static inline int orchard_aw_decode(const t_u8 *data, unsigned bytes, t_u8 home,
                                    orchard_aw_timing *out)
{
    return orchard_aw_decode_rate(data,bytes,home,0,out);
}

static inline int orchard_aw_interior(const orchard_aw_timing *t)
{
    const unsigned phase = (64u-t->remaining)%16;
    return phase>=2 && phase<=13;
}

/* Bounds must include RX latency and timestamp uncertainty. Only evidence
 * well inside an AW is usable. A frame alone cannot choose a schedule phase. */
static inline int orchard_aw_finish(orchard_aw_observation *out, const mlan_adapter *a,
                                   const orchard_peer_binding *link, const orchard_aw_timing *timing,
                                   t_u64 early, t_u64 late)
{
    if (!out || !timing || !orchard_neighbor(a,link) ||
        !orchard_clock_connected(a->priv[0]) ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=link->channel ||
        !early || late<early || late-early>1000 || late>~(t_u64)0-131072 ||
        !orchard_aw_consistent(timing,link->channel) || !orchard_aw_interior(timing)) return 0;
    *out=(orchard_aw_observation){.timing=*timing,.binding=*link,.early=early,.late=late,.confirmed=0};
    return 1;
}

static inline unsigned orchard_aw_next(unsigned mask)
{
    return ((mask<<1) | (mask>>15)) & 0xffff;
}

static inline int orchard_aw_home_next(t_u16 mask, unsigned last)
{
    const unsigned past=orchard_aw_next(mask) & mask;
    return past && (!last || !(orchard_aw_next(past) & ~mask));
}

/* Two adjacent extended windows, in order, on the same station channel.
 * The observed channel constrains possible sequence offsets. Only use the
 * next AW if *all* remaining offsets predict that channel. This is a
 * prediction, not evidence that a peer or its receiver is awake. */
static inline int orchard_aw_project_on(orchard_clock_pair *pair, const mlan_private *sta,
                                     const orchard_peer_binding *link,
                                     const orchard_aw_observation *a, const orchard_aw_observation *b,
                                     t_u32 ppm, t_u64 worst_ns, orchard_aw_grant *out,t_u32 inside_main)
{
    if (!pair || !sta || !a || !b || !out || !ppm || ppm>1000 || !worst_ns ||
        !orchard_neighbor(sta->adapter,link) || !orchard_clock_connected(sta) ||
        sta->curr_bss_params.bss_descriptor.channel!=link->channel ||
        !orchard_aw_same_peer(&a->binding,link) || !orchard_aw_same_peer(&b->binding,link) ||
        !a->early || a->late>=b->early || a->early>a->late || b->early>b->late ||
        a->late-a->early>1000 || b->late-b->early>1000 ||
        !orchard_aw_consistent(&a->timing,link->channel) ||
        !orchard_aw_consistent(&b->timing,link->channel) ||
        !orchard_aw_interior(&a->timing) || !orchard_aw_interior(&b->timing) ||
        a->timing.guard!=b->timing.guard ||
        b->late>~(t_u64)0-131072 || b->late-a->early>131072 ||
        pair->issued!=2 || !pair->io[1].sample.tsf_us ||
        a->confirmed<a->late || a->confirmed>=b->early || b->confirmed<b->late ||
        pair->io[1].sample.tsf_us < b->confirmed ||
        __builtin_memcmp(a->timing.master,b->timing.master,6) ||
        __builtin_memcmp(a->timing.sequence,b->timing.sequence,sizeof(a->timing.sequence)) ||
        ((a->timing.counter/4+1)&0x3fff)!=b->timing.counter/4 ||
        !orchard_aw_home_next(b->timing.home,(b->timing.counter&3)==3)) return 0;
    // The down counter is in TU. Allow a full tick of error on each
    // observation plus drift, with separate, inward-rounded guard bands.
    const unsigned elapsed=(64u+a->timing.remaining-b->timing.remaining)*1024;
    const unsigned slack=2048+(elapsed*ppm+999999)/1000000;
    if (b->early-a->late>elapsed+slack || b->late-a->early+slack<elapsed) return 0;
    const unsigned next=((b->timing.remaining-1)%16+1)*1024;
    const unsigned border=(1u+b->timing.guard)*1024 + (32768u*ppm+999999)/1000000;
    const t_u64 open=b->late+next+border, close=b->early+next+16384-border;
    if (close<=open) return 0;
    orchard_aw_grant nextGrant = {0};
    nextGrant.peer = *link;
    __builtin_memcpy(nextGrant.master,b->timing.master,6);
    if (!orchard_pair_project_on(pair,sta,open,close,ppm,worst_ns,&nextGrant.slot,inside_main)) return 0;
    *out = nextGrant;
    return 1;
}

static inline int orchard_aw_project(orchard_clock_pair *pair,const mlan_private *sta,
        const orchard_peer_binding *link,const orchard_aw_observation *a,const orchard_aw_observation *b,
        t_u32 ppm,t_u64 worst_ns,orchard_aw_grant *out)
{
    return orchard_aw_project_on(pair,sta,link,a,b,ppm,worst_ns,out,MFALSE);
}
