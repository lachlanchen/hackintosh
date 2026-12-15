// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerRegistration.h"
#include "PeerWorker.h"

/* Never call from an IOCTL thread. The host requests a value copy
 * from the MLAN owner, not a pointer into a live adapter. */
static inline int orchard_registration_snapshot(mlan_adapter *a,const orchard_probe *p,
                                                 t_ptr token,orchard_peer_registration *out)
{
    if (!out || !p || out==&p->result || (p->original && out==&p->original->result)) return 0;
    __builtin_memset(out,0,sizeof(*out));
    orchard_peer_registration current={0};
    if (!a || a->mlan_processing!=MTRUE || a->card_type!=CARD_TYPE_PCIE8897 ||
        a->priv_num!=2 || __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p ||
        orchard_worker_history(p,a,token)!=ORCHARD_MATCHED ||
        !orchard_worker_record(a,p,&current) || !orchard_registration_same(&p->result,&current) ||
        orchard_worker_history(p,a,token)!=ORCHARD_MATCHED ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)!=p)
        return 0;
    *out=current;
    return 1;
}
