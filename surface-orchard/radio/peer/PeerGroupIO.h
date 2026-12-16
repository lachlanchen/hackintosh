// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifndef ORCHARD_HOST_MAILBOX
#error "Secondary group requests are confined to the paired peer worker"
#endif
#include "PeerGroups.h"

// The fixture never recycles an IOCTL address in a registration lifetime.
// One reusable body is pinned until both completion and command drain.
enum { OrchardGroupRequests=32 };
enum { OrchardGroupOff, OrchardGroupIssued, OrchardGroupEcho, OrchardGroupDone, OrchardGroupFailed };
// Passed directly to prepare_cmd, never via the BSS ioctl union (which
// includes variable-length members unrelated to this command).
typedef struct {
    t_u32 sub_command;
    mlan_multicast_list list;
} orchard_group_body;
typedef char orchard_group_size_check[
    sizeof(orchard_group_body)==MLAN_SUB_COMMAND_SIZE+sizeof(mlan_multicast_list) ? 1 : -1];
typedef struct {
    orchard_group_queue queue;
    orchard_group_snapshot sending;
    mlan_ioctl_req slots[OrchardGroupRequests];
    orchard_group_body body;
    t_u64 started_ns;
    t_ptr probe;
    t_u32 issued,phase;
} orchard_group_io;

static inline int orchard_group_request(const orchard_group_io *io,const mlan_ioctl_req *r)
{
    if (!io || !io->issued || io->issued>OrchardGroupRequests ||
        r!=&io->slots[io->issued-1] || r->req_id!=MLAN_IOCTL_BSS || r->bss_index!=1 ||
        r->action!=MLAN_ACT_SET || r->reserved_1!=io->sending.revision ||
        r->pbuf!=(const t_u8 *)&io->body || r->buf_len!=sizeof(io->body) ||
        io->body.sub_command!=MLAN_OID_BSS_MULTICAST_LIST ||
        !orchard_groups_valid(&io->sending.entries) ||
        !orchard_group_fresh(&io->queue,io->sending.revision)) return 0;
    const mlan_multicast_list *list=&io->body.list;
    return list->mode==MLAN_MULTICAST_MODE &&
        list->num_multicast_addr==io->sending.entries.count &&
        sizeof(list->mac_list)==sizeof(io->sending.entries.mac) &&
        !__builtin_memcmp(list->mac_list,io->sending.entries.mac,sizeof(list->mac_list));
}

// Called with MLAN's command lock held. Do not call the clock or take
// another lock here. A late or duplicate peer completion never belongs
// to any of the station's request handlers.
static inline int orchard_group_complete(orchard_group_io *io,const mlan_ioctl_req *r,
                                          mlan_status status)
{
    if (!io || !r) return 0;
    const t_ptr address=(t_ptr)r,first=(t_ptr)io->slots;
    if (address<first || address-first>=sizeof(io->slots) ||
        (address-first)%sizeof(*r)) return 0;
    t_u32 phase=__atomic_load_n(&io->phase,__ATOMIC_ACQUIRE);
    if ((phase!=OrchardGroupIssued && phase!=OrchardGroupEcho) ||
        !io->issued || io->issued>OrchardGroupRequests || r!=&io->slots[io->issued-1] ||
        status==MLAN_STATUS_PENDING) return 1;
    const int ok=phase==OrchardGroupEcho && status==MLAN_STATUS_SUCCESS &&
        !r->status_code && orchard_group_request(io,r) &&
        r->data_read_written==sizeof(mlan_multicast_list)+MLAN_SUB_COMMAND_SIZE;
    __atomic_store_n(&io->phase,ok ? OrchardGroupDone : OrchardGroupFailed,__ATOMIC_RELEASE);
    return 1;
}
