// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerIdentity.h"
#include "PeerSecondary.h"
#ifdef ORCHARD_VISIT_REHEARSAL
int orchard_visit_admit(mlan_adapter *,const mlan_ioctl_req *);
#endif

#ifndef ORCHARD_HOST_MAILBOX
#error "Only the paired host has a second address owner"
#endif

/* No externally supplied slot or address. This predicate runs at IOCTL
 * admission and again before serializing the firmware address command. */
static inline int orchard_slot_request(mlan_adapter *a,const mlan_ioctl_req *r)
{
    if (!a || !r || a->priv_num!=2 || !orchard_port(a,a->priv[0],0)) return 0;
    const orchard_secondary *op=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
#ifdef ORCHARD_VISIT_REHEARSAL
    if (r->req_id==MLAN_IOCTL_RADIO_CFG && r->bss_index==1)
        return orchard_visit_admit(a,r);
#endif
    if (!r->bss_index) {
        if (!orchard_address_request(a->priv[0],r,HostCmd_ACT_GEN_SET)) return 1;
        const mlan_ds_bss *body=(const mlan_ds_bss *)r->pbuf;
        return op && __atomic_load_n(&op->verified,__ATOMIC_ACQUIRE)==1 && op->owner==a &&
            !__atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) &&
            __builtin_memcmp(&body->param.mac_addr,op->local,MLAN_MAC_ADDR_LENGTH);
    }
    if (!op || r->bss_index!=1 || a->mlan_processing!=MTRUE || !orchard_port(a,a->priv[1],1) ||
        r->status_code || r->data_read_written || r->buf_len_needed || r->buf_len!=sizeof(mlan_ds_bss) ||
        __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE)) return 0;
    if (__atomic_load_n(&op->verified,__ATOMIC_ACQUIRE)) {
        const orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
        if (!p || p->startup!=op || op->owner!=a) return 0;
        const orchard_identity *id=&p->reads;
        const orchard_mailbox *box=&p->box;
        if (r==&p->watch.reads.req[1]) {
            id=&p->watch.reads;
            box=&p->watch.box;
        }
        return r==&id->req[1] && __atomic_load_n(&box->active,__ATOMIC_ACQUIRE)==2 &&
            !__atomic_load_n(&box->cancelled,__ATOMIC_ACQUIRE) && box->owner==id &&
            box->request[1]==r && id->issued==2 && id->completed==1 &&
            r->reserved_1==id->token+1 && r->pbuf==(const t_u8 *)&id->result[1] &&
            orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_GET) && orchard_identity_current(id,a);
    }
    const unsigned n=__atomic_load_n(&op->active,__ATOMIC_ACQUIRE);
    if (!op->armed || op->notified || op->finished || n<2 || n>(op->shared ? 4u : 2u) ||
        op->issued!=n || op->completed+1!=n || r!=&op->requests[n-1] ||
        r->reserved_1!=op->token+n-1 || r->pbuf!=(const t_u8 *)&op->bodies[n-1] ||
        !orchard_secondary_current(op,a)) return 0;
    if (n!=3) return orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_GET);
    return orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_SET) && (op->local[0]&3)==2 &&
        __builtin_memcmp(op->original[0],op->local,6) &&
        !__builtin_memcmp(&op->bodies[2].param.mac_addr,op->local,6);
}
