// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerTarget.h"
#ifndef ORCHARD_PEER_CORE
#error "No peer receive path on a station-only build"
#endif
#include <stdint.h>

enum {
    OrchardMgmtHeader=24, OrchardMgmtAction=16, OrchardMgmtFields=2048,
    OrchardMgmtLimit=OrchardMgmtHeader+OrchardMgmtAction+OrchardMgmtFields
};

/* No packet pointers. This storage belongs to the renewal, not the
 * stack of an RX callback. The prediction phase protects the whole copy. */
typedef struct {
    int32_t dbm;
    uint32_t length;
    uint8_t bytes[OrchardMgmtLimit];
} orchard_management;

/* Keep full station microseconds until the final native metadata copy.
 * The narrowed time can wrap (even to zero); it is not a validity bit
 * and must never authorize a window, a frame or a channel change. */
typedef struct {
    uint64_t prior,early,late,confirmed;
    uint8_t rate;
} orchard_management_stamp;

static inline int orchard_management_bound(orchard_management_stamp *accepted,
                                          const orchard_management_stamp *sample)
{
    if (!accepted || !sample || !sample->prior || sample->early<=sample->prior ||
        sample->late<sample->early || sample->late-sample->early>1000 ||
        sample->confirmed<sample->late || sample->confirmed>~(uint64_t)0-262144)
        return 0;
    if (accepted->early)
        return accepted->prior==sample->prior && accepted->early==sample->early &&
            accepted->late==sample->late && accepted->confirmed==sample->confirmed &&
            accepted->rate==sample->rate;
    *accepted=*sample;
    return 1;
}

static inline uint32_t orchard_management_tsf(const orchard_management_stamp *stamp)
{
    return (uint32_t)(stamp->early+(stamp->late-stamp->early)/2);
}

/* Unlike channel and RSSI, the 24G720 peer consumes this word MSB first.
 * Keep native station time everywhere outside the 72-byte handoff. */
static inline void orchard_management_time_be(uint8_t out[4],const orchard_management_stamp *stamp)
{
    const uint32_t time=orchard_management_tsf(stamp);
    for (unsigned i=0;i<4;++i) out[i]=(uint8_t)(time>>(24-8*i));
}

/* RxPD reports a signed SNR and positive noise-floor magnitude. Avoid
 * narrowing the difference, especially on the invalid/sentinel path. */
static inline int32_t orchard_management_signal(int8_t snr,int8_t noise)
{
    const int32_t signal=(int32_t)snr-noise;
    return noise>0 && signal>=-127 && signal<0 ? signal : 0;
}
