// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSchedule.h"

extern int orchard_radio_plan(void *, unsigned char *, unsigned char *);

/* The 24G720 request is not an over-the-air sequence. Its 400 bytes
 * contain up to 32 native channels, not 128 packed three-byte entries.
 * Accept only the tested 16-entry, four-AW, 20 MHz social profile. */
static inline t_u32 orchard_local_word(const t_u8 *p)
{
    return orchard_aw16(p) | ((t_u32)orchard_aw16(p+2)<<16);
}

static inline int orchard_local_mask(const t_u8 *request,unsigned size,t_u8 home,t_u16 *out)
{
    if (!request || size!=400 || !out || orchard_local_word(request)!=1 ||
        request[4] || request[5]!=16 || request[6]!=3 || request[7]!=3 ||
        request[8] || request[9]!=255 || request[10] || request[11]) return 0;
    t_u16 mask=0;
    for (unsigned i=0;i<16;++i) {
        const t_u8 *entry=request+12+12*i;
        const t_u32 channel=orchard_local_word(entry+4),flags=orchard_local_word(entry+8);
        if (orchard_local_word(entry)!=1 ||
            (channel!=6 && channel!=44 && channel!=149) ||
            (flags&~0x80u)!=(channel==6 ? 0xau : 0x12u)) return 0;
        if (channel==home) mask|=(t_u16)(1u<<i);
    }
    if (!mask) return 0;
    *out=mask;
    return 1;
}

/* Re-run on each handoff under the timeline lock. The owner must retire
 * the non-repeating revision on any policy, phase, power or sync change.
 * Only narrow the remote interval. This is not a channel authorization. */
static inline int orchard_aw_overlap(mlan_adapter *a,const orchard_aw_grant *remote,
           const orchard_local_aw *local,t_u64 revision,const t_u8 *request,unsigned size,
           orchard_home_slot *out)
{
    if (!remote || !local || !out || out==&remote->slot || !revision ||
        local->revision!=revision || !orchard_aw_same_peer(&local->binding,&remote->peer) ||
        !orchard_neighbor(a,&remote->peer) || a->card_type!=CARD_TYPE_PCIE8897 ||
        !orchard_clock_connected(a->priv[0]) || !local->open_ns || local->open_ns>=local->close_ns ||
        local->close_ns-local->open_ns>16384000) return 0;
    const t_u8 ch=remote->peer.channel;
    const BSSDescriptor_t *station=&a->priv[0]->curr_bss_params.bss_descriptor;
    orchard_home_slot slot=remote->slot;
    if (station->channel!=ch || slot.channel!=ch || slot.association!=remote->peer.association ||
        __builtin_memcmp(station->mac_address,slot.bssid,6) || !slot.worst_ns ||
        !slot.start_ns || slot.start_ns>=slot.end_ns || slot.end_ns-slot.start_ns>16384000)
        return 0;
    t_u8 channels[166]={0},cc[2]={0};
    t_u16 mask=0;
    if (orchard_radio_plan(a,channels,cc)!=1 || channels[ch]!=1 ||
        cc[0]<'A' || cc[0]>'Z' || cc[1]<'A' || cc[1]>'Z' ||
        __builtin_memcmp(cc,local->country,2) ||
        !orchard_local_mask(request,size,ch,&mask) ||
        !(mask & (1u<<((local->counter/4)%16)))) return 0;
    if (slot.start_ns<local->open_ns) slot.start_ns=local->open_ns;
    if (slot.end_ns>local->close_ns) slot.end_ns=local->close_ns;
    if (slot.start_ns>=slot.end_ns || slot.end_ns-slot.start_ns<slot.worst_ns) return 0;
    *out=slot;
    return 1;
}

/* No queue or firmware operations. A projected future interval is not open. */
static inline int orchard_aw_present(mlan_adapter *a,const orchard_aw_grant *remote,
           const orchard_local_aw *local,t_u64 revision,const t_u8 *request,unsigned size,
           t_u64 previous,t_u64 *observed)
{
    orchard_home_slot slot;
    return orchard_aw_overlap(a,remote,local,revision,request,size,&slot) &&
           orchard_home_current(a,&remote->peer,&slot,previous,observed);
}

/* Consume non-repeating revisions, even when a replacement is invalid.
 * The owner supplies separate inputs and must revoke on power, policy,
 * synchronization or peer changes. Never borrow a pointer into a queue. */
static inline int orchard_aw_replace(mlan_adapter *a,const orchard_aw_grant *remote,
                                     const orchard_local_aw *local,const t_u8 *request,unsigned size)
{
    if (!a) return 0;
    orchard_aw_state *state=&a->orchard_aw;
    orchard_aw_revoke(state);
    if (!local || local->revision<=state->latest) return 0;
    state->latest=local->revision;
    orchard_home_slot slot;
    if (state->latest==~(t_u64)0 ||
        !orchard_aw_overlap(a,remote,local,state->latest,request,size,&slot)) return 0;
    state->remote=*remote;
    state->local=*local;
    __builtin_memcpy(state->request,request,sizeof(state->request));
    return 1;
}

static inline int orchard_aw_slot(mlan_adapter *a,t_u64 revision,
                                  const orchard_peer_binding *peer,orchard_home_slot *out)
{
    if (!a || !peer || !revision || revision!=a->orchard_aw.latest) return 0;
    const orchard_aw_state *state=&a->orchard_aw;
    return orchard_aw_same_peer(peer,&state->remote.peer) &&
        orchard_aw_overlap(a,&state->remote,&state->local,revision,state->request,sizeof(state->request),out);
}

static inline int orchard_aw_queued(mlan_adapter *a,const orchard_tx_packet *tx)
{
    orchard_home_slot slot;
    const orchard_home_slot *saved=&tx->home;
    return tx->admitted_ns && orchard_aw_slot(a,tx->revision,&tx->peer,&slot) &&
        saved->channel==slot.channel && saved->association==slot.association &&
        saved->start_ns==slot.start_ns && saved->end_ns==slot.end_ns &&
        saved->worst_ns==slot.worst_ns && !__builtin_memcmp(saved->bssid,slot.bssid,6) &&
        orchard_home_current(a,&tx->peer,&slot,tx->admitted_ns,0) &&
        tx->revision==a->orchard_aw.local.revision;
}
