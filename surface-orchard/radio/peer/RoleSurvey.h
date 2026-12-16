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
    for (unsigned i=0;i<3;++i) if (r==&op->requests[i]) {
        if (!orchard_secondary_complete(op,(mlan_adapter *)a,r,status))
            orchard_secondary_cancel(op);
        return 1;
    }
    return 0;
}

/* An ordinary station client has no way to submit to the second BSS.
 * Only the middle GET in this exact sequence is accepted. */
static inline int orchard_role_request(const mlan_adapter *a,const mlan_ioctl_req *r)
{
    if (!a || !r || a->priv_num!=2 || !orchard_port(a,a->priv[0],0)) return 0;
    if (!r->bss_index) return 1;
    const orchard_secondary *op=orchard_role_owner(a);
    return op && r==&op->requests[1] && r->bss_index==1 && a->mlan_processing==MTRUE &&
        __atomic_load_n(&op->active,__ATOMIC_ACQUIRE)==2 && op->issued==2 && op->completed==1 &&
        !op->finished && orchard_secondary_current(op,(mlan_adapter *)a) &&
        r->reserved_1==op->token+1 && r->pbuf==(const t_u8 *)&op->bodies[1] &&
        r->buf_len==sizeof(op->bodies[1]) && !r->status_code && !r->data_read_written &&
        !r->buf_len_needed && orchard_address_request(a->priv[1],r,HostCmd_ACT_GEN_GET);
}
