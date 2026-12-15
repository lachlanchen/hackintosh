// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifndef ORCHARD_PEER_FIXTURE
#error "Secondary address preparation is not approved for an installed radio"
#endif

/* One fixed allocation in the controller, from adapter creation until all
 * workers have stopped and unregister has drained the last callback. */
typedef struct {
    struct _mlan_adapter *owner;
    void *host;
    t_u64 epoch[2], association, start;
    t_ptr token;
    t_u8 original[2][MLAN_MAC_ADDR_LENGTH], local[MLAN_MAC_ADDR_LENGTH];
    mlan_ioctl_req requests[5];
    mlan_ds_bss bodies[5];
    unsigned issued, completed, shared, failed, finished;
    t_u32 active, cancelled, armed, notified;
    t_u64 armed_at;
    void (*notify)(void *,int);
} orchard_secondary;

int orchard_host_secondary_start(orchard_secondary *,void *,void (*)(void *,int));
int orchard_host_secondary_return(orchard_secondary *,void *,const mlan_ioctl_req *,mlan_status);

static inline void orchard_secondary_cancel(orchard_secondary *op)
{
    __atomic_store_n(&op->cancelled,1,__ATOMIC_RELEASE);
}
