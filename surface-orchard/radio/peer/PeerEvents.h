// SPDX-License-Identifier: GPL-2.0-only
#pragma once
// Include after mlan.h. Never use another interface's link state to change
// station authorization. Shared adapter work still has to be scheduled.
static inline int orchard_station_event(t_u32 index, t_u32 event)
{
    switch (event) {
    case MLAN_EVENT_ID_DRV_CONNECTED:
    case MLAN_EVENT_ID_FW_PORT_RELEASE:
    case MLAN_EVENT_ID_FW_DISCONNECTED:
        return index == 0;
    default:
        return 1;
    }
}
