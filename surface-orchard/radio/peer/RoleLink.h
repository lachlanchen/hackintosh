// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "RoleMode.h"
#include "PeerLifetime.h"
#include "PeerSecondaryHost.h"

/* One host binding remains in charge of both roles until worker drain.
 * The second role never owns a network device, packet or link event. */
static inline const orchard_secondary *orchard_role_owner(const mlan_adapter *a)
{
    return __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
}

static inline int orchard_role_live(const mlan_adapter *a)
{
    if (!a || a->priv_num!=2) return 0;
    const orchard_secondary *op=orchard_role_owner(a);
    const t_u32 result=orchard_role_history(op,a);
    return (result==ORCHARD_ROLE_DISTINCT || result==ORCHARD_ROLE_SHARED) &&
        op->host==a->pmoal_handle && orchard_port(a,a->priv[1],1) &&
        orchard_current(a,a->priv[1],op->epoch) &&
        !a->priv[1]->port_open && !a->priv[1]->media_connected &&
#ifdef ORCHARD_LOCAL_ROLE
        orchard_data_current(a,a->priv[1],op->epoch) &&
        !__builtin_memcmp(a->priv[1]->curr_addr,op->local,MLAN_MAC_ADDR_LENGTH);
#else
        !__builtin_memcmp(a->priv[1]->curr_addr,op->original[1],MLAN_MAC_ADDR_LENGTH);
#endif
}

/* A buffer may sit on the receive queue across role approval or teardown.
 * Do not let a later approval authorize data from before the readback. */
static inline int orchard_role_stamp(const mlan_adapter *a,mlan_buffer *p,t_u16 type)
{
    p->orchard_station_epoch[0]=p->orchard_station_epoch[1]=0;
    if (type!=MLAN_TYPE_DATA || !p->pbuf || p->data_len<sizeof(RxPD)) return 0;
    const RxPD *pd=(const RxPD *)(p->pbuf+p->data_offset);
    if (pd->bss_type!=MLAN_BSS_TYPE_STA || (pd->bss_num&BSS_NUM_MASK) ||
        !orchard_role_live(a)) return 0;
    orchard_stamp(a,p->orchard_station_epoch);
    return 1;
}
