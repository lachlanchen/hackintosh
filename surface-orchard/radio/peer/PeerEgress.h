// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_FIXTURE)
#error "No peer transmission from the station build"
#endif
#include "PeerWorker.h"
#include "PeerTransmit.h"

/* Only the MLAN main worker may consult a live adapter. The registration
 * records do not authorize a transmission. The predicted home slot, six
 * confirmed controls and the independently supplied local slot must agree. */
static inline int orchard_data_agreement(mlan_adapter *a,orchard_probe *p,
                                         orchard_peer_frame_copy *f,t_u64 *now)
{
    const orchard_aw_state *s=&a->orchard_aw;
    const orchard_peer_binding *peer=&s->remote.peer;
    const orchard_aw_grant *g=&p->prediction.target.grant;
    const orchard_home_slot *slot=&s->remote.slot;
    return a->mlan_processing==MTRUE && !a->surprise_removed && !a->pending_clean &&
        orchard_worker_pair(p,a) && orchard_clock_now(a,now) && orchard_worker_pair(p,a) &&
        __atomic_load_n(&s->publication_state,__ATOMIC_ACQUIRE)==&p->publication.state &&
        __atomic_load_n(&s->prediction,__ATOMIC_ACQUIRE)==&p->prediction.target &&
        __atomic_load_n(&s->change_phase,__ATOMIC_ACQUIRE)==&p->change.phase &&
        orchard_aw_settled(s) && s->policy==f->policy && s->local.revision==f->revision &&
        orchard_aw_same_peer(peer,&g->peer) && !__builtin_memcmp(s->remote.master,g->master,6) &&
        slot->association==g->slot.association && slot->channel==g->slot.channel &&
        slot->start_ns==g->slot.start_ns && slot->end_ns==g->slot.end_ns &&
        slot->worst_ns==g->slot.worst_ns && !__builtin_memcmp(slot->bssid,g->slot.bssid,6) &&
        orchard_home_usable(a,peer,slot) && !__builtin_memcmp(peer->local,p->result.local[1],6) &&
        !__builtin_memcmp(a->priv[0]->curr_addr,p->result.local[0],6) &&
        !__builtin_memcmp(s->remote.slot.bssid,p->result.bssid,6);
}

static inline int orchard_egress_current(mlan_adapter *a,orchard_probe *p)
{
    t_u64 now=0;
    return orchard_data_agreement(a,p,&p->outbox.frame,&now) &&
        orchard_out_current(&p->outbox,OrchardOutReading,&p->publication,&p->result,now);
}

/* Take at most one frame per pass. No callback retains the network stack's
 * storage. The returned packet uses the same allocation as the MOAL TX
 * completion and can only target the verified secondary role. */
static inline orchard_tx_packet *orchard_worker_packet(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !orchard_out_move(&p->outbox,OrchardOutReady,OrchardOutReading)) return 0;
    orchard_peer_frame_copy *f=&p->outbox.frame;
    orchard_tx_packet *tx=0;
    t_u8 *storage=0;
    if (f->count>=OrchardOutMin && f->count<=OrchardOutMax && a->callbacks.moal_malloc &&
        a->callbacks.moal_mfree && a->pmoal_handle && orchard_egress_current(a,p)) {
        const t_u32 size=MLAN_MIN_DATA_HEADER_LEN+f->count+16;
        const t_u32 allocation=sizeof(*tx)+DMA_ALIGNMENT-1+size;
        if (a->callbacks.moal_malloc(a->pmoal_handle,allocation,MLAN_MEM_DEF,&storage)==MLAN_STATUS_SUCCESS &&
            storage && !((t_ptr)storage%__alignof__(orchard_tx_packet)) && orchard_egress_current(a,p)) {
            orchard_tx_packet *candidate=(orchard_tx_packet *)storage;
            t_ptr start=((t_ptr)(candidate+1)+DMA_ALIGNMENT-1)&~((t_ptr)DMA_ALIGNMENT-1);
            __builtin_memset(candidate,0,sizeof(*candidate));
            const orchard_peer_binding peer=a->orchard_aw.remote.peer;
            const t_u64 floor=f->last_ns;
            if (orchard_peer_encode(candidate,a,(t_u8 *)start,size,&peer,f->revision,
                                    p->out_sequence,f->bytes,f->count) &&
                candidate->admitted_ns>=floor && orchard_egress_current(a,p) &&
                f->last_ns>=candidate->admitted_ns) {
                ++p->out_sequence;
                tx=candidate;
            }
        }
        if (storage && !tx) a->callbacks.moal_mfree(a->pmoal_handle,storage);
    }
    orchard_out_drop(&p->outbox,OrchardOutReading);
    return tx;
}

static inline void orchard_worker_egress(mlan_adapter *a)
{
    orchard_tx_packet *tx=orchard_worker_packet(a);
    if (tx && mlan_send_packet(a,&tx->packet)!=MLAN_STATUS_PENDING)
        a->callbacks.moal_mfree(a->pmoal_handle,(t_u8 *)tx);
}
