// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#ifndef ORCHARD_PEER_FIXTURE
#error "Peer receive fixture only"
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

/* RxPD reports a signed SNR and positive noise-floor magnitude. Avoid
 * narrowing the difference, especially on the invalid/sentinel path. */
static inline int32_t orchard_management_signal(int8_t snr,int8_t noise)
{
    const int32_t signal=(int32_t)snr-noise;
    return noise>0 && signal>=-127 && signal<0 ? signal : 0;
}
