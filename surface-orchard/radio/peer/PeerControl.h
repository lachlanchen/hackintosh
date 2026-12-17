// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSchedule.h"
#include "PeerRequest.h"

static inline t_u32 orchard_local_word(const t_u8 *p)
{
    return orchard_aw16(p) | ((t_u32)orchard_aw16(p+2)<<16);
}

/* The 24G720 request is not an over-the-air sequence. Its 400 bytes
 * contain up to 32 native channels, not 128 packed three-byte entries.
 * A 20 MHz infrastructure entry in either reviewed 5 GHz group can
 * explain a gap. Never count such an entry as a social channel or
 * as permission to leave the station channel. */
static inline int orchard_local_mask(const t_u8 *request,unsigned size,t_u8 home,t_u16 *out)
{
    if (!request || size!=OrchardSequenceBytes || !out || (home!=6 && home!=44 && home!=149) ||
        orchard_local_word(request)!=1 ||
        request[4] || request[5]!=16 || request[6]!=3 || request[7]!=3 ||
        request[8] || request[9]!=255 || request[10] || request[11]) return 0;
    t_u16 mask=0;
    for (unsigned i=0;i<16;++i) {
        const t_u8 *entry=request+12+12*i;
        const t_u32 channel=orchard_local_word(entry+4),flags=orchard_local_word(entry+8);
        const int five=(channel>=36 && channel<=48 && !(channel%4)) ||
                       (channel>=149 && channel<=161 && !((channel-149)%4));
        if (orchard_local_word(entry)!=1 ||
            (channel!=6 && !five) ||
            (flags&~0x80u)!=(channel==6 ? 0xau : 0x12u)) return 0;
        if (channel==home) mask|=(t_u16)(1u<<i);
    }
    if (!mask) return 0;
    *out=mask;
    return 1;
}

static inline int orchard_sync_master(const t_u8 *p,const orchard_peer_binding *peer)
{
    static const t_u8 zero[6]={0};
    return !(p[0]&1) && __builtin_memcmp(p,zero,6) && __builtin_memcmp(p,peer->local,6);
}

/* Narrow, same-channel subset only. Unknown modes and flags cannot be
 * inferred from a record's size. The broadcast value is never a clock. */
static inline int orchard_sync_field(orchard_aw_control *c,enum orchard_sync_key key,
                                      const t_u8 *p,unsigned n)
{
    if (!p || !n || n!=orchard_sync_size(key) || orchard_local_word(p)!=1) return 0;
    const t_u32 value=orchard_local_word(p+4);
    switch (key) {
    case OrchardSyncEnable:
        return !value && orchard_local_word(p+8)==1;
    case OrchardSyncParams: {
        if (orchard_local_word(p+20)) return 0;
        const int prior=(c->seen&OrchardSyncParams) && c->period;
        for (unsigned i=4;i<=12;i+=4) {
            t_u32 tu=orchard_local_word(p+i);
            if (tu!=16 && !(prior && tu==0xffffffffu)) return 0;
        }
        t_u32 period=orchard_local_word(p+16);
        if (prior && period==0xffffffffu) return 1;
        if (!period || period>65535) return 0;
        c->period=(t_u16)period;
        return 1;
    }
    case OrchardSyncState: {
        if (value!=1 || !orchard_sync_master(p+8,&c->binding) ||
            orchard_aw16(p+14) || orchard_local_word(p+20)) return 0;
        t_u32 mode=orchard_local_word(p+16);
        if (!mode || mode>255) return 0;
        c->mode=(t_u8)mode;
        __builtin_memcpy(c->master,p+8,6);
        return 1;
    }
    case OrchardSyncPresence:
        return value==4;
    case OrchardSyncChannel:
        if (value!=c->binding.channel) return 0;
        c->channel=(t_u8)value;
        return 1;
    case OrchardSyncSequence: {
        t_u16 mask;
        return orchard_local_mask(p,n,c->binding.channel,&mask);
    }
    default:
        return 0;
    }
}

/* The serialized owner supplies the neighbor independently. All updates,
 * including duplicates, withdraw queued grants. Disable or bad input
 * clears every field, including the basis for "keep existing" parameters. */
static inline int orchard_aw_update(mlan_adapter *a,const orchard_peer_binding *peer,
                                    enum orchard_sync_key key,const t_u8 *p,unsigned n)
{
    if (!a) return 0;
    orchard_aw_state *state=&a->orchard_aw;
    orchard_aw_control next=state->control;
    if (key==OrchardSyncEnable && p && n==12 && orchard_local_word(p)==1 &&
        !orchard_local_word(p+4) && !orchard_local_word(p+8)) {
        orchard_aw_revoke(state);
        return 1;
    }
    if (!orchard_neighbor(a,peer) || a->card_type!=CARD_TYPE_PCIE8897 ||
        !orchard_clock_connected(a->priv[0]) ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=peer->channel ||
        (next.seen && !orchard_aw_same_peer(&next.binding,peer))) {
        orchard_aw_revoke(state);
        return 0;
    }
    next.binding=*peer;
    if (state->policy==~(t_u64)0 || !orchard_sync_field(&next,key,p,n)) {
        orchard_aw_revoke(state);
        return 0;
    }
    next.seen|=(t_u8)key;
    orchard_aw_retire_slot(state);
    ++state->policy;
    if (key==OrchardSyncSequence) {
        /* The remaining slots and trailer are outside the reviewed profile.
         * Never retain or echo caller padding. */
        __builtin_memmove(state->request,p,OrchardActiveSequenceBytes);
        __builtin_memset(state->request+OrchardActiveSequenceBytes,0,
                         sizeof(state->request)-OrchardActiveSequenceBytes);
    }
    state->control=next;
    return 1;
}

static inline int orchard_aw_configured(const orchard_aw_control *c,const orchard_aw_grant *g)
{
    return g && c->seen==OrchardSyncComplete && c->period && c->mode &&
        c->channel==g->peer.channel && orchard_aw_same_peer(&c->binding,&g->peer) &&
        orchard_sync_master(c->master,&g->peer) && !__builtin_memcmp(c->master,g->master,6);
}

/* Capture before measuring the local phase. Even a byte-identical setter
 * retires that measurement, independently of slot and association lifetime. */
static inline t_u64 orchard_aw_policy(const mlan_adapter *a,const orchard_peer_binding *peer)
{
    if (!orchard_neighbor(a,peer)) return 0;
    const orchard_aw_state *s=&a->orchard_aw;
    return orchard_aw_settled(s) && s->control.seen==OrchardSyncComplete && orchard_aw_same_peer(&s->control.binding,peer)
        ? s->policy : 0;
}
