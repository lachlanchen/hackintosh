// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"
#include "PeerWorker.h"

/* Never call from an IOCTL thread. The host requests a value copy
 * from the MLAN owner, not a pointer into a live adapter. */
static inline int orchard_registration_snapshot(mlan_adapter *a,const orchard_probe *p,
                                                 t_ptr token,orchard_peer_registration *out)
{
    if (!out) return 0;
    __builtin_memset(out,0,sizeof(*out));
    t_u64 start=0,end=0;
    if (!a || !p || a->mlan_processing!=MTRUE || a->card_type!=CARD_TYPE_PCIE8897 ||
        a->priv_num!=2 || __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p ||
        orchard_worker_history(p,a,token)!=ORCHARD_MATCHED ||
        !orchard_clock_now(a,&start) || !orchard_worker_confirm(p,a,start) ||
        !orchard_clock_now(a,&end) || end<start ||
        orchard_worker_history(p,a,token)!=ORCHARD_MATCHED ||
        !orchard_worker_continuity(p,a) || !orchard_commands_drained(a,MTRUE) ||
        !orchard_clock_connected(a->priv[0]) || a->priv[1]->tx_pause ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p ||
        a->priv[0]->curr_bss_params.bss_descriptor.channel!=p->reads.channel ||
        __builtin_memcmp(a->priv[0]->curr_bss_params.bss_descriptor.mac_address,p->reads.bssid,6))
        return 0;
    orchard_peer_registration current={0};
    current.epoch[0]=p->generation[0];
    current.epoch[1]=p->generation[1];
    current.association=p->link;
    current.probe=p->token;
    current.adapter=(uintptr_t)a;
    current.requested_ns=p->requested_ns;
    current.sampled_ns=end;
    current.channel=p->reads.channel;
    __builtin_memcpy(current.local,p->reads.local,sizeof(current.local));
    __builtin_memcpy(current.bssid,p->reads.bssid,6);
    if (!orchard_registration_valid(&current)) return 0;
    *out=current;
    return 1;
}
