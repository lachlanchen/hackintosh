// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIngress.h"
#include "PeerMailbox.h"

/* PCIe still owns the buffer. Do not let a queued receipt predate the
 * subscription, cross a renewal, or count twice across confirmations.
 * The owner never recycles a probe or reopens a completed window. */
static inline void orchard_action_mark(mlan_adapter *a,mlan_buffer *packet)
{
    packet->orchard_action_probe=0;
    packet->orchard_action_window=0;
    const RxPD *pd=orchard_ring_descriptor(a,packet);
    if (!pd || a->card_type!=CARD_TYPE_PCIE8897 || pd->bss_type!=MLAN_BSS_TYPE_WIFIDIRECT ||
        pd->bss_num || wlan_le16_to_cpu(pd->rx_pkt_type)!=PKT_TYPE_MGMT_FRAME) return;
    const orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p) return;
    const orchard_prediction *s=&p->prediction;
    const orchard_action_io *io=&s->filter;
    const t_u32 n=__atomic_load_n(&io->window,__ATOMIC_ACQUIRE);
    if ((n!=1 && n!=2) || __atomic_load_n(&io->phase,__ATOMIC_ACQUIRE)!=OrchardActionOpen ||
        __atomic_load_n(&s->target.phase,__ATOMIC_ACQUIRE)!=OrchardPredictListening ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) || io->probe!=p->token ||
        __atomic_load_n(&io->window,__ATOMIC_ACQUIRE)!=n ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p) return;
    packet->orchard_action_probe=io->probe;
    packet->orchard_action_window=n;
}
