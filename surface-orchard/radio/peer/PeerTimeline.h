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

/* A serialized owner must independently bound one local AW on the same
 * continuous clock as the remote projection. Use the latest opening and
 * earliest closing, including clock error and guards. Never substitute a
 * remote counter, a callback timestamp or the time a command was queued. */
typedef struct {
    orchard_peer_binding binding;
    t_u64 revision, open_ns, close_ns;
    t_u16 counter;
    t_u8 country[2];
} orchard_local_aw;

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
