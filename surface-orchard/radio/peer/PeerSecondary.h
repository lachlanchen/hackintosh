// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerAddress.h"
#ifdef ORCHARD_ROLE_SURVEY
#include "PeerQueue.h"
#else
#include "PeerCalibration.h"
#endif

#include "PeerSecondaryHost.h"

/* Pre-association only. The serialized owner holds this allocation until
 * both callback and transport drain. No caller-supplied address or slot.
 * GET station, GET secondary, [offline fixture only: SET and GET], GET station.
 * An uncertain SET ends the attempt; never try another write as recovery. */
static inline int orchard_secondary_idle(mlan_adapter *a)
{
    if (!a || a->card_type!=CARD_TYPE_PCIE8897 || a->hw_status!=WlanHardwareStatusReady ||
        a->ps_state!=PS_STATE_AWAKE || a->radio_on!=MTRUE || a->hs_activated || a->scan_processing ||
        a->remain_on_channel || a->tx_lock_flag || a->surprise_removed || a->pending_clean ||
        a->priv_num!=2 || orchard_association(a)==~(t_u64)0)
        return 0;
    for (unsigned i=0;i<2;++i) {
        const mlan_private *p=a->priv[i];
        if (!orchard_port(a,p,i) || !(orchard_epoch(a,i)&1) || p->media_connected ||
            p->port_open || p->tx_pause || !orchard_valid_address(p->curr_addr))
            return 0;
#ifdef ORCHARD_ROLE_SURVEY
        if (!orchard_port_locks(a,i) || a->enable_net_mon || a->tp_state_on) return 0;
#endif
    }
    return 1;
}

static inline void orchard_secondary_address(t_u8 *out,const t_u8 *first,const t_u8 *second)
{
    __builtin_memcpy(out,second,6);
#if defined(ORCHARD_ROLE_SURVEY) && !defined(ORCHARD_LOCAL_ROLE)
    (void)first;
#else
    if (!__builtin_memcmp(first,second,6)) {
        // Use the physical WFD local bit, or the vendor virtual-interface
        // discriminator if the station is already locally administered.
        if (out[0]&2) out[4]^=0x80;
        else out[0]|=2;
    }
#endif
}

static inline int orchard_secondary_assign(const orchard_secondary *op)
{
#if defined(ORCHARD_ROLE_SURVEY) && !defined(ORCHARD_LOCAL_ROLE)
    (void)op;
    return 0;
#else
    return op->shared!=0;
#endif
}

static inline int orchard_secondary_current(const orchard_secondary *op,mlan_adapter *a)
{
    t_u64 now=0;
    if (!op || !a || a!=op->owner || op->host!=a->pmoal_handle || op->failed ||
        !orchard_secondary_idle(a) ||
        __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) ||
        op->association!=orchard_association(a) || op->epoch[0]!=orchard_epoch(a,0) ||
        op->epoch[1]!=orchard_epoch(a,1) || !orchard_clock_now(a,&now) ||
        now<op->start || now-op->start>=100000000)
        return 0;
    t_u8 local[6];
    orchard_secondary_address(local,op->original[0],op->original[1]);
    const t_u8 *peer=op->completed>=3 ? local : op->original[1];
    return op->shared==!__builtin_memcmp(op->original[0],op->original[1],6) &&
           !__builtin_memcmp(op->local,local,6) &&
           !__builtin_memcmp(a->priv[0]->curr_addr,op->original[0],6) &&
           !__builtin_memcmp(a->priv[1]->curr_addr,peer,6);
}

static inline unsigned orchard_secondary_slot(const orchard_secondary *op,unsigned n)
{
    return n && n<(orchard_secondary_assign(op) ? 4u : 2u);
}

