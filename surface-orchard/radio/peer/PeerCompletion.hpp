// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include "PeerPacket.h"

// Route by allocation owner, not MLAN's mutable completion label. A callback
// may outlive the BSS; it must never read the saved interface to free a TX.
template<class Host>
static inline mlan_status orchard_station_complete(Host *host,pmlan_buffer packet,
                                                   mlan_status result,void (*release)(void *)) {
    if (!release || !orchard_tx_owned(host,packet)) return MLAN_STATUS_FAILURE;
    t_u32 port=~0U;
    const auto status=orchard_tx_finish(host,packet,result,&port);
    if (!port)
        host->metrics.add(status==MLAN_STATUS_SUCCESS ? StationMetrics::txCompleted : StationMetrics::txFailed);
    release(packet);
    // There is no live peer network interface in this experiment.
    return !port ? status : MLAN_STATUS_FAILURE;
}
