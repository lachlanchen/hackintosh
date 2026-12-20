// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_HOST_MAILBOX) || !defined(ORCHARD_PEER_CORE)
#error "No peer delivery in a station build"
#endif
#include "PeerEgress.h"
#include "PeerIngress.h"

/* Called only within the MLAN main worker's synchronous RX callback. The
 * registration, adapter and packet remain pinned until the callback returns.
 * Never put a borrowed pointer in an mbuf or defer this check to another queue. */
typedef struct {
    mlan_adapter *adapter;
    orchard_probe *probe;
    const mlan_buffer *packet;
} orchard_delivery;

static inline int orchard_input_current(void *arg)
{
    const orchard_delivery *d=(const orchard_delivery *)arg;
    mlan_adapter *a=d->adapter;
    orchard_probe *p=d->probe;
    orchard_peer_frame_copy *f=&p->incoming;
    t_u64 now=0;
    if (!p->receiving || !a->orchard_rx_servicing ||
        !orchard_rx_window(a,d->packet,&a->orchard_aw.remote.peer,f->last_ns,&now) ||
        now<f->last_ns) return 0;
    f->last_ns=now;
    return orchard_data_agreement(a,p,f->policy,f->revision,&now) &&
        orchard_frame_current(f,&p->publication,&p->result,now,0) &&
        (!f->count || !(f->bytes[0]&1) || orchard_group_admits(&p->groups.queue,f->bytes));
}

/* MOAL already checked the complete allocation. Derive a tighter upper
 * bound from the delivered span, not the configured PCIe ring size. */
static inline int orchard_worker_delivery(orchard_probe *p,mlan_adapter *a,void *host,
                                          const mlan_buffer *packet,orchard_input_sink sink)
{
    if (!p || !a || !host || a->pmoal_handle!=host || !sink || !packet ||
        packet->bss_index!=1 || !packet->pbuf || packet->data_len<OrchardOutMin+16 ||
        packet->data_len>OrchardOutMax+16 || packet->data_offset>~(t_u32)0-packet->data_len ||
        a->mlan_processing!=MTRUE || !a->orchard_rx_servicing || p->receiving ||
        !orchard_worker_pair(p,a)) return 0;
    p->receiving=1;
    orchard_delivery d={a,p,packet};
    orchard_peer_frame_copy *f=&p->incoming;
    t_u64 now=0;
    int accepted=0;
    if (orchard_clock_now(a,&now) && orchard_frame_current(f,&p->publication,&p->result,now,1) &&
        packet->orchard_rx_seen>=f->observed_ns && packet->orchard_rx_seen<=now &&
        orchard_input_current(&d)) {
        f->count=orchard_rx_copy_at(a,packet,packet->data_offset+packet->data_len,
                                    &a->orchard_aw.remote.peer,f->bytes,sizeof(f->bytes),&f->last_ns);
        if (f->count==packet->data_len-16 && orchard_input_current(&d))
            accepted=sink(host,&p->original->result,f,orchard_input_current,&d);
    }
    __builtin_memset(f,0,sizeof(*f));
    p->receiving=0;
    return accepted;
}
