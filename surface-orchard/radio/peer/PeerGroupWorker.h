// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerEgress.h"
#include "PeerClock.h"

static inline int orchard_group_idle(mlan_adapter *a,orchard_probe *p)
{
    if (!orchard_worker_pair(p,a) || !orchard_clock_connected(a->priv[0]) ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=p->result.channel ||
        __builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,p->result.bssid,6) ||
        !orchard_peer_queue_idle(a) || a->mlan_rx_processing || a->orchard_rx_servicing ||
        __atomic_load_n(&a->orchard_rx_due,__ATOMIC_ACQUIRE) || !a->callbacks.moal_ioctl_complete ||
        !a->priv[1]->ops.prepare_cmd || !a->priv[1]->ops.process_cmdresp ||
        a->priv[1]->port_open || a->priv[1]->media_connected || a->priv[1]->tx_pause ||
        (a->priv[1]->curr_pkt_filter & (HostCmd_ACT_MAC_ALL_MULTICAST_ENABLE |
                                          HostCmd_ACT_MAC_PROMISCUOUS_ENABLE))) return 0;
    // No command callbacks or allocation with this lock held.
    wlan_request_cmd_lock(a);
    const int ready=orchard_commands_drained(a,MTRUE);
    wlan_release_cmd_lock(a);
    return ready;
}

static inline int orchard_group_submit(mlan_adapter *a,orchard_probe *p)
{
    orchard_group_io *io=&p->groups;
    if (io->issued>=OrchardGroupRequests || !orchard_group_idle(a,p) ||
        !orchard_group_take(&io->queue,io->sending.revision,&io->sending)) return 0;
    if (!orchard_clock_now(a,&io->started_ns) || !orchard_group_idle(a,p) ||
        !orchard_group_fresh(&io->queue,io->sending.revision)) return 0;
    io->probe=p->token;
    mlan_ioctl_req *r=&io->slots[io->issued++];
    r->req_id=MLAN_IOCTL_BSS;
    r->action=MLAN_ACT_SET;
    r->bss_index=1;
    r->reserved_1=io->sending.revision;
    r->pbuf=(t_u8 *)&io->body;
    r->buf_len=sizeof(io->body);
    io->body.sub_command=MLAN_OID_BSS_MULTICAST_LIST;
    mlan_multicast_list *list=&io->body.list;
    list->mode=MLAN_MULTICAST_MODE;
    list->num_multicast_addr=io->sending.entries.count;
    __builtin_memcpy(list->mac_list,io->sending.entries.mac,sizeof(io->sending.entries.mac));
    if (!orchard_group_request(io,r)) return 0;
    __atomic_store_n(&io->phase,OrchardGroupIssued,__ATOMIC_RELEASE);
    // The normal IOCTL skips count zero. Explicitly submit the same typed
    // list command for removal too, without modifying either MAC_CONTROL.
    if (wlan_prepare_cmd(a->priv[1],HostCmd_CMD_MAC_MULTICAST_ADR,HostCmd_ACT_GEN_SET,
                         0,r,list)==MLAN_STATUS_SUCCESS) return 1;
    __atomic_store_n(&io->phase,OrchardGroupFailed,__ATOMIC_RELEASE);
    return 0;
}

// Called after station and clock work. Only the main worker may publish
// a list for receive, and only after the corresponding command drained.
static inline int orchard_group_worker(mlan_adapter *a)
{
    if (!a || a->mlan_processing!=MTRUE) return 0;
    orchard_probe *p=__atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE);
    if (!p || !p->original) return 0;
    orchard_group_io *io=&p->groups;
    const t_u32 phase=__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE);
    if (phase!=OrchardGroupOff) {
        if ((phase!=OrchardGroupDone && phase!=OrchardGroupFailed) ||
            !orchard_group_idle(a,p)) return 0;
        t_u64 now=0;
        if (phase==OrchardGroupDone && io->probe==p->token &&
            orchard_clock_now(a,&now) && now>=io->started_ns && now-io->started_ns<100000000 &&
            orchard_group_idle(a,p) && io->issued && io->issued<=OrchardGroupRequests &&
            orchard_group_request(io,&io->slots[io->issued-1]))
            io->queue.applied=io->sending;
        __atomic_store_n(&io->phase,OrchardGroupOff,__ATOMIC_RELEASE);
    }
    const t_u64 latest=__atomic_load_n(&io->queue.latest,__ATOMIC_ACQUIRE);
    if (latest<=io->sending.revision || latest==UINT64_MAX) return 0;
    return orchard_group_submit(a,p);
}