static inline int orchard_secondary_complete(orchard_secondary *op,mlan_adapter *a,
                                             const mlan_ioctl_req *r,mlan_status status)
{
    if (!op || !a || !r || status==MLAN_STATUS_PENDING)
        return 0;
    t_u32 active=__atomic_load_n(&op->active,__ATOMIC_ACQUIRE);
    if (active<1 || active>5 || r!=&op->requests[active-1] || op->owner!=a ||
        !__atomic_compare_exchange_n(&op->active,&active,6,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return 0;
    const unsigned n=active-1, slot=orchard_secondary_slot(op,n);
    if (op->issued!=active || op->completed!=n || active>(orchard_secondary_assign(op) ? 5u : 3u))
        op->failed=1;
    op->completed=active;
    const t_u16 action=orchard_secondary_assign(op) && n==2 ? HostCmd_ACT_GEN_SET : HostCmd_ACT_GEN_GET;
    const t_u8 *expected=slot && n>=2 ? op->local : op->original[slot];
    if (status!=MLAN_STATUS_SUCCESS || !orchard_secondary_current(op,a) ||
        r->reserved_1!=op->token+n || r->pbuf!=(const t_u8 *)&op->bodies[n] ||
        r->buf_len!=sizeof(op->bodies[n]) || r->buf_len_needed || r->status_code ||
        r->data_read_written!=MLAN_SUB_COMMAND_SIZE+MLAN_MAC_ADDR_LENGTH ||
        !orchard_address_request(a->priv[slot],r,action) ||
        __builtin_memcmp(&op->bodies[n].param.mac_addr,expected,6))
        op->failed=1;
    __atomic_store_n(&op->active,0,__ATOMIC_RELEASE);
    return 1;
}

static inline enum orchard_pair_state orchard_secondary_issue(orchard_secondary *op,
                                              mlan_adapter *a,t_ptr token,t_u32 inside_main)
{
    if (!op || op->finished) return ORCHARD_PAIR_RETIRED;
    if (__atomic_load_n(&op->active,__ATOMIC_ACQUIRE)) return ORCHARD_PAIR_WAIT;
    if (op->issued>(orchard_secondary_assign(op) ? 5u : 3u) || op->completed!=op->issued) {
        op->failed=op->finished=1;
        return ORCHARD_PAIR_RETIRED;
    }
    if (!op->issued) {
        if (!token || token>(t_ptr)-5 || op->owner || op->failed ||
            __atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) || !orchard_secondary_idle(a) ||
            !a->pmoal_handle)
            return ORCHARD_PAIR_RETIRED;
        if (!orchard_commands_drained(a,inside_main)) return ORCHARD_PAIR_WAIT;
        op->owner=a;
        op->token=token;
        if (!op->armed) {
            op->host=a->pmoal_handle;
            op->association=orchard_association(a);
            orchard_stamp(a,op->epoch);
            for (unsigned i=0;i<2;++i) __builtin_memcpy(op->original[i],a->priv[i]->curr_addr,6);
        }
        op->shared=!__builtin_memcmp(op->original[0],op->original[1],6);
        orchard_secondary_address(op->local,op->original[0],op->original[1]);
        if (op->armed) op->start=op->armed_at;
        else if (!orchard_clock_now(a,&op->start)) op->failed=1;
    }
    if (op->owner!=a || op->token!=token) op->failed=1;
    if (!a || op->owner!=a || !orchard_commands_drained(a,inside_main))
        return ORCHARD_PAIR_WAIT;
    if (!orchard_secondary_current(op,a)) op->failed=1;
    if (op->failed || op->issued==(orchard_secondary_assign(op) ? 5u : 3u)) {
        op->finished=1;
#if defined(ORCHARD_ROLE_SURVEY) && !defined(ORCHARD_LOCAL_ROLE)
        /* A confirmed duplicate is a survey result, never a data grant. */
        if (!op->failed && op->shared) return ORCHARD_PAIR_READY;
#endif
        return !op->failed && orchard_data_current(a,a->priv[1],op->epoch)
            ? ORCHARD_PAIR_READY : ORCHARD_PAIR_RETIRED;
    }
    const unsigned n=op->issued++;
    mlan_ioctl_req *r=&op->requests[n];
    r->req_id=MLAN_IOCTL_BSS;
    r->action=orchard_secondary_assign(op) && n==2 ? MLAN_ACT_SET : MLAN_ACT_GET;
    r->bss_index=orchard_secondary_slot(op,n);
    r->reserved_1=token+n;
    r->pbuf=(t_u8 *)&op->bodies[n];
    r->buf_len=sizeof(op->bodies[n]);
    op->bodies[n].sub_command=MLAN_OID_BSS_MAC_ADDR;
    if (r->action==MLAN_ACT_SET) __builtin_memcpy(&op->bodies[n].param.mac_addr,op->local,6);
    __atomic_store_n(&op->active,n+1,__ATOMIC_RELEASE);
    mlan_status status=mlan_ioctl(a,r);
    if (status==MLAN_STATUS_PENDING) return ORCHARD_PAIR_SUBMITTED;
    orchard_secondary_cancel(op);
    orchard_secondary_complete(op,a,r,status);
    if (__atomic_load_n(&op->active,__ATOMIC_ACQUIRE) || !orchard_commands_drained(a,inside_main))
        return ORCHARD_PAIR_WAIT;
    op->finished=1;
    return ORCHARD_PAIR_RETIRED;
}

static inline enum orchard_pair_state orchard_secondary_step(orchard_secondary *op,
                                                              mlan_adapter *a,t_ptr token)
{
    return orchard_secondary_issue(op,a,token,MFALSE);
}

#if defined(ORCHARD_HOST_MAILBOX) || defined(ORCHARD_ROLE_SURVEY)
static inline t_u32 orchard_firmware_channel_hint(const mlan_adapter *a)
{
    const t_u32 bit=1u<<15;
    if (!a || a->card_type!=CARD_TYPE_PCIE8897 || !(a->init_para.dev_cap_mask&bit) ||
        !a->fw_cap_info || a->fw_cap_info==~(t_u32)0)
        return ORCHARD_BIT_UNKNOWN;
    return a->fw_cap_info&bit ? ORCHARD_BIT_SET : ORCHARD_BIT_CLEAR;
}

static inline int orchard_secondary_arm(orchard_secondary *op,mlan_adapter *a,void (*done)(void *,int))
{
    t_u32 unused=0;
    if (!op || !done || !a || !a->pmoal_handle || !orchard_secondary_idle(a) ||
        __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE) ||
        !__atomic_compare_exchange_n(&op->armed,&unused,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
        return 0;
    op->notify=done;
    op->host=a->pmoal_handle;
    for (unsigned i=0;i<2;++i) __builtin_memcpy(op->original[i],a->priv[i]->curr_addr,6);
    orchard_stamp(a,op->epoch);
    op->association=orchard_association(a);
    void *empty=MNULL;
    return orchard_clock_now(a,&op->armed_at) && !__atomic_load_n(&op->cancelled,__ATOMIC_ACQUIRE) &&
        __atomic_compare_exchange_n(&a->orchard_secondary_owner,&empty,op,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}

/* Called only from MLAN's serialized worker, outside the command lock.
 * Re-enter the dispatch loop for a new command, never for WAIT. */
static inline int orchard_secondary_worker(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_secondary *op=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    if (!op || op->notified || __atomic_load_n(&op->active,__ATOMIC_ACQUIRE) ||
        !orchard_commands_drained(a,MTRUE)) return 0;
    if (op->epoch[0]!=orchard_epoch(a,0) || op->epoch[1]!=orchard_epoch(a,1) ||
        op->association!=orchard_association(a))
        orchard_secondary_cancel(op);
    enum orchard_pair_state state=orchard_secondary_issue(op,a,1,MTRUE);
    if (state==ORCHARD_PAIR_SUBMITTED) return 1;
    if (state==ORCHARD_PAIR_WAIT) return 0;
    op->notified=1;
    const int ok=state==ORCHARD_PAIR_READY && orchard_secondary_current(op,a) &&
                 __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)==op;
    /* All fields except cancellation are immutable from this point until
     * the host has drained users of both startup and association probes. */
    if (ok) {
        op->channel_hint=orchard_firmware_channel_hint(a);
        __atomic_store_n(&op->verified,1,__ATOMIC_RELEASE);
    }
    op->notify(op->host,ok);
    return 0;
}
#endif
