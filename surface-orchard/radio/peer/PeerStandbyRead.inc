// SPDX-License-Identifier: GPL-2.0-only
#include "PeerDeviceStatus.h"
#include "PeerStandby.h"

#ifdef ORCHARD_PEER_LATE
/* Called under the connection lock. Mark a publication, not a probe.
 * Only MLAN records the actual join, disconnect and supported channel. */
int orchard_host_desktop_mark(const orchard_probe *p,void *adapter,t_ptr token)
{
    mlan_adapter *a=(mlan_adapter *)adapter;
    if (!a || !p || !token || token>0xfffffffdU || p->box.owner!=&p->reads ||
        __atomic_load_n(&p->armed,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&p->box.cancelled,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&p->family_ns,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&a->orchard_probe_slot,__ATOMIC_ACQUIRE)) return 0;
    const orchard_secondary *s=__atomic_load_n(&a->orchard_secondary_owner,__ATOMIC_ACQUIRE);
    if (!orchard_peer_startup(s,a,MNULL) || s->association>=~(t_u64)0-1 ||
        orchard_epoch(a,0)!=s->epoch[0] || orchard_epoch(a,1)!=s->epoch[1]) return 0;
    const t_u64 current=orchard_association(a);
    if (current!=s->association+1)
        return orchard_home_resumed(a,s->association,current,token);
    if (orchard_home_initial(a)!=current || orchard_home_defer(a,token)) return 0;
    t_ptr empty=0;
    return (__atomic_compare_exchange_n(&a->orchard_first.publication,&empty,token,0,
                                         __ATOMIC_RELEASE,__ATOMIC_RELAXED) || empty==token) &&
           orchard_same_association(a,current);
}
#endif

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
