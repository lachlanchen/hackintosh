// SPDX-License-Identifier: GPL-2.0-only
#pragma once

/* MLAN copies this field at registration. Zero requests a GPIO reset
 * configuration SET; all ones leaves the firmware's own policy alone. */
static inline void orchard_station_defaults(mlan_device *device)
{
    if (device->card_type == CARD_TYPE_PCIE8897)
        device->indrstcfg = 0xffffffffU;
}
