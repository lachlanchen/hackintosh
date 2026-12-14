// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerAddress.h"
#include "PeerCalibration.h"

#ifndef ORCHARD_PEER_FIXTURE
#error "Paired readback is restricted to the host fixture"
#endif

/* One nonmoving, zeroed allocation per attempt, owned by the MLAN worker.
 * A station GET brackets the peer GET on each side. This checks reported
 * addresses only: it does not establish concurrent reception or ACKs. */
typedef struct {
    mlan_adapter *owner;
    t_u64 epoch[2], association, start_ns;
    t_ptr token;
    t_u8 local[2][MLAN_MAC_ADDR_LENGTH], bssid[MLAN_MAC_ADDR_LENGTH], channel;
    mlan_ioctl_req req[3];
    mlan_ds_bss result[3];
    unsigned issued, completed, discard;
} orchard_identity;

static inline int orchard_identity_current(const orchard_identity *op,mlan_adapter *a)
{
    t_u64 now=0;
    return a && op && op->owner==a && !op->discard &&
        orchard_clock_connected(a->priv[0]) && orchard_same_association(a,op->association) &&
        orchard_port(a,a->priv[1],1) && orchard_data_current(a,a->priv[1],op->epoch) &&
        !__builtin_memcmp(op->local[0],a->priv[0]->curr_addr,6) &&
        !__builtin_memcmp(op->local[1],a->priv[1]->curr_addr,6) &&
        __builtin_memcmp(op->local[1],op->bssid,6) &&
        !__builtin_memcmp(op->bssid,a->priv[0]->curr_bss_params.bss_descriptor.mac_address,6) &&
        op->channel==a->priv[0]->curr_bss_params.bss_descriptor.channel &&
        orchard_clock_now(a,&now) && now>=op->start_ns && now-op->start_ns<=100000000;
}

/* Never issue the next request while MLAN still owns the previous reply. */
static inline int orchard_identity_completed(orchard_identity *op,mlan_adapter *a,
                                             const mlan_ioctl_req *r,mlan_status status)
{
    if (!op || op->owner!=a || !a || op->issued>3 || op->completed>=op->issued ||
        r!=&op->req[op->completed] || status==MLAN_STATUS_PENDING)
        return 0;
    const unsigned n=op->completed++, slot=n&1;
    if (status!=MLAN_STATUS_SUCCESS || !orchard_identity_current(op,a) ||
        r->reserved_1!=op->token+n || r->pbuf!=(const t_u8 *)&op->result[n] ||
        r->buf_len!=sizeof(op->result[n]) || r->buf_len_needed || r->status_code ||
        r->data_read_written!=MLAN_SUB_COMMAND_SIZE+MLAN_MAC_ADDR_LENGTH ||
        !orchard_address_request(a->priv[slot],r,HostCmd_ACT_GEN_GET) ||
        __builtin_memcmp(&op->result[n].param.mac_addr,op->local[slot],6))
        op->discard=1;
    return 1;
}

/* Outside command callbacks. WAIT always retains storage, even after
 * cancellation or expiration. READY is a short-lived observation, not a grant. */
static inline enum orchard_pair_state orchard_identity_step(orchard_identity *op,mlan_adapter *a,t_ptr token)
{
    if (!op || op->issued>3 || op->completed>op->issued) return ORCHARD_PAIR_WAIT;
    if (!op->issued) {
        if (!a || !token || token>(t_ptr)-3 || op->owner || op->discard ||
            !orchard_clock_connected(a->priv[0]) || !orchard_port(a,a->priv[1],1))
            return ORCHARD_PAIR_RETIRED;
        if (!orchard_clock_idle(a)) return ORCHARD_PAIR_WAIT;
        op->owner=a;
        op->token=token;
        orchard_stamp(a,op->epoch);
        op->association=orchard_association(a);
        for (unsigned i=0;i<2;++i)
            __builtin_memcpy(op->local[i],a->priv[i]->curr_addr,6);
        const BSSDescriptor_t *ap=&a->priv[0]->curr_bss_params.bss_descriptor;
        __builtin_memcpy(op->bssid,ap->mac_address,6);
        op->channel=(t_u8)ap->channel;
        if (!orchard_clock_now(a,&op->start_ns)) op->discard=1;
    }
    if (op->token!=token || !orchard_identity_current(op,a)) op->discard=1;
    if (op->owner!=a || !a || op->completed!=op->issued || !orchard_clock_idle(a))
        return ORCHARD_PAIR_WAIT;
    if (op->discard) return ORCHARD_PAIR_RETIRED;
    if (op->issued==3) return ORCHARD_PAIR_READY;
    const unsigned n=op->issued++;
    mlan_ioctl_req *r=&op->req[n];
    r->req_id=MLAN_IOCTL_BSS;
    r->action=MLAN_ACT_GET;
    r->bss_index=n&1;
    r->reserved_1=token+n;
    r->pbuf=(t_u8 *)&op->result[n];
    r->buf_len=sizeof(op->result[n]);
    op->result[n].sub_command=MLAN_OID_BSS_MAC_ADDR;
    mlan_status status=mlan_ioctl(a,r);
    if (status==MLAN_STATUS_PENDING) return ORCHARD_PAIR_SUBMITTED;
    /* These GETs must be queued to the transport: no cached answers. */
    op->discard=1;
    orchard_identity_completed(op,a,r,status);
    return orchard_clock_idle(a) ? ORCHARD_PAIR_RETIRED : ORCHARD_PAIR_WAIT;
}
