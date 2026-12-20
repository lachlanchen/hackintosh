// SPDX-License-Identifier: GPL-2.0-only
#include "PeerDeviceStatus.h"
#include "PeerStandby.h"

/* Only the retained MLAN context may call this. The underlying BSS may
 * change on the worker: never follow a priv pointer from an Apple gate. */
int orchard_read_standby(const orchard_secondary *op,const void *adapter,
                         const void *context,orchard_peer_standby *out)
{
    const mlan_adapter *a=(const mlan_adapter *)adapter;
    if (!out || !context || !orchard_peer_startup(op,a,MNULL) || op->host!=context ||
        __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)!=op) return 0;
    orchard_peer_standby result={(uintptr_t)a,{op->epoch[0],op->epoch[1]},{{0}}};
    __builtin_memcpy(result.local[0],op->original[0],6);
    __builtin_memcpy(result.local[1],op->local,6);
    if (!orchard_standby_valid(&result) ||
        orchard_epoch(a,0)!=result.epoch[0] || orchard_epoch(a,1)!=result.epoch[1] ||
        __atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE)!=op ||
        !orchard_peer_startup(op,a,result.local[0])) return 0;
    *out=result;
    return 1;
}
