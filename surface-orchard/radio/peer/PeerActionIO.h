// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#if !defined(ORCHARD_PEER_CORE) || !defined(ORCHARD_HOST_MAILBOX)
#error "Only for the paired station experiment"
#endif

/* One exchange per renewal. Use a different address for every command,
 * even when recovering an interrupted SET. There is no mask parameter. */
enum { OrchardActionMask=1u<<13 };
enum {
    OrchardActionBaseline, OrchardActionInstall, OrchardActionInspect,
    OrchardActionRecover, OrchardActionRemove, OrchardActionVerify, OrchardActionSteps
};
enum {
    OrchardActionIdle, OrchardActionSent, OrchardActionEcho, OrchardActionDone,
    OrchardActionFailed, OrchardActionOpen, OrchardActionReleased, OrchardActionUncertain
};
typedef struct {
    t_u32 sub_command,mask;
} orchard_action_body;
typedef struct {
    mlan_ioctl_req slots[OrchardActionSteps];
    orchard_action_body body[OrchardActionSteps];
    t_ptr probe;
    t_u32 step,phase,window;
} orchard_action_io;

static inline int orchard_action_set(t_u32 step)
{
    return step==OrchardActionInstall || step==OrchardActionRemove;
}

/* Never reuse a pending or echo state. A delayed callback cannot win
 * a CAS against the same type of request at a later step. */
static inline t_u32 orchard_action_state(t_u32 step,t_u32 phase)
{
    return (step<<8)|phase;
}

static inline int orchard_action_request(const orchard_action_io *io,unsigned n,const mlan_ioctl_req *r)
{
    if (!r || n>=OrchardActionSteps || r!=&io->slots[n]) return 0;
    const orchard_action_body *body=&io->body[n];
    return io->probe && r->reserved_1==io->probe && r->bss_index==1 &&
        !r->status_code && !r->data_read_written && !r->buf_len_needed &&
        r->req_id==MLAN_IOCTL_MISC_CFG && r->action==(orchard_action_set(n) ? MLAN_ACT_SET : MLAN_ACT_GET) &&
        r->pbuf==(const t_u8 *)body && r->buf_len==sizeof(*body) &&
        body->sub_command==MLAN_OID_MISC_RX_MGMT_IND &&
        body->mask==(n==OrchardActionInstall ? OrchardActionMask : 0);
}

/* The callback may hold MLAN's command lock. Do not read the adapter,
 * start cleanup, call the clock or wait here. The worker owns all policy. */
static inline int orchard_action_complete(orchard_action_io *io,const mlan_ioctl_req *r,
                                          mlan_status status)
{
    if (!io || !r) return 0;
    const t_ptr first=(t_ptr)io->slots,address=(t_ptr)r;
    if (address<first || address-first>=sizeof(io->slots) || (address-first)%sizeof(*r)) return 0;
    const unsigned n=(unsigned)((address-first)/sizeof(*r));
    t_u32 phase=__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE);
    if ((phase!=orchard_action_state(n,OrchardActionSent) &&
         phase!=orchard_action_state(n,OrchardActionEcho)) || status==MLAN_STATUS_PENDING) return 1;
    const int ok=phase==orchard_action_state(n,OrchardActionEcho) && status==MLAN_STATUS_SUCCESS &&
        !r->status_code && orchard_action_request(io,n,r);
    const t_u32 next=orchard_action_state(n,ok ? OrchardActionDone : OrchardActionFailed);
    (void)__atomic_compare_exchange_n(&io->phase,&phase,next,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    return 1;
}
