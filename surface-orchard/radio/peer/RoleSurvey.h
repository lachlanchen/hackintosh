// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerSecondary.h"
#include "RoleLink.h"

#if !defined(ORCHARD_ROLE_SURVEY)
#error "Readback only"
#endif

int orchard_host_secondary_start(orchard_secondary *op,void *a,void (*done)(void *,int))
{
    return orchard_secondary_arm(op,(mlan_adapter *)a,done);
}

int orchard_host_secondary_return(orchard_secondary *op,void *a,const mlan_ioctl_req *r,mlan_status status)
{
    if (!op || !r) return 0;
#ifdef ORCHARD_LOCAL_ROLE
    const unsigned count=5;
#else
    const unsigned count=3;
#endif
    for (unsigned i=0;i<count;++i) if (r==&op->requests[i]) {
        if (!orchard_secondary_complete(op,(mlan_adapter *)a,r,status))
            orchard_secondary_cancel(op);
        return 1;
    }
    return 0;
}

/* A station client cannot submit its own request to the second BSS. */
static inline int orchard_role_request(const mlan_adapter *a,const mlan_ioctl_req *r)
{
    if (!a || !r || a->priv_num!=2 || !orchard_port(a,a->priv[0],0)) return 0;
    if (!r->bss_index) {
#ifdef ORCHARD_LOCAL_ROLE
        if (orchard_address_request(a->priv[0],r,HostCmd_ACT_GEN_SET)) {
            const orchard_secondary *owner=orchard_role_owner(a);
            const mlan_ds_bss *body=(const mlan_ds_bss *)r->pbuf;
            return owner && orchard_role_live(a) && __builtin_memcmp(&body->param.mac_addr,owner->local,6);
        }
#endif
        return 1;
    }
    const orchard_secondary *op=orchard_role_owner(a);
#ifdef ORCHARD_LOCAL_ROLE
    if (!op || r->bss_index!=1 || a->mlan_processing!=MTRUE ||
        !op->armed || op->finished || op->notified) return 0;
    const unsigned active=__atomic_load_n(&op->active,__ATOMIC_ACQUIRE);
    if (active<2 || active>(op->shared ? 4u : 2u) || op->issued!=active ||
        op->completed+1!=active || r!=&op->requests[active-1] ||
        r->reserved_1!=op->token+active-1 || r->pbuf!=(const t_u8 *)&op->bodies[active-1] ||
        r->buf_len!=sizeof(op->bodies[0]) || r->status_code || r->data_read_written ||
        r->buf_len_needed || !orchard_secondary_current(op,(mlan_adapter *)a)) return 0;
    if (active!=3) return orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_GET);
    // Only after two confirmed GETs. Never accept an arbitrary address,
    // even when the caller has copied the exact sequence and token.
    return orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_SET) &&
        !__builtin_memcmp(&op->bodies[2].param.mac_addr,op->local,6) &&
        (op->local[0]&3)==2 && __builtin_memcmp(op->original[0],op->local,6);
#else
    return op && r==&op->requests[1] && r->bss_index==1 && a->mlan_processing==MTRUE &&
        __atomic_load_n(&op->active,__ATOMIC_ACQUIRE)==2 && op->issued==2 && op->completed==1 &&
        !op->finished && orchard_secondary_current(op,(mlan_adapter *)a) &&
        r->reserved_1==op->token+1 && r->pbuf==(const t_u8 *)&op->bodies[1] &&
        r->buf_len==sizeof(op->bodies[1]) && !r->status_code && !r->data_read_written &&
        !r->buf_len_needed && orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_GET);
#endif
}

#ifdef ORCHARD_LOCAL_ROLE
/* Check the same owner again at command construction, before serialization. */
int orchard_local_role_set(const mlan_private *p,const mlan_ioctl_req *r)
{
    if (!p || !p->adapter || !r || p->bss_index!=1 || p->adapter->priv[1]!=p ||
        r->bss_index!=1 || r->action!=MLAN_ACT_SET) return 0;
    return orchard_role_request(p->adapter,r);
}
#endif
