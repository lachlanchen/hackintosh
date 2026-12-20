// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "StationTimebase.h"
#include "PeerClock.h"
#ifdef ORCHARD_CHANNEL_MAP
#include "PeerStationSample.h"
#endif

/* The station's two request addresses remain reserved after cancellation.
 * Never retry a failed station response through the peer validator. */
static inline int orchard_fusion_reply(mlan_private *s, const HostCmd_DS_COMMAND *reply,
                                      const mlan_ioctl_req *request)
{
    mlan_adapter *a=s ? s->adapter : MNULL;
    if (!a || !request || !reply) return 0;
    if (!a->callbacks.orchard_clock_owner || !a->callbacks.orchard_clock_claims) return 0;
    if (a->callbacks.orchard_clock_claims(a->pmoal_handle,request))
        return orchard_tsf_reply(s,reply,request);
    t_u32 generation=0;
#ifdef ORCHARD_CHANNEL_MAP
    if (orchard_tsf_owner(a,&generation) || !orchard_clock_reply(s,reply,request) ||
        orchard_tsf_owner(a,&generation)) return 0;
    return orchard_sample_witness(a,reply,request);
#else
    return !orchard_tsf_owner(a,&generation) && orchard_clock_reply(s,reply,request) &&
           !orchard_tsf_owner(a,&generation);
#endif
}
